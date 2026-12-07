#pragma once

#include <algorithm>
#include <bit>
#include <cstring>
#include <expected>
#include <span>
#include <stddef.h>
#include <stdint.h>
#include <string_view>
#include <type_traits>
#include <variant>

#include "./arena.hpp"
#include "./base.hpp"
#include "./features.hpp"
#include "./schema.hpp"
#include "./tables.hpp"
#include "./wire.hpp"

// Table-driven proto3 interpreter (`pb::detail::engine<Key>`) and public `pb::codec<F>` API.
// One interpreter instantiation per packed `pb::feature_set` key encodes and decodes all messages covered by it.

namespace pb {

namespace detail {

// The compiler does not inline or clone the entry points of the interpreter
// (`gnu::noinline`, `gnu::noclone`). The tables let one copy of the
// interpreter serve all message types. If the compiler puts the interpreter
// into its caller, it makes a copy for each message type and undoes that.
#if __has_cpp_attribute( gnu::noclone )
#define MICROPB_ENTRY [[nodiscard, gnu::noinline, gnu::noclone]]
#else
#define MICROPB_ENTRY [[nodiscard, gnu::noinline]]
#endif

/// Address of the member that is `offset` bytes into `object`.
[[nodiscard]] inline const void* member_at( const void* object, size_t offset )
{
	return static_cast<const unsigned char*>( object ) + offset;
}

[[nodiscard]] inline void* member_at( void* object, size_t offset )
{
	return static_cast<unsigned char*>( object ) + offset;
}

[[nodiscard]] inline size_t oneof_index( const value_desc& type, const void* object )
{
	return *static_cast<const uint8_t*>( member_at( object, type.words ) );
}

inline void set_oneof_index( const value_desc& type, void* object, size_t index )
{
	*static_cast<uint8_t*>( member_at( object, type.words ) ) = static_cast<uint8_t>( index );
}

template <uint64_t Key>
struct engine
{
	static constexpr feature_set F = unpack_features( Key );
	static_assert( F.max_depth <= max_allowed_depth );

	using writer_t = basic_writer<Key & writer_feature_mask>;
	using reader_t = basic_reader<Key & reader_feature_mask>;
	using emit_scalar_t = typename writer_t::varint_t;

	/// `true` when any enabled field type stores a compound descriptor in `subs[]`.
	static constexpr bool has_subs = F.optional || F.oneof || F.submessage || F.pointer || F.has_repeated() ||
	                                 F.owned_string || F.owned_bytes || F.fixed_bytes;

	/// `true` when every field in the schema is a plain scalar.
	static constexpr bool scalar_only = !has_subs && !F.view_string && !F.view_bytes;

	/// `true` when `emit_always_flag` (bit 31 of `number`) can be set on a field.
	static constexpr bool has_explicit_presence =
	  F.optional || F.oneof || F.pointer || F.repeated_compound || F.map;

	struct decode_context;

	/// Makes space in the arena block of a span for the elements of a record (`reserve`).
	using sequence_reserver =
	  bool ( * )( decode_context& ctx, field_key key, const sequence_desc& sequence, void* value );

	struct decode_context
	{
		reader_t in;
		[[no_unique_address]] std::conditional_t<F.span_sequence || F.pointer || F.copy_view, arena*, std::monostate>
		  memory{};
		[[no_unique_address]] std::conditional_t<F.span_sequence, sequence_reserver, std::monostate> reserve_span{};
	};

	static inline constexpr uint32_t emit_always_flag = 0x80000000u;

	[[nodiscard]] static inline const value_desc* const* message_subs( const value_desc& message )
	{
		return static_cast<const value_desc* const*>( message.table );
	}

	[[nodiscard]] static inline const uint16_t* message_words( const value_desc& message )
	{
		if constexpr ( !has_subs )
			return static_cast<const uint16_t*>( message.table );
		else
		{
			if ( message.table == nullptr )
				return nullptr;
			return static_cast<const uint16_t*>(
			  member_at( message.table, size_t{ message.scalar } * sizeof( const value_desc* ) ) );
		}
	}

	[[nodiscard]] static constexpr field_entry decode_entry( const uint16_t* words, size_t& pos, uint32_t prev_number )
	{
		const uint16_t w0 = words[pos++];
		if constexpr ( F.table == table_format::SHORT )
		{
			const uint32_t number = prev_number + ( ( w0 >> 12 ) & 7u ) + 1u;
			const auto offset = static_cast<uint16_t>( ( w0 >> 5 ) & 0x7Fu );
			const auto op = static_cast<uint8_t>( w0 & 0x1Fu );
			if constexpr ( has_subs )
				if ( op >= op_sub_base )
					return { number, offset, 0, static_cast<uint16_t>( uint32_t{ op } - op_sub_base ), op_sub_base };
			return { number, offset, 0, 0, op };
		}
		else
		{
			if ( ( w0 & 0x8000u ) == 0 )
			{
				const uint32_t number = prev_number + ( ( w0 >> 12 ) & 7u ) + 1u;
				const auto offset = static_cast<uint16_t>( ( w0 >> 5 ) & 0x7Fu );
				const auto op = static_cast<uint8_t>( w0 & 0x1Fu );
				if constexpr ( has_subs )
					if ( op >= op_sub_base )
						return { number, offset, 0, static_cast<uint16_t>( uint32_t{ op } - op_sub_base ), op_sub_base };
				return { number, offset, 0, 0, op };
			}

			if constexpr ( F.table == table_format::WIDE )
			{
				if ( ( w0 >> 8 ) == 0xFFu )
				{
					const uint32_t number = uint32_t{ words[pos] } | ( uint32_t{ words[pos + 1] } << 16 );
					const uint16_t offset = words[pos + 2];
					const uint16_t tail = words[pos + 3];
					pos += 4;
					return {
						number,
						offset,
						static_cast<uint16_t>( tail & 0xFFu ),
						static_cast<uint16_t>( tail >> 8 ),
						static_cast<uint8_t>( w0 & 0xFFu ),
					};
				}
			}

			const uint32_t packed = ( uint32_t{ w0 } << 16 ) | words[pos++];
			const auto op = static_cast<uint8_t>( ( w0 >> 8 ) & 0x7Fu );
			const auto offset = static_cast<uint16_t>( ( packed >> 12 ) & 0xFFFu );
			const uint32_t number = packed & 0xFFFu;
			if constexpr ( F.oneof )
			{
				if ( op >= op_oneof_base )
					return { number, offset, static_cast<uint16_t>( uint32_t{ op } - op_oneof_base + 1u ), 0, op_sub_base };
			}
			if constexpr ( has_subs )
				if ( op >= op_sub_base )
					return { number, offset, 0, static_cast<uint16_t>( uint32_t{ op } - op_sub_base ), op_sub_base };
			return { number, offset, 0, 0, op };
		}
	}

	[[nodiscard]] static constexpr value_desc resolve_type( const value_desc* const* subs, const field_entry& entry )
	{
		if constexpr ( scalar_only )
		{
			static_cast<void>( subs );
			return { .kind = field_kind::SCALAR, .scalar = entry.base_op, .words = 0, .size = 0 };
		}
		else
		{
			constexpr uint8_t scalar_end = ( F.view_string || F.view_bytes ) ? op_string : op_sub_base;
			if ( entry.base_op < scalar_end )
				return { .kind = field_kind::SCALAR, .scalar = entry.base_op, .words = 0, .size = 0 };
			if constexpr ( F.view_string )
				if ( ( !has_subs && !F.view_bytes ) || entry.base_op == op_string )
					return { .kind = field_kind::STRING, .scalar = 0, .words = 0, .sequence = nullptr };
			if constexpr ( F.view_bytes )
				if ( !has_subs || entry.base_op == op_bytes_view )
					return { .kind = field_kind::BYTES, .scalar = 0, .words = 0, .sequence = nullptr };
			if constexpr ( has_subs )
				return *subs[entry.sub_idx];
			else
			{
				static_cast<void>( subs );
				return { .kind = field_kind::SCALAR, .scalar = entry.base_op, .words = 0, .size = 0 };
			}
		}
	}

	[[nodiscard]] static inline wire_type wire_of_scalar( uint8_t code )
	{
		if constexpr ( !F.fixed32 && !F.fixed64 )
			return wire_type::VARINT;
		else
		{
			if ( ( code & scalar_fixed ) == 0 )
				return wire_type::VARINT;
			if constexpr ( !F.fixed64 )
				return wire_type::FIXED32;
			else if constexpr ( !F.fixed32 )
				return wire_type::FIXED64;
			else
				return ( code & scalar_size_mask ) == 2 ? wire_type::FIXED32 : wire_type::FIXED64;
		}
	}

	/// Wire type of a field of this type. A `pb::optional` has the wire type of
	/// its value. A repeated field has the wire type of one unpacked element.
	[[nodiscard]] static inline wire_type wire_of( const value_desc& type )
	{
		if constexpr ( scalar_only )
			return wire_of_scalar( type.scalar );
		else
		{
			if constexpr ( F.optional )
				if ( type.kind == field_kind::OPTIONAL )
					return wire_of( *type.inner );
			if constexpr ( F.has_repeated() )
				if ( type.kind == field_kind::REPEATED )
					return wire_of( *type.sequence->element );
			if ( type.kind == field_kind::SCALAR )
				return wire_of_scalar( type.scalar );
			return wire_type::LENGTH_DELIMITED;
		}
	}

	[[nodiscard]] static inline size_t message_word_count( const value_desc& message )
	{
		if constexpr ( F.map )
			return static_cast<size_t>( message.words & ~message_always_emit );
		else
			return static_cast<size_t>( message.words );
	}

	[[nodiscard]] static inline bool is_map_storage( sequence_storage storage )
	{
		return storage <= sequence_storage::MAP_16;
	}

	[[nodiscard]] static inline bool is_repeated_storage( sequence_storage storage )
	{
		return storage <= sequence_storage::REPEATED_16;
	}

	[[nodiscard]] static inline const span_desc* sequence_span( const sequence_desc& sequence )
	{
		return sequence.storage == sequence_storage::ACCESSOR ? sequence.span : nullptr;
	}

	[[nodiscard]] static inline size_t load_count( const sequence_desc& sequence, const void* object )
	{
		const void* ptr = member_at( object, sequence.count_offset );
		if constexpr ( !F.count_16 )
			return *static_cast<const uint8_t*>( ptr );
		else if constexpr ( !F.count_8 )
		{
			uint16_t count;
			std::memcpy( &count, ptr, sizeof count );
			return count;
		}
		else
		{
			if ( ( static_cast<uint8_t>( sequence.storage ) & 1u ) == 0 )
				return *static_cast<const uint8_t*>( ptr );
			uint16_t count;
			std::memcpy( &count, ptr, sizeof count );
			return count;
		}
	}

	static inline void store_count( const sequence_desc& sequence, void* object, size_t count )
	{
		void* ptr = member_at( object, sequence.count_offset );
		if constexpr ( !F.count_16 )
		{
			*static_cast<uint8_t*>( ptr ) = static_cast<uint8_t>( count );
		}
		else if constexpr ( !F.count_8 )
		{
			const auto narrow = static_cast<uint16_t>( count );
			std::memcpy( ptr, &narrow, sizeof narrow );
		}
		else
		{
			if ( ( static_cast<uint8_t>( sequence.storage ) & 1u ) == 0 )
			{
				*static_cast<uint8_t*>( ptr ) = static_cast<uint8_t>( count );
				return;
			}
			const auto narrow = static_cast<uint16_t>( count );
			std::memcpy( ptr, &narrow, sizeof narrow );
		}
	}

	/// The items of the sequence at `object`. The interpreter writes through the
	/// result only when it decodes.
	[[nodiscard]] static inline sequence_view view_of( const sequence_desc& sequence, void* object )
	{
		if constexpr ( !F.array_repeated && !F.span_sequence )
			return { object, load_count( sequence, object ) };
		else
		{
			if ( is_repeated_storage( sequence.storage ) )
				return { object, load_count( sequence, object ) };
			if constexpr ( F.array_repeated )
				if ( sequence.storage == sequence_storage::ARRAY )
					return { object, sequence.capacity };
			if constexpr ( F.span_sequence )
				return sequence.span->access( object );
			return { object, 0 };
		}
	}

	/// Value of the scalar at `value` as the wire carries it: the varint value, or
	/// the bits of a fixed-width value. A negative integer sign-extends to 64 bits.
	/// An enum is `int32`, so an unsigned enum value of 2^31 or more is negative.
	[[nodiscard]] static inline emit_scalar_t load_scalar( const void* value, uint8_t code )
	{
		emit_scalar_t bits = 0;
		const bool sign = ( ( F.signed_varint || F.zigzag ) && ( code & scalar_signed ) != 0 ) ||
		                  ( F.unsigned_enum32 && code == scalar_enum );
		if constexpr ( !F.narrow_int && !F.bool_scalar && !F.int64 )
		{
			uint32_t narrow;
			std::memcpy( &narrow, value, sizeof narrow );
			bits = sign ? static_cast<emit_scalar_t>( static_cast<int32_t>( narrow ) ) : narrow;
		}
		else
		{
			switch ( code & scalar_size_mask )
			{
				case 0:
					if constexpr ( F.narrow_int || F.bool_scalar )
					{
						uint8_t narrow;
						std::memcpy( &narrow, value, sizeof narrow );
						bits =
						  ( F.narrow_int && sign ) ? static_cast<emit_scalar_t>( static_cast<int8_t>( narrow ) ) : narrow;
					}
					break;
				case 1:
					if constexpr ( F.narrow_int )
					{
						uint16_t narrow;
						std::memcpy( &narrow, value, sizeof narrow );
						bits = sign ? static_cast<emit_scalar_t>( static_cast<int16_t>( narrow ) ) : narrow;
					}
					break;
				case 2: {
					uint32_t narrow;
					std::memcpy( &narrow, value, sizeof narrow );
					bits = sign ? static_cast<emit_scalar_t>( static_cast<int32_t>( narrow ) ) : narrow;
					break;
				}
				default:
					if constexpr ( F.int64 )
						std::memcpy( &bits, value, sizeof bits );
					break;
			}
		}

		if constexpr ( F.zigzag )
		{
			if ( is_scalar_zigzag( code ) )
			{
				if constexpr ( F.int64 )
					bits = zigzag_encode( static_cast<int64_t>( bits ) );
				else
					bits = zigzag_encode( static_cast<int32_t>( bits ) );
			}
		}
		return bits;
	}

	/// Writes the value of a scalar without a key.
	static inline void emit_scalar( writer_t& sink, uint8_t code, emit_scalar_t bits )
	{
		if constexpr ( F.fixed32 || F.fixed64 )
		{
			switch ( wire_of_scalar( code ) )
			{
				case wire_type::FIXED32:
					if constexpr ( F.fixed32 )
						sink.write_fixed32( static_cast<uint32_t>( bits ) );
					return;
				case wire_type::FIXED64:
					if constexpr ( F.fixed64 )
						sink.write_fixed64( bits );
					return;
				default: break;
			}
		}
		sink.write_varint( bits );
	}

	/// Writes a string or bytes field. Bit 31 of `number` selects explicit presence.
	static inline void emit_bytes( writer_t& sink, uint32_t number, std::span<const uint8_t> bytes )
	{
		const bool always = has_explicit_presence && ( number & emit_always_flag ) != 0;
		if ( !always && bytes.empty() )
			return;

		sink.write_key( has_explicit_presence ? ( number & ~emit_always_flag ) : number, wire_type::LENGTH_DELIMITED );
		sink.write_varint( static_cast<typename writer_t::varint_t>( bytes.size() ) );
		sink.write_bytes( bytes );
	}

	/// Encoded size of the fields of the message at `object`, without key and
	/// length prefix. A writer without a span only counts, so the size and the
	/// bytes come from one code path.
	MICROPB_ENTRY static inline size_t encoded_size( const value_desc& message, const void* object )
	{
		writer_t sink;
		emit_message( sink, message, object );
		return sink.size();
	}

	/// Writes a field of a message type: the key, the length prefix and the fields.
	static inline void emit_submessage( writer_t& sink, uint32_t number, const value_desc& message, const void* object )
	{
		if constexpr ( F.max_depth != 0 )
		{
			if ( depth_access::depth( sink ) >= F.max_depth )
			{
				depth_access::fail( sink );
				return;
			}
			depth_access::enter( sink );
		}

		// The length prefix comes before the fields, so measure them first.
		writer_t counter = depth_access::counter( sink );
		emit_message( counter, message, object );
		if constexpr ( F.max_depth != 0 )
		{
			if ( depth_access::depth_exceeded( counter ) )
			{
				depth_access::fail( sink );
				return;
			}
		}

		sink.write_key( number, wire_type::LENGTH_DELIMITED );
		sink.write_varint( static_cast<typename writer_t::varint_t>( counter.size() ) );
		if ( sink.counts_only() )
			sink.advance( counter.size() );
		else
			emit_message( sink, message, object );

		if constexpr ( F.max_depth != 0 )
			depth_access::leave( sink );
	}

	static inline void emit_packed_elements( writer_t& out, const sequence_desc& sequence, const sequence_view& items )
	{
		const uint8_t code = sequence.element->scalar;
		const auto* ptr = static_cast<const unsigned char*>( items.data );
		for ( size_t i = 0; i < items.count; ++i, ptr += sequence.element_size )
			emit_scalar( out, code, load_scalar( ptr, code ) );
	}

	/// Writes the scalar elements of a repeated field as one packed field. `items`
	/// must not be empty: with no items, the function writes a key and the length
	/// 0, which `protoc` does not write.
	static inline void emit_packed( writer_t& sink,
	                                uint32_t number,
	                                const sequence_desc& sequence,
	                                const sequence_view& items )
	{
		if constexpr ( F.fast )
		{
			const uint8_t code = sequence.element->scalar;
			const bool fixed = ( F.fixed32 || F.fixed64 ) && ( code & scalar_fixed ) != 0;

			// The length prefix comes before the values, so measure them first.
			size_t payload_size = 0;
			if ( fixed )
			{
				payload_size = items.count * sequence.element_size;
			}
			else
			{
				const auto* ptr = static_cast<const unsigned char*>( items.data );
				for ( size_t i = 0; i < items.count; ++i, ptr += sequence.element_size )
					payload_size += varint_size( load_scalar( ptr, code ) );
			}

			sink.write_key( number, wire_type::LENGTH_DELIMITED );
			sink.write_varint( static_cast<typename writer_t::varint_t>( payload_size ) );
			if ( sink.counts_only() )
			{
				sink.advance( payload_size );
				return;
			}

			if ( fixed )
			{
				if constexpr ( std::endian::native == std::endian::little )
				{
					sink.write_bytes( std::span<const uint8_t>( static_cast<const uint8_t*>( items.data ), payload_size ) );
					return;
				}
				const auto* ptr = static_cast<const unsigned char*>( items.data );
				for ( size_t i = 0; i < items.count; ++i, ptr += sequence.element_size )
					emit_scalar( sink, code, load_scalar( ptr, code ) );
			}
			else
			{
				const auto* ptr = static_cast<const unsigned char*>( items.data );
				for ( size_t i = 0; i < items.count; ++i, ptr += sequence.element_size )
					sink.write_varint( load_scalar( ptr, code ) );
			}
		}
		else
		{
			writer_t counter;
			emit_packed_elements( counter, sequence, items );
			sink.write_key( number, wire_type::LENGTH_DELIMITED );
			sink.write_varint( static_cast<typename writer_t::varint_t>( counter.size() ) );
			emit_packed_elements( sink, sequence, items );
		}
	}

	/// Writes one field. Bit 31 of `number` (`emit_always_flag`) selects explicit
	/// presence: the function writes the field also when its value is the default value.
	static inline void emit_value( writer_t& sink, uint32_t number, const value_desc& type, const void* value )
	{
		const uint32_t field_number = has_explicit_presence ? ( number & ~emit_always_flag ) : number;
		if constexpr ( scalar_only )
		{
			const emit_scalar_t bits = load_scalar( value, type.scalar );
			if ( ( has_explicit_presence && ( number & emit_always_flag ) != 0 ) || bits != 0 )
			{
				sink.write_key( field_number, wire_of_scalar( type.scalar ) );
				emit_scalar( sink, type.scalar, bits );
			}
			return;
		}
		switch ( type.kind )
		{
			case field_kind::SCALAR: {
				// Zero bits mean the default value. `-0.0` has a sign bit, so the codec writes it.
				const emit_scalar_t bits = load_scalar( value, type.scalar );
				if ( ( has_explicit_presence && ( number & emit_always_flag ) != 0 ) || bits != 0 )
				{
					sink.write_key( field_number, wire_of_scalar( type.scalar ) );
					emit_scalar( sink, type.scalar, bits );
				}
				break;
			}
			case field_kind::STRING:
			case field_kind::BYTES:
			case field_kind::FIXED_BYTES: {
				if constexpr ( F.has_string_or_bytes() )
				{
					std::span<const uint8_t> bytes;
					if ( F.fixed_bytes && type.kind == field_kind::FIXED_BYTES )
					{
						// The length is never 0 here, except for an array of length 0.
						bytes = { static_cast<const uint8_t*>( value ), type.size };
					}
					else if ( ( F.owned_string || F.owned_bytes ) &&
					          ( ( !F.view_string && !F.view_bytes ) || type.sequence != nullptr ) )
					{
						const sequence_view items = view_of( *type.sequence, const_cast<void*>( value ) );
						bytes = { static_cast<const uint8_t*>( items.data ), items.count };
					}
					else if constexpr ( F.view_string || F.view_bytes )
					{
						if ( F.view_string && ( !F.view_bytes || type.kind == field_kind::STRING ) )
						{
							std::string_view text;
							std::memcpy( static_cast<void*>( &text ), value, sizeof text );
							bytes = { reinterpret_cast<const uint8_t*>( text.data() ), text.size() };
						}
						else if constexpr ( F.view_bytes )
						{
							std::memcpy( static_cast<void*>( &bytes ), value, sizeof bytes );
						}
					}
					emit_bytes( sink, number, bytes );
				}
				break;
			}
			case field_kind::MESSAGE:
				if constexpr ( F.submessage )
					emit_submessage( sink, field_number, type, value );
				break;
			case field_kind::OPTIONAL:
			case field_kind::POINTER: {
				if constexpr ( F.optional || F.pointer )
				{
					const value_desc* inner;
					const void* held = value;
					if ( F.optional && ( !F.pointer || type.kind == field_kind::OPTIONAL ) )
					{
						if ( !*static_cast<const bool*>( member_at( value, type.words ) ) )
							break;
						inner = type.inner;
					}
					else if constexpr ( F.pointer )
					{
						std::memcpy( &held, value, sizeof held );
						if ( held == nullptr )
							break;
						inner = type.pointer->value;
					}
					emit_value( sink, number | emit_always_flag, *inner, held );
				}
				break;
			}
			case field_kind::REPEATED: {
				if constexpr ( F.has_repeated() )
				{
					const sequence_desc& sequence = *type.sequence;
					const value_desc& element = *sequence.element;
					const sequence_view items = view_of( sequence, const_cast<void*>( value ) );
					if ( items.count == 0 )
						break;

					if constexpr ( F.repeated_compound || F.map )
					{
						if ( element.kind != field_kind::SCALAR )
						{
							for ( size_t i = 0; i < items.count; ++i )
								emit_value( sink, number | emit_always_flag, element, member_at( items.data, i * sequence.element_size ) );
							break;
						}
					}

					if constexpr ( F.repeated_scalar )
						emit_packed( sink, field_number, sequence, items );
				}
				break;
			}
			case field_kind::ONEOF:
				// `emit_message` writes the active alternative of a oneof.
				break;
		}
	}

	/// Writes the fields of the message at `object` in ascending field number.
	static inline void emit_message( writer_t& sink, const value_desc& message, const void* object )
	{
		const value_desc* const* subs = message_subs( message );
		const uint16_t* words = message_words( message );
		const size_t total_words = message_word_count( message );
		const uint32_t always_flag = ( F.map && ( message.words & message_always_emit ) != 0 ) ? emit_always_flag : 0;
		uint32_t prev = 0;
		for ( size_t pos = 0; pos < total_words; )
		{
			if constexpr ( F.fast )
			{
				const uint16_t w0 = words[pos];
				if ( F.table == table_format::SHORT || ( w0 & 0x8000u ) == 0 )
				{
					const auto op = static_cast<uint8_t>( w0 & 0x1Fu );
					if ( op < op_string )
					{
						prev += ( ( w0 >> 12 ) & 7u ) + 1u;
						++pos;
						const emit_scalar_t bits = load_scalar( member_at( object, ( w0 >> 5 ) & 0x7Fu ), op );
						if ( always_flag != 0 || bits != 0 )
						{
							sink.write_key( prev, wire_of_scalar( op ) );
							emit_scalar( sink, op, bits );
						}
						continue;
					}
				}
			}

			const field_entry field = decode_entry( words, pos, prev );
			prev = field.number;
			const value_desc type = resolve_type( subs, field );
			const void* member = member_at( object, field.offset );
			if constexpr ( F.oneof )
			{
				if ( field.alternative != 0 )
				{
					if ( oneof_index( type, member ) == field.alternative )
						emit_value( sink, field.number | emit_always_flag, *type.oneof[field.alternative - 1], member );
					continue;
				}
			}
			emit_value( sink, field.number | always_flag, type, member );
		}
	}

	MICROPB_ENTRY static inline std::expected<size_t, error> encode(
	  const value_desc& message, const void* object, writer_t& sink )
	{
		const size_t start = sink.size();
		depth_access::reset( sink );
		emit_message( sink, message, object );
		if constexpr ( F.max_depth != 0 )
			if ( depth_access::depth_exceeded( sink ) )
				return std::unexpected( error::MAX_DEPTH_EXCEEDED );
		if ( !sink.fits() )
			return std::unexpected( error::BUFFER_TOO_SMALL );
		return sink.size() - start;
	}

	//////////////////////////////////////////////////////////////////////////////

	/// Stores a scalar from the value that the wire carries. Returns `false` and
	/// leaves `value` unchanged when a varint or ZigZag value does not fit the
	/// target integer or enum type.
	[[nodiscard]] static inline bool store_scalar( void* value, uint8_t code, uint64_t bits )
	{
		if constexpr ( F.bool_scalar )
		{
			if ( code == scalar_bool )
			{
				const uint8_t flag = bits != 0;
				std::memcpy( value, &flag, sizeof flag );
				return true;
			}
		}
		if constexpr ( F.zigzag )
		{
			if ( is_scalar_zigzag( code ) )
			{
				if constexpr ( F.int64 )
					bits = static_cast<uint64_t>( zigzag_decode( bits ) );
				else
				{
					if ( ( bits >> 32 ) != 0 )
						return false;
					bits = static_cast<uint64_t>( static_cast<int64_t>( zigzag_decode( static_cast<uint32_t>( bits ) ) ) );
				}
			}
		}

		const bool sign = ( ( F.signed_varint || F.zigzag ) && ( code & scalar_signed ) != 0 ) ||
		                  ( F.unsigned_enum32 && code == scalar_enum );
		if constexpr ( !F.narrow_int && !F.int64 )
		{
			const auto narrow = static_cast<uint32_t>( bits );
			if ( ( sign ? static_cast<uint64_t>( static_cast<int32_t>( narrow ) ) : narrow ) != bits )
				return false;
			std::memcpy( value, &narrow, sizeof narrow );
			return true;
		}
		else
		{
			switch ( code & scalar_size_mask )
			{
				case 0:
					if constexpr ( F.narrow_int )
					{
						const auto narrow = static_cast<uint8_t>( bits );
						if ( ( sign ? static_cast<uint64_t>( static_cast<int8_t>( narrow ) ) : narrow ) != bits )
							return false;
						std::memcpy( value, &narrow, sizeof narrow );
						return true;
					}
					return false;
				case 1:
					if constexpr ( F.narrow_int )
					{
						const auto narrow = static_cast<uint16_t>( bits );
						if ( ( sign ? static_cast<uint64_t>( static_cast<int16_t>( narrow ) ) : narrow ) != bits )
							return false;
						std::memcpy( value, &narrow, sizeof narrow );
						return true;
					}
					return false;
				case 2: {
					const auto narrow = static_cast<uint32_t>( bits );
					if ( ( sign ? static_cast<uint64_t>( static_cast<int32_t>( narrow ) ) : narrow ) != bits )
						return false;
					std::memcpy( value, &narrow, sizeof narrow );
					return true;
				}
				default:
					if constexpr ( F.int64 )
						std::memcpy( value, &bits, sizeof bits );
					return true;
			}
		}
	}

	/// Reads the value of a scalar without a key. Returns 0 when the read fails.
	[[nodiscard]] static inline uint64_t read_scalar( reader_t& in, uint8_t code )
	{
		if constexpr ( F.fixed32 || F.fixed64 )
		{
			switch ( wire_of_scalar( code ) )
			{
				case wire_type::FIXED32:
					if constexpr ( F.fixed32 )
						return in.read_fixed32();
					return 0;
				case wire_type::FIXED64:
					if constexpr ( F.fixed64 )
						return in.read_fixed64();
					return 0;
				default: break;
			}
		}
		return in.read_varint();
	}

	/// Capacity of the arena block at `data`: a `size_t` just before the first
	/// item. 0 for a span without a block.
	[[nodiscard]] static inline size_t block_capacity( const void* data )
	{
		size_t capacity = 0;
		if ( data != nullptr )
			std::memcpy( &capacity, static_cast<const unsigned char*>( data ) - sizeof capacity, sizeof capacity );
		return capacity;
	}

	/// Capacity of the sequence at `items` for `decode`. The capacity of a span is
	/// the capacity of its arena block.
	[[nodiscard]] static inline size_t decode_capacity( const sequence_desc& sequence, const sequence_view& items )
	{
		if constexpr ( F.span_sequence )
			if ( const span_desc* span = sequence_span( sequence ); span != nullptr && span->bind != nullptr )
				return block_capacity( items.data );
		return sequence.capacity;
	}

	/// Elements of a repeated field in the value of one record, which the function
	/// reads from `in`. 0 for a wrong wire type and for a read that fails.
	[[nodiscard]] static inline size_t count_record( reader_t& in, wire_type wire, const sequence_desc& sequence )
	{
		const value_desc& element = *sequence.element;
		if ( element.kind == field_kind::SCALAR && wire == wire_type::LENGTH_DELIMITED )
		{
			const std::span<const uint8_t> bytes = in.read_length_delimited();
			if ( element.scalar & scalar_fixed )
				return bytes.size() >> ( element.scalar & scalar_size_mask );

			// Each varint ends with a byte without bit 7.
			const auto last = []( uint8_t byte ) { return ( byte & 0x80 ) == 0; };
			return static_cast<size_t>( std::count_if( bytes.begin(), bytes.end(), last ) );
		}

		const bool match = wire == wire_of( element );
		in.skip( wire );
		return match && !in.failed() ? 1 : 0;
	}

	/// Elements of the field `key.number` from the record at `in` to the end of the
	/// message. `in` is a copy of the reader after the key of the record. A read
	/// that fails ends the count.
	[[nodiscard]] static inline size_t count_elements( reader_t in, field_key key, const sequence_desc& sequence )
	{
		size_t count = count_record( in, key.type, sequence );
		while ( !in.empty() )
		{
			const field_key next = in.read_key();
			if ( in.failed() )
				break;

			if ( next.number == key.number )
				count += count_record( in, next.type, sequence );
			else
				in.skip( next.type );
		}
		return count;
	}

	/// Takes a block for `capacity` items from `memory`, copies `items` into it and
	/// sets the span at `value` to it. `false` when the arena is full.
	[[nodiscard]] static inline bool grow(
	  const sequence_desc& sequence, void* value, const sequence_view& items, size_t capacity, arena* memory )
	{
		// The block has `header` bytes with the capacity at their end, then the items.
		const size_t alignment = std::max<size_t>( sequence.span->element_align, alignof( size_t ) );
		const size_t header = ( sizeof( size_t ) + alignment - 1 ) & ~( alignment - 1 );
		if ( memory == nullptr || capacity > ( size_t( -1 ) - header ) / sequence.element_size )
			return false;

		auto* block =
		  static_cast<unsigned char*>( memory->allocate( header + capacity * sequence.element_size, alignment ) );
		if ( block == nullptr )
			return false;

		unsigned char* data = block + header;
		std::memcpy( data - sizeof capacity, &capacity, sizeof capacity );
		// `memcpy` makes the objects in the block: each element type is implicit-lifetime.
		if ( items.count != 0 )
			std::memcpy( data, items.data, items.count * sequence.element_size );
		sequence.span->bind( value, data, items.count );
		return true;
	}

	/// Makes space in the arena block of the span at `value` for the elements of
	/// the record at `ctx.in`. `false` when the arena is full.
	[[nodiscard]] static inline bool reserve(
	  decode_context& ctx, field_key key, const sequence_desc& sequence, void* value )
	{
		if constexpr ( F.span_sequence )
		{
			// Only a span that `decode` did not bind can have more items than its block.
			const sequence_view items = view_of( sequence, value );
			const size_t capacity = decode_capacity( sequence, items );
			if ( items.count > capacity )
				return false;

			reader_t& in = ctx.in;
			reader_t record = in;
			const size_t needed = count_record( record, key.type, sequence );
			if ( record.failed() )
			{
				in.absorb( record );
				return true;
			}
			if ( needed <= capacity - items.count )
				return true;
			return grow( sequence, value, items, items.count + count_elements( in, key, sequence ), ctx.memory );
		}
		else
		{
			static_cast<void>( ctx );
			static_cast<void>( key );
			static_cast<void>( sequence );
			static_cast<void>( value );
			return false;
		}
	}

	[[nodiscard]] static inline bool decode_value_thunk(
	  void* raw_ctx, wire_type wire, const value_desc& type, void* value )
	{
		auto& ctx = *static_cast<decode_context*>( raw_ctx );
		decode_value( ctx, wire, type, value );
		return !ctx.in.failed();
	}

	/// Reads one element from `ctx.in` into the next free item of the sequence at
	/// `value`. A full sequence is an error: the function examines the capacity
	/// before it reads the element.
	static inline void decode_element( decode_context& ctx, wire_type wire, const sequence_desc& sequence, void* value )
	{
		if constexpr ( F.map )
		{
			if ( is_map_storage( sequence.storage ) )
			{
				if ( !sequence.map_decode( &ctx, wire, sequence, value, decode_value_thunk ) )
					ctx.in.fail( error::CAPACITY_EXCEEDED );
				return;
			}
		}

		reader_t& in = ctx.in;
		const sequence_view items = view_of( sequence, value );
		if constexpr ( F.span_sequence )
		{
			const span_desc* span = sequence.storage == sequence_storage::ACCESSOR ? sequence.span : nullptr;
			const bool bound = span != nullptr && span->bind != nullptr;
			const size_t capacity = bound ? block_capacity( items.data ) : sequence.capacity;
			if ( items.count >= capacity )
				return in.fail( bound ? error::TRUNCATED : error::CAPACITY_EXCEEDED );

			void* item = member_at( items.data, items.count * sequence.element_size );
			if ( span != nullptr && span->construct != nullptr )
				span->construct( item );
			if constexpr ( F.repeated_compound || F.map )
				std::memset( item, 0, sequence.element_size );
			decode_value( ctx, wire, *sequence.element, item );
			if ( in.failed() )
				return;

			if ( bound )
				span->bind( value, items.data, items.count + 1 );
			else
				store_count( sequence, value, items.count + 1 );
		}
		else
		{
			if ( items.count >= sequence.capacity )
				return in.fail( error::CAPACITY_EXCEEDED );

			void* item = member_at( items.data, items.count * sequence.element_size );
			if constexpr ( F.repeated_compound || F.map )
				std::memset( item, 0, sequence.element_size );
			decode_value( ctx, wire, *sequence.element, item );
			if ( in.failed() )
				return;

			store_count( sequence, value, items.count + 1 );
		}
	}

	[[nodiscard]] static inline bool is_bound_span( const sequence_desc& sequence )
	{
		if constexpr ( F.span_sequence )
		{
			const span_desc* span = sequence_span( sequence );
			return span != nullptr && span->bind != nullptr;
		}
		else
		{
			static_cast<void>( sequence );
			return false;
		}
	}

	[[nodiscard]] static inline error capacity_error( const sequence_desc& sequence )
	{
		return is_bound_span( sequence ) ? error::TRUNCATED : error::CAPACITY_EXCEEDED;
	}

	static inline void commit_count( const sequence_desc& sequence, void* value, void* data, size_t count )
	{
		if constexpr ( F.span_sequence )
		{
			if ( is_bound_span( sequence ) )
			{
				sequence.span->bind( value, data, count );
				return;
			}
		}
		else
		{
			static_cast<void>( data );
		}
		store_count( sequence, value, count );
	}

	/// Reads a packed scalar record into `value`. Scalar elements are trivially
	/// copyable and implicit-lifetime, so the loop writes directly into storage.
	static inline void decode_packed_scalars( reader_t& in, const sequence_desc& sequence, void* value )
	{
		const std::span<const uint8_t> bytes = in.read_length_delimited();
		if ( in.failed() || bytes.empty() )
			return;

		const sequence_view items = view_of( sequence, value );
		const error full_err = capacity_error( sequence );
		const size_t capacity = decode_capacity( sequence, items );
		const uint8_t code = sequence.element->scalar;
		const size_t elem_size = sequence.element_size;
		size_t count = items.count;
		auto* dst = static_cast<unsigned char*>( member_at( items.data, count * elem_size ) );

		if ( ( F.fixed32 || F.fixed64 ) && ( code & scalar_fixed ) != 0 )
		{
			const unsigned shift = code & scalar_size_mask;
			const size_t full = bytes.size() >> shift;
			const size_t avail = capacity - count;
			const size_t copy_count = std::min( full, avail );

			if ( copy_count != 0 )
			{
				if constexpr ( std::endian::native == std::endian::little )
				{
					std::memcpy( dst, bytes.data(), copy_count << shift );
				}
				else
				{
					reader_t packed( bytes.first( copy_count << shift ) );
					for ( size_t i = 0; i < copy_count; ++i, dst += elem_size )
						static_cast<void>( store_scalar( dst, code, read_scalar( packed, code ) ) );
				}
				count += copy_count;
			}

			if ( full > avail )
				in.fail( full_err );
			else if ( ( bytes.size() & ( elem_size - 1 ) ) != 0 )
				in.fail( count >= capacity ? full_err : error::TRUNCATED );
		}
		else
		{
			reader_t packed( bytes );
			while ( !packed.empty() )
			{
				if ( count >= capacity )
				{
					in.fail( full_err );
					break;
				}
				const uint64_t bits = packed.read_varint();
				if ( packed.failed() )
				{
					in.absorb( packed );
					break;
				}
				if ( !store_scalar( dst, code, bits ) )
				{
					in.fail( error::OUT_OF_RANGE );
					break;
				}
				dst += elem_size;
				++count;
			}
		}

		if ( count != items.count )
			commit_count( sequence, value, items.data, count );
	}

	/// Reads one record of a repeated field. A scalar element can be a packed
	/// record or a single value, also mixed in one message.
	static inline void decode_repeated( decode_context& ctx, field_key key, const sequence_desc& sequence, void* value )
	{
		reader_t& in = ctx.in;
		const value_desc& element = *sequence.element;
		const wire_type elem_wire =
		  ( F.repeated_compound || F.map ) ? wire_of( element ) : wire_of_scalar( element.scalar );
		const bool packed = F.repeated_scalar &&
		                    ( ( !F.repeated_compound && !F.map ) || element.kind == field_kind::SCALAR ) &&
		                    key.type == wire_type::LENGTH_DELIMITED;
		if ( !packed && key.type != elem_wire )
			return in.fail( error::WIRE_TYPE_MISMATCH );

		if constexpr ( F.span_sequence )
		{
			if ( sequence.storage == sequence_storage::ACCESSOR && sequence.span->bind != nullptr &&
			     ctx.reserve_span != nullptr && !ctx.reserve_span( ctx, key, sequence, value ) )
				return in.fail( error::ARENA_FULL );
		}

		if constexpr ( F.repeated_scalar )
		{
			if ( packed )
			{
				if constexpr ( F.fast )
				{
					decode_packed_scalars( in, sequence, value );
				}
				else
				{
					decode_context sub{ reader_t( in.read_length_delimited() ), {}, {} };
					while ( !sub.in.empty() )
						decode_element( sub, elem_wire, sequence, value );
					in.absorb( sub.in );
				}
				return;
			}
		}
		decode_element( ctx, key.type, sequence, value );
	}

	[[nodiscard]] static inline bool copy_view( decode_context& ctx, std::span<const uint8_t>& bytes )
	{
		if constexpr ( F.copy_view )
		{
			const uint8_t* ptr = nullptr;
			if ( !bytes.empty() )
			{
				void* copy = ctx.memory != nullptr ? ctx.memory->allocate( bytes.size(), 1 ) : nullptr;
				if ( copy == nullptr )
				{
					ctx.in.fail( error::ARENA_FULL );
					return false;
				}
				std::memcpy( copy, bytes.data(), bytes.size() );
				ptr = static_cast<const uint8_t*>( copy );
			}
			bytes = { ptr, bytes.size() };
			return true;
		}
		else
		{
			static_cast<void>( ctx );
			static_cast<void>( bytes );
			return false;
		}
	}

	static inline void decode_string_bytes(
	  decode_context& ctx, const value_desc& type, std::span<const uint8_t> bytes, void* value )
	{
		if constexpr ( F.view_string || F.view_bytes )
		{
			if ( ( !F.owned_string && !F.owned_bytes ) || type.sequence == nullptr )
			{
				if constexpr ( F.copy_view )
					if ( !copy_view( ctx, bytes ) )
						return;
				if ( F.view_string && ( !F.view_bytes || type.kind == field_kind::STRING ) )
				{
					const std::string_view text( reinterpret_cast<const char*>( bytes.data() ), bytes.size() );
					std::memcpy( value, static_cast<const void*>( &text ), sizeof text );
				}
				else if constexpr ( F.view_bytes )
				{
					std::memcpy( value, static_cast<const void*>( &bytes ), sizeof bytes );
				}
				return;
			}
		}

		if constexpr ( F.owned_string || F.owned_bytes )
		{
			if ( bytes.size() > type.sequence->capacity )
				return ctx.in.fail( error::CAPACITY_EXCEEDED );
			if ( !bytes.empty() )
				std::memcpy( value, bytes.data(), bytes.size() );
			if constexpr ( F.owned_string )
				if ( !F.owned_bytes || type.kind == field_kind::STRING )
					static_cast<char*>( value )[bytes.size()] = '\0';
			store_count( *type.sequence, value, bytes.size() );
		}
	}

	static inline void decode_fixed_bytes(
	  reader_t& in, const value_desc& type, std::span<const uint8_t> bytes, void* value )
	{
		// Input that is shorter than the array leaves the remaining bytes 0.
		if ( bytes.size() > type.size )
			return in.fail( error::CAPACITY_EXCEEDED );
		std::memset( value, 0, type.size );
		if ( !bytes.empty() )
			std::memcpy( value, bytes.data(), bytes.size() );
	}

	static inline void decode_submessage(
	  decode_context& ctx, const value_desc& type, std::span<const uint8_t> bytes, void* value )
	{
		if constexpr ( F.max_depth != 0 )
		{
			if ( depth_access::depth( ctx.in ) >= F.max_depth )
				return ctx.in.fail( error::MAX_DEPTH_EXCEEDED );
		}
		// The codec does not reset the message: a second occurrence merges into the first.
		decode_context nested{ depth_access::nested( ctx.in, bytes ), ctx.memory, ctx.reserve_span };
		decode_message( nested, type, value );
		ctx.in.absorb( nested.in );
	}

	/// Reads the value of one field that is not repeated into `value`. Sets
	/// `error::WIRE_TYPE_MISMATCH` when `wire` does not match `type`. A read that
	/// fails does not change a scalar, a string or a bytes field.
	static inline void decode_value( decode_context& ctx, wire_type wire, const value_desc& type, void* value )
	{
		reader_t& in = ctx.in;
		if ( wire != wire_of( type ) )
			return in.fail( error::WIRE_TYPE_MISMATCH );

		if ( scalar_only || type.kind == field_kind::SCALAR )
		{
			const uint64_t bits = read_scalar( in, type.scalar );
			if ( !in.failed() && !store_scalar( value, type.scalar, bits ) )
				in.fail( error::OUT_OF_RANGE );
			return;
		}

		if constexpr ( F.optional || F.pointer )
		{
			if ( ( F.optional && type.kind == field_kind::OPTIONAL ) || ( F.pointer && type.kind == field_kind::POINTER ) )
			{
				// A new value starts from the reset state, as each member of `msg` does.
				const value_desc* inner;
				void* held = value;
				if ( F.optional && ( !F.pointer || type.kind == field_kind::OPTIONAL ) )
				{
					inner = type.inner;
					auto* has = static_cast<bool*>( member_at( value, type.words ) );
					if ( !*has )
					{
						*has = true;
						std::memset( value, 0, type.words );
					}
				}
				else if constexpr ( F.pointer )
				{
					inner = type.pointer->value;
					std::memcpy( &held, value, sizeof held );
					if ( held == nullptr )
					{
						held = type.pointer->allocate( ctx.memory );
						if ( held == nullptr )
							return in.fail( error::ARENA_FULL );
						std::memcpy( value, &held, sizeof held );
					}
				}
				return decode_value( ctx, wire, *inner, held );
			}
		}

		if constexpr ( F.has_string_or_bytes() || F.submessage )
		{
			// All other kinds are length-delimited. The bytes are a view into the input.
			const std::span<const uint8_t> bytes = in.read_length_delimited();
			if ( in.failed() )
				return;

			constexpr bool has_var_bytes = F.view_string || F.view_bytes || F.owned_string || F.owned_bytes;
			if constexpr ( has_var_bytes && !F.fixed_bytes && !F.submessage )
				decode_string_bytes( ctx, type, bytes, value );
			else if constexpr ( !has_var_bytes && F.fixed_bytes && !F.submessage )
				decode_fixed_bytes( in, type, bytes, value );
			else if constexpr ( !has_var_bytes && !F.fixed_bytes && F.submessage )
				decode_submessage( ctx, type, bytes, value );
			else
			{
				switch ( type.kind )
				{
					case field_kind::STRING:
					case field_kind::BYTES:
						if constexpr ( has_var_bytes )
							decode_string_bytes( ctx, type, bytes, value );
						break;
					case field_kind::FIXED_BYTES:
						if constexpr ( F.fixed_bytes )
							decode_fixed_bytes( in, type, bytes, value );
						break;
					case field_kind::MESSAGE:
						if constexpr ( F.submessage )
							decode_submessage( ctx, type, bytes, value );
						break;
					default: break;
				}
			}
		}
	}

	/// Finds the entry of the field `number` in `words`.
	[[nodiscard]] static inline bool find_field_fast( const uint16_t* words,
	                                                  size_t total_words,
	                                                  uint32_t number,
	                                                  size_t& cursor,
	                                                  uint32_t& cursor_prev,
	                                                  field_entry& out )
	{
		for ( unsigned pass = 0; pass < 2; ++pass )
		{
			size_t pos = pass == 0 ? cursor : 0;
			uint32_t prev = pass == 0 ? cursor_prev : 0;
			const size_t stop = pass == 0 ? total_words : cursor;
			while ( pos < stop )
			{
				const uint16_t w0 = words[pos];
				uint32_t entry_number;
				size_t step;
				if ( F.table == table_format::SHORT || ( w0 & 0x8000u ) == 0 )
				{
					entry_number = prev + ( ( w0 >> 12 ) & 7u ) + 1u;
					step = 1;
				}
				else if ( F.table == table_format::WIDE && ( w0 >> 8 ) == 0xFFu )
				{
					entry_number = uint32_t{ words[pos + 1] } | ( uint32_t{ words[pos + 2] } << 16 );
					step = 5;
				}
				else
				{
					entry_number = words[pos + 1] & 0xFFFu;
					step = 2;
				}

				if ( entry_number == number )
				{
					cursor = pos;
					cursor_prev = prev;
					out = decode_entry( words, pos, prev );
					return true;
				}
				prev = entry_number;
				pos += step;
			}
		}
		return false;
	}

	[[nodiscard]] static inline bool find_field_small(
	  const uint16_t* words, size_t total_words, uint32_t number, field_entry& out )
	{
		uint32_t prev = 0;
		for ( size_t pos = 0; pos < total_words; )
		{
			out = decode_entry( words, pos, prev );
			if ( out.number == number )
				return true;
			prev = out.number;
		}
		return false;
	}

	/// Reads all fields of `ctx.in` into the message at `object`, until the end of
	/// the input or the first error. Does not reset the message: a field that
	/// occurs again changes the value that is there.
	static inline void decode_message( decode_context& ctx, const value_desc& message, void* object )
	{
		reader_t& in = ctx.in;
		const value_desc* const* subs = message_subs( message );
		const uint16_t* words = message_words( message );
		const size_t total_words = message_word_count( message );
		size_t cursor = 0;
		uint32_t cursor_prev = 0;
		while ( !in.empty() )
		{
			const field_key key = in.read_key();
			if ( in.failed() )
				return;

			field_entry field{};
			const bool found = [&] {
				if constexpr ( F.fast )
					return find_field_fast( words, total_words, key.number, cursor, cursor_prev, field );
				else
				{
					static_cast<void>( cursor );
					static_cast<void>( cursor_prev );
					return find_field_small( words, total_words, key.number, field );
				}
			}();
			if ( !found )
			{
				if constexpr ( F.reject_unknown )
					in.fail( error::UNKNOWN_FIELD );
				else
					in.skip( key.type );
				continue;
			}

			void* member = member_at( object, field.offset );
			if constexpr ( F.fast )
			{
				if ( field.base_op < op_string )
				{
					if ( key.type != wire_of_scalar( field.base_op ) )
						in.fail( error::WIRE_TYPE_MISMATCH );
					else
					{
						const uint64_t bits = read_scalar( in, field.base_op );
						if ( !in.failed() && !store_scalar( member, field.base_op, bits ) )
							in.fail( error::OUT_OF_RANGE );
					}
					continue;
				}
			}

			const value_desc type = resolve_type( subs, field );
			if constexpr ( F.has_repeated() )
			{
				if ( type.kind == field_kind::REPEATED )
				{
					decode_repeated( ctx, key, *type.sequence, member );
					continue;
				}
			}
			if constexpr ( F.oneof )
			{
				if ( field.alternative != 0 )
				{
					// A different active alternative gives way to a new one in the reset
					// state, as each member of `msg` has. The same alternative stays, so a
					// message merges. A wrong wire type fails without changing the oneof.
					const value_desc& alternative = *type.oneof[field.alternative - 1];
					if ( key.type != wire_of( alternative ) )
						return in.fail( error::WIRE_TYPE_MISMATCH );

					if ( oneof_index( type, member ) != field.alternative )
					{
						std::memset( member, 0, type.words );
						set_oneof_index( type, member, field.alternative );
					}
					decode_value( ctx, key.type, alternative, member );
					continue;
				}
			}
			decode_value( ctx, key.type, type, member );
		}
	}

	[[nodiscard]] static inline std::expected<size_t, error> decode_root( const value_desc& message,
	                                                                      std::span<const uint8_t> in,
	                                                                      void* object,
	                                                                      size_t object_size,
	                                                                      arena* memory,
	                                                                      sequence_reserver res )
	{
		std::memset( object, 0, object_size );

		decode_context ctx{ reader_t( in ), {}, {} };
		if constexpr ( F.span_sequence || F.pointer || F.copy_view )
			ctx.memory = memory;
		else
			static_cast<void>( memory );
		if constexpr ( F.span_sequence )
			ctx.reserve_span = res;
		else
			static_cast<void>( res );

		decode_message( ctx, message, object );
		if ( ctx.in.failed() )
			return std::unexpected( ctx.in.status().error() );
		return in.size();
	}

	MICROPB_ENTRY static inline std::expected<size_t, error> decode(
	  const value_desc& message, std::span<const uint8_t> in, void* object, size_t object_size, arena* memory )
	{
		return decode_root( message, in, object, object_size, memory, nullptr );
	}

	MICROPB_ENTRY static inline std::expected<size_t, error> decode_no_arena(
	  const value_desc& message, std::span<const uint8_t> in, void* object, size_t object_size )
	{
		return decode_root( message, in, object, object_size, nullptr, nullptr );
	}

	MICROPB_ENTRY static inline std::expected<size_t, error> decode_span(
	  const value_desc& message, std::span<const uint8_t> in, void* object, size_t object_size, arena& memory )
	{
		return decode_root( message, in, object, object_size, &memory, reserve );
	}
};

#undef MICROPB_ENTRY

} // namespace detail

////////////////////////////////////////////////////////////////////////////////

/// Feature-specialized codec sharing one interpreter for all messages covered by `F`.
template <feature_set F = default_features>
struct codec
{
	static constexpr feature_set features = detail::canonical_features( F );
	static constexpr uint64_t feature_key = detail::pack_features( F );

	using writer = basic_writer<feature_key & detail::writer_feature_mask>;
	using reader = basic_reader<feature_key & detail::reader_feature_mask>;

private:
	using impl = detail::engine<feature_key>;

	template <typename T>
	static consteval void check_features()
	{
		constexpr feature_set req = features_of<T>();
		static_assert( features.table == table_format::WIDE || req.table != table_format::WIDE,
		               "pb: wide_table_required: enable table_format::WIDE in pb::feature_set (or use pb::all_features) "
		               "for tags > 4095, offsets > 4095, more than 73 compound types, multiple oneofs, or more than 32 "
		               "oneof alternatives" );
		static_assert( features.covers( req ),
		               "pb: unsupported_feature: pb::codec feature_set does not cover all features used by this message" );
	}

public:
	/// Size in bytes of the encoding of `msg`.
	template <typename T>
	[[nodiscard]] static size_t encoded_size( const T& msg )
	{
		check_features<T>();
		return impl::encoded_size( detail::value_descriptor<T>::value, &msg );
	}

	/// Encodes `msg` into `sink` in proto3 wire format and returns the number of
	/// bytes that this call wrote.
	template <typename T>
	[[nodiscard]] static std::expected<size_t, error> encode( const T& msg, writer& sink )
	{
		check_features<T>();
		return impl::encode( detail::value_descriptor<T>::value, &msg, sink );
	}

	/// Encodes `msg` into `out` in proto3 wire format and returns the number of
	/// bytes that it wrote.
	template <typename T>
	[[nodiscard]] static std::expected<size_t, error> encode( const T& msg, std::span<uint8_t> out )
	{
		check_features<T>();
		writer sink( out );
		return impl::encode( detail::value_descriptor<T>::value, &msg, sink );
	}

	/// Decodes `in` into `msg` using `memory` for `std::span<const T>`, `const T*`,
	/// and (when `feature_set::copy_view` is `true`) copied `std::string_view` / `std::span<const uint8_t>` bytes.
	template <typename T>
	[[nodiscard]] static std::expected<size_t, error> decode( std::span<const uint8_t> in, T& msg, arena& memory )
	{
		check_features<T>();
		detail::check_decodable<T>();
		if constexpr ( detail::has_dynamic_span<T>() )
			return impl::decode_span( detail::value_descriptor<T>::value, in, &msg, sizeof( T ), memory );
		else
			return impl::decode( detail::value_descriptor<T>::value, in, &msg, sizeof( T ), &memory );
	}

	/// `decode` with caller-owned scratch bytes (`std::span<uint8_t>`, `uint8_t[N]`, or `std::array<uint8_t, N>`).
	template <typename T>
	[[nodiscard]] static std::expected<size_t, error> decode(
	  std::span<const uint8_t> in, T& msg, std::span<uint8_t> memory )
	{
		arena pool( memory );
		return decode( in, msg, pool );
	}

	/// `decode` for a message without a `std::span<const T>` repeated field,
	/// `const T*` message pointer, or copied view fields under `feature_set::copy_view`.
	template <typename T>
	[[nodiscard]] static std::expected<size_t, error> decode( std::span<const uint8_t> in, T& msg )
	{
		check_features<T>();
		detail::check_decodable<T>();
		detail::check_no_arena<T>();
		constexpr feature_set req = features_of<T>();
		static_assert( !( features.copy_view && ( req.view_string || req.view_bytes ) ),
		               "pb: decode_needs_arena: feature_set::copy_view requires a scratch buffer or pb::arena, "
		               "use decode( in, msg, memory )" );
		if constexpr ( !( features.span_sequence || features.pointer || features.copy_view ) )
			return impl::decode_no_arena( detail::value_descriptor<T>::value, in, &msg, sizeof( T ) );
		else
			return impl::decode( detail::value_descriptor<T>::value, in, &msg, sizeof( T ), nullptr );
	}
};

////////////////////////////////////////////////////////////////////////////////

/// Size in bytes of the encoding of `msg`.
template <typename T>
[[nodiscard]] size_t encoded_size( const T& msg )
{
	return codec<default_features>::encoded_size( msg );
}

/// Encodes `msg` into `sink` in proto3 wire format and returns the number of
/// bytes that this call wrote. Does not write past the span of `sink`. When
/// `sink` does not fit, returns `error::BUFFER_TOO_SMALL`.
template <typename T>
[[nodiscard]] std::expected<size_t, error> encode( const T& msg, writer& sink )
{
	return codec<default_features>::encode( msg, sink );
}

/// Encodes `msg` into `out` in proto3 wire format and returns the number of
/// bytes that it wrote. Does not write past `out`. When `out` is too small, returns
/// `error::BUFFER_TOO_SMALL`; the bytes of `out` that it wrote are not valid.
template <typename T>
[[nodiscard]] std::expected<size_t, error> encode( const T& msg, std::span<uint8_t> out )
{
	return codec<default_features>::encode( msg, out );
}

/// Decodes the proto3 message in `in` into `msg` and returns `in.size()`. Resets
/// `msg` first. On error, `msg` holds the fields that `decode` read before the
/// error. Decoded `std::string_view` and `std::span<const uint8_t>` fields point
/// directly into `in` (use `pb::codec<... | pb::feature_set{ .copy_view = true }>`
/// to copy view bytes into `memory`).
template <typename T>
[[nodiscard]] std::expected<size_t, error> decode( std::span<const uint8_t> in, T& msg, arena& memory )
{
	return codec<default_features>::decode( in, msg, memory );
}

/// `decode` with caller-owned scratch bytes (`std::span<uint8_t>`, a
/// `uint8_t[N]` array, or a `std::array<uint8_t, N>`).
template <typename T>
[[nodiscard]] std::expected<size_t, error> decode( std::span<const uint8_t> in, T& msg, std::span<uint8_t> memory )
{
	return codec<default_features>::decode( in, msg, memory );
}

/// `decode` for a message without a `std::span<const T>` repeated field or
/// `const T*` message pointer, also not in a nested message.
template <typename T>
[[nodiscard]] std::expected<size_t, error> decode( std::span<const uint8_t> in, T& msg )
{
	return codec<default_features>::decode( in, msg );
}

} // namespace pb
