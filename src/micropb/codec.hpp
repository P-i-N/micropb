#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <expected>
#include <new>
#include <span>
#include <stddef.h>
#include <stdint.h>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include <micropb/schema.hpp>
#include <micropb/types.hpp>
#include <micropb/wire.hpp>

// The codec has two parts.
// Part 1 makes descriptors: constant tables that say where each field of a
// message is and how to read and write it. Templates make them at compile
// time from `pb::fields_of`, independent of `pb::feature_set`.
// Part 2 is the interpreter (`engine<Key>`): one instantiation per packed
// `pb::feature_set` key that encodes and decodes all messages covered by it.

namespace pb {

namespace detail {

////////////////////////////////////////////////////////////////////////////////
// Part 1: descriptors

/// A scalar code tells the interpreter how to load and store a scalar. The low
/// two bits are log2 of the size in bytes. All codes fit in `0..19` so every
/// scalar fits in a 1-halfword (5-bit op) field entry.
inline constexpr uint8_t scalar_size_mask = 0x03;
/// The type has a sign: the loaded value sign-extends to 64 bits.
inline constexpr uint8_t scalar_signed = 0x04;
/// `bool`: 1 byte (`code == scalar_bool`).
inline constexpr uint8_t scalar_bool = 0x08;
/// Unsigned 32-bit enum (`code == scalar_enum`): `int32` on the wire, sign-extends bit 31.
inline constexpr uint8_t scalar_enum = 0x0A;
/// `sint8`..`sint64`: ZigZag varint (always combined with `scalar_signed`, so `0x0C..0x0F`).
inline constexpr uint8_t scalar_zigzag = 0x0C;
/// Fixed width on the wire: 4 bytes (`0x12`) or 8 bytes (`0x13`).
inline constexpr uint8_t scalar_fixed = 0x10;

[[nodiscard]] constexpr bool is_scalar_zigzag( uint8_t code )
{
	return ( code & scalar_zigzag ) == scalar_zigzag;
}

template <typename T, int_encoding Encoding = int_encoding::VARINT>
[[nodiscard]] consteval uint8_t scalar_code_of()
{
	constexpr uint8_t size = sizeof( T ) == 1 ? 0 : sizeof( T ) == 2 ? 1 : sizeof( T ) == 4 ? 2 : 3;

	if constexpr ( std::is_same_v<T, bool> )
		return scalar_bool;
	else if constexpr ( std::is_enum_v<T> )
	{
		if constexpr ( std::is_signed_v<std::underlying_type_t<T>> )
			return size | scalar_signed;
		else if constexpr ( sizeof( T ) == 4 )
			return scalar_enum;
		else
			return size;
	}
	else if constexpr ( Encoding == int_encoding::ZIGZAG )
		return size | scalar_zigzag;
	else if constexpr ( Encoding == int_encoding::FIXED || wire_type_of<T>() != wire_type::VARINT )
		return size | scalar_fixed;
	else
		return size | ( std::is_signed_v<T> ? scalar_signed : 0 );
}

struct sequence_desc;
struct pointer_desc;

/// How to read and write a value of one type. All members, elements, optional
/// values and alternatives of the same type share one descriptor.
struct value_desc
{
	field_kind kind;
	/// SCALAR: the scalar code. MESSAGE: the number of distinct compound types in `table`.
	/// ONEOF: size of `_index` in bytes (1).
	uint8_t scalar;
	/// MESSAGE: the number of `uint16_t` halfwords in `table` (bit 15 is `message_always_emit`).
	/// OPTIONAL: byte offset of `_has_value` inside `pb::optional` (equals `sizeof(T)`).
	/// ONEOF: byte offset of `_index` inside `pb::oneof` (equals `sizeof(_storage)`).
	uint16_t words;
	union
	{
		/// FIXED_BYTES: the number of bytes. 0 for SCALAR.
		uint32_t size;
		/// MESSAGE: `message_table_data`, or null when `words == 0`.
		const void* table;
		/// REPEATED, BYTES and `pb::string`. Null for the views `std::string_view` and `std::span<const uint8_t>`.
		const sequence_desc* sequence;
		/// OPTIONAL: descriptor of the held value type.
		const value_desc* inner;
		/// POINTER (`const T*`).
		const pointer_desc* pointer;
		/// ONEOF: array of `const value_desc*` for alternatives `1..K` (at index `alt - 1`).
		const value_desc* const* oneof;
	};
};

// Each field of a message encodes into 1, 2, or (under `table_format::WIDE`) 5
// `uint16_t` halfwords, sorted in ascending field number:
// - 1 halfword (bit 15 == 0): `[14:12 tag_delta - 1 (1..8)] [11:5 offset (0..127)] [4:0 op (0..31)]`
//     op 0..19:   inline SCALAR (`op` is the scalar code)
//     op 20:      inline STRING (`std::string_view`)
//     op 21:      inline BYTES view (`std::span<const uint8_t>`)
//     op 22..31:  compound member at `subs[op - 22]`
// - 2 halfwords (bit 15 == 1, `op != 127`): 31 bits across `(w0 << 16) | w1`:
//     `[30:24 op (0..126)] [23:12 offset (0..4095)] [11:0 number (1..4095)]`
//     op 22..94:  compound member at `subs[op - 22]`
//     op 95..126: ONEOF alternative `op - 94` (1..32) on `subs[0]`
// - 5 halfwords (`(w0 >> 8) == 0xFFu`, requires `table_format::WIDE`):
//     w0: `0xFF00u | base_op`
//     w1: `number & 0xFFFFu`
//     w2: `number >> 16`
//     w3: `offset`
//     w4: `(sub_idx << 8) | alternative`
inline constexpr uint8_t op_string = 20;
inline constexpr uint8_t op_bytes_view = 21;
inline constexpr uint8_t op_sub_base = 22;
inline constexpr uint8_t op_short_sub_limit = 10;
inline constexpr uint8_t op_sub_limit = 73;
inline constexpr uint8_t op_oneof_base = 95;
inline constexpr uint8_t op_oneof_max_alt = 32;

/// Unpacked entry of a message field table.
struct field_entry
{
	uint32_t number;
	uint16_t offset;
	/// 0 for a plain member, else the 1-based index of the `pb::oneof` alternative.
	uint16_t alternative;
	/// Index into `subs` when `base_op == op_sub_base`.
	uint16_t sub_idx;
	uint8_t base_op;
};

/// The items of a sequence at this moment.
struct sequence_view
{
	void* data;
	size_t count;
};

using sequence_accessor = sequence_view ( * )( void* sequence );

/// Sets the sequence to `count` items at `data`.
using sequence_binder = void ( * )( void* sequence, void* data, size_t count );

/// Makes a value-initialized element at `item`.
using item_constructor = void ( * )( void* item );

/// Decodes one value into `value` using the active interpreter; returns `false` on decode error.
using value_decoder = bool ( * )( void* ctx, wire_type wire, const value_desc& type, void* value );

/// Decodes one `pb::kv_pair` record and upserts it into a `pb::map`. Returns `false` on `CAPACITY_EXCEEDED`.
using map_decoder =
  bool ( * )( void* ctx, wire_type wire, const sequence_desc& sequence, void* value, value_decoder decode_fn );

inline constexpr uint16_t message_always_emit = 0x8000u;

enum class sequence_storage : uint8_t
{
	/// `pb::map` with a `uint8_t` count (`max_size <= 255`).
	MAP_8,
	/// `pb::map` with a `uint16_t` count (`max_size <= 65535`).
	MAP_16,
	/// `pb::repeated`, `pb::bytes`, `pb::string` with a `uint8_t` count (`max_size <= 255`).
	REPEATED_8,
	/// `pb::repeated`, `pb::bytes`, `pb::string` with a `uint16_t` count (`max_size <= 65535`).
	REPEATED_16,
	/// `std::array`: the items are at offset 0, the count is `capacity`.
	ARRAY,
	/// `std::span<const T>`: `span->access` gives the items.
	ACCESSOR,
};

/// Callbacks and alignment of a `std::span` sequence. Only span types make one.
struct span_desc
{
	sequence_accessor access;
	/// `std::span<const T>`: `decode` sets it to a block in the arena. Null for a fixed span.
	sequence_binder bind;
	/// `std::span<const T>`: makes each new item in the arena. Null when encode-only.
	item_constructor construct;
	uint16_t element_align;
};

struct sequence_desc
{
	const value_desc* element;
	union
	{
		/// Active for `sequence_storage::ACCESSOR`.
		const span_desc* span;
		/// Active for `sequence_storage::MAP_8` and `MAP_16`.
		map_decoder map_decode;
	};
	uint16_t element_size;
	uint16_t capacity;
	uint16_t count_offset;
	sequence_storage storage;
};

/// Allocates and zeroes a message of type `T` in `memory`.
using pointer_allocator = void* ( * )( arena* memory );

struct pointer_desc
{
	const value_desc* value;
	pointer_allocator allocate;
};

static_assert( sizeof( value_desc ) <= 2 * sizeof( void* ) );

template <typename T, int_encoding Encoding = int_encoding::VARINT>
struct value_descriptor
{
	static const value_desc value;
};

////////////////////////////////////////////////////////////////////////////////

/// The count member of `pb::repeated` is private. The codec reads and writes it
/// through this friend of the type.
struct sequence_access
{
	template <typename S>
	static constexpr size_t items_offset = offsetof( S, _items );
	template <typename S>
	static constexpr size_t count_offset = offsetof( S, _count );
	template <typename S>
	static constexpr size_t count_size = sizeof( typename S::count_type );
};

/// The storage and index members of `pb::oneof` are private. The codec reads
/// and writes them through this friend of the type.
struct oneof_access
{
	template <typename O>
	static constexpr size_t storage_offset = offsetof( O, _storage );
	template <typename O>
	static constexpr size_t storage_size = sizeof( decltype( std::declval<O>()._storage ) );
	template <typename O>
	static constexpr size_t index_offset = offsetof( O, _index );
	template <typename O>
	static constexpr size_t index_size = sizeof( typename O::index_type );
};

/// The storage and flag members of `pb::optional` are private. The codec reads
/// and writes them through this friend of the type.
struct optional_access
{
	template <typename O>
	static constexpr size_t storage_offset = offsetof( O, _storage );
	template <typename O>
	static constexpr size_t flag_offset = offsetof( O, _has_value );
};

/// Accessor of `std::span<const T>`. The span keeps its items in a different
/// object, so the interpreter cannot find the items from an offset.
template <typename S>
[[nodiscard]] sequence_view access_sequence( void* sequence )
{
	S& items = *static_cast<S*>( sequence );
	const void* data = items.data();
	return { const_cast<void*>( data ), items.size() };
}

/// Binder of `std::span<const T>`.
template <typename S>
void bind_span( void* sequence, void* data, size_t count )
{
	*static_cast<S*>( sequence ) = S( static_cast<const element_t<S>*>( data ), count );
}

/// Constructor of the element of `std::span<const T>`. Starts the lifetime of
/// an `E` object in raw arena storage before `decode_element` clears and fills it.
template <typename E>
void construct_item( void* item )
{
	::new ( item ) E();
}

/// Allocator of a `const T*` message pointer in `memory`.
template <typename T>
[[nodiscard]] void* allocate_pointer( arena* memory )
{
	if ( memory == nullptr )
		return nullptr;
	void* target = memory->allocate( sizeof( T ), alignof( T ) );
	if ( target != nullptr )
	{
		if constexpr ( std::is_default_constructible_v<T> )
			::new ( target ) T();
		std::memset( target, 0, sizeof( T ) );
	}
	return target;
}

/// Decodes one `pb::kv_pair` record and upserts it into a `pb::map`.
template <typename M>
[[nodiscard]] bool decode_map_entry(
  void* ctx, wire_type wire, const sequence_desc& sequence, void* value, value_decoder decode_fn )
{
	typename M::value_type entry{};
	std::memset( static_cast<void*>( &entry ), 0, sizeof entry );
	if ( !decode_fn( ctx, wire, *sequence.element, &entry ) )
		return true;
	return static_cast<M*>( value )->insert_or_assign( entry.key, entry.value );
}

template <typename S>
[[nodiscard]] consteval span_desc describe_span()
{
	using element = element_t<S>;
	constexpr auto align = static_cast<uint16_t>( alignof( element ) );
	if constexpr ( !is_fixed_span<S> )
	{
		// An element without a default constructor, for example with a `const`
		// member, is encode-only: it gets no constructor.
		item_constructor construct = nullptr;
		if constexpr ( std::is_default_constructible_v<element> )
			construct = construct_item<element>;
		return { access_sequence<S>, bind_span<S>, construct, align };
	}
	else
	{
		return { access_sequence<S>, nullptr, nullptr, align };
	}
}

template <typename S>
inline constexpr span_desc span_descriptor = describe_span<S>();

template <typename S, int_encoding Encoding = int_encoding::VARINT>
[[nodiscard]] consteval sequence_desc describe_sequence()
{
	if constexpr ( is_string<S> )
	{
		static_assert( sequence_access::items_offset<S> == 0 );
		static_assert( sequence_access::count_offset<S> <= max_offset,
		               "pb: member_offset_too_large: a member must be at an offset of 65535 bytes or less" );
		static_assert( S::max_size <= max_offset );
		constexpr auto storage =
		  sequence_access::count_size<S> == 1 ? sequence_storage::REPEATED_8 : sequence_storage::REPEATED_16;
		return { .element = nullptr,
		         .span = nullptr,
		         .element_size = 1,
		         .capacity = static_cast<uint16_t>( S::max_size ),
		         .count_offset = static_cast<uint16_t>( sequence_access::count_offset<S> ),
		         .storage = storage };
	}
	else
	{
		using element = element_t<S>;
		constexpr const value_desc* item = &value_descriptor<element, Encoding>::value;
		static_assert( sizeof( element ) <= max_offset );
		constexpr auto item_size = static_cast<uint16_t>( sizeof( element ) );
		static_assert( sequence_traits<S>::capacity <= max_offset );
		constexpr auto capacity = static_cast<uint16_t>( sequence_traits<S>::capacity );

		if constexpr ( is_repeated<S> || is_bytes<S> || is_map<S> )
		{
			static_assert( sequence_access::items_offset<S> == 0 );
			static_assert( sequence_access::count_offset<S> <= max_offset,
			               "pb: member_offset_too_large: a member must be at an offset of 65535 bytes or less" );
			if constexpr ( is_map<S> )
			{
				constexpr auto storage =
				  sequence_access::count_size<S> == 1 ? sequence_storage::MAP_8 : sequence_storage::MAP_16;
				return { .element = item,
				         .map_decode = decode_map_entry<S>,
				         .element_size = item_size,
				         .capacity = capacity,
				         .count_offset = static_cast<uint16_t>( sequence_access::count_offset<S> ),
				         .storage = storage };
			}
			else
			{
				constexpr auto storage =
				  sequence_access::count_size<S> == 1 ? sequence_storage::REPEATED_8 : sequence_storage::REPEATED_16;
				return { .element = item,
				         .span = nullptr,
				         .element_size = item_size,
				         .capacity = capacity,
				         .count_offset = static_cast<uint16_t>( sequence_access::count_offset<S> ),
				         .storage = storage };
			}
		}
		else if constexpr ( is_std_array<S> )
		{
			return { .element = item,
			         .span = nullptr,
			         .element_size = item_size,
			         .capacity = capacity,
			         .count_offset = 0,
			         .storage = sequence_storage::ARRAY };
		}
		else
		{
			return { .element = item,
			         .span = &span_descriptor<S>,
			         .element_size = item_size,
			         .capacity = 0,
			         .count_offset = 0,
			         .storage = sequence_storage::ACCESSOR };
		}
	}
}

template <typename S, int_encoding Encoding = int_encoding::VARINT>
inline constexpr sequence_desc sequence_descriptor = describe_sequence<S, Encoding>();

template <typename T>
inline constexpr pointer_desc pointer_descriptor{ &value_descriptor<T>::value, allocate_pointer<T> };

template <typename V, int_encoding... AltEncodings>
struct oneof_alternatives;

template <typename... A, int_encoding... AltEncodings>
struct oneof_alternatives<oneof<A...>, AltEncodings...>
{
	static constexpr const value_desc* value[sizeof...( A )] = {
		&value_descriptor<std::remove_const_t<A>, AltEncodings>::value...
	};
};

template <typename V, int_encoding... AltEncodings>
[[nodiscard]] consteval value_desc describe_oneof()
{
	static_assert( oneof_access::storage_offset<V> == 0 );
	static_assert( oneof_access::index_offset<V> == oneof_access::storage_size<V> );
	static_assert( oneof_access::index_size<V> == 1 );
	static_assert( oneof_access::index_offset<V> <= max_offset,
	               "pb: member_offset_too_large: a member must be at an offset of 65535 bytes or less" );
	return {
		.kind = field_kind::ONEOF,
		.scalar = 1,
		.words = static_cast<uint16_t>( oneof_access::index_offset<V> ),
		.oneof = oneof_alternatives<V, AltEncodings...>::value,
	};
}

template <typename V, int_encoding... AltEncodings>
inline constexpr value_desc oneof_value_desc = describe_oneof<V, AltEncodings...>();

template <typename V>
struct default_oneof_value_desc;

template <typename... A>
struct default_oneof_value_desc<oneof<A...>>
{
	static constexpr value_desc value =
	  describe_oneof<oneof<A...>, ( static_cast<void>( sizeof( A ) ), int_encoding::VARINT )...>();
};

/// Compound descriptor of the member type `M`, or null when `M` encodes inline
/// in a field word (`SCALAR`, `std::string_view`, and `std::span<const uint8_t>`).
template <typename M, int_encoding Encoding = int_encoding::VARINT>
[[nodiscard]] consteval const value_desc* sub_desc_of()
{
	using U = std::remove_const_t<M>;
	constexpr field_kind kind = kind_of<U>();
	if constexpr ( kind == field_kind::SCALAR || std::is_same_v<U, std::string_view> ||
	               std::is_same_v<U, std::span<const uint8_t>> )
		return nullptr;
	else
		return &value_descriptor<U, Encoding>::value;
}

template <typename M, int_encoding Encoding = int_encoding::VARINT>
[[nodiscard]] consteval uint8_t base_op_of()
{
	using U = std::remove_const_t<M>;
	constexpr field_kind kind = kind_of<U>();
	if constexpr ( kind == field_kind::SCALAR )
	{
		constexpr uint8_t code = scalar_code_of<U, Encoding>();
		static_assert( code < op_string );
		return code;
	}
	else if constexpr ( std::is_same_v<U, std::string_view> )
		return op_string;
	else if constexpr ( std::is_same_v<U, std::span<const uint8_t>> )
		return op_bytes_view;
	else
		return op_sub_base;
}

[[nodiscard]] consteval bool fits_one_halfword( const field_entry& entry, uint32_t prev_number )
{
	if ( entry.alternative != 0 || entry.offset > 0x7Fu )
		return false;
	const uint32_t delta = entry.number - prev_number;
	if ( delta < 1u || delta > 8u )
		return false;
	if ( entry.base_op == op_sub_base )
		return entry.sub_idx < op_short_sub_limit;
	return true;
}

[[nodiscard]] consteval bool fits_two_halfwords( const field_entry& entry )
{
	if ( entry.number > 0xFFFu || entry.offset > 0xFFFu )
		return false;
	if ( entry.alternative != 0 )
		return entry.sub_idx == 0 && entry.alternative <= op_oneof_max_alt;
	if ( entry.base_op == op_sub_base )
		return entry.sub_idx < op_sub_limit;
	return true;
}

template <size_t SubCount, size_t WordCount>
struct message_table_data
{
	std::array<const value_desc*, SubCount> subs;
	std::array<uint16_t, WordCount> words;
};

template <size_t WordCount>
struct message_table_data<0, WordCount>
{
	std::array<uint16_t, WordCount> words;
};

template <>
struct message_table_data<0, 0>
{};

/// The field table of a message type: distinct compound descriptors followed by
/// 1-, 2-, or 5-halfword field entries in ascending field number.
template <typename L>
struct field_table;

template <typename T,
          typename... M,
          uint32_t... Number,
          size_t... Offset,
          size_t... Alternative,
          int_encoding... Encoding>
struct field_table<field_list<T, field_at<M, Number, Offset, Alternative, Encoding>...>>
{
	static constexpr size_t entry_count = sizeof...( M );

	template <typename Target, int_encoding TargetEncoding>
	[[nodiscard]] static consteval size_t type_id_of()
	{
		if constexpr ( entry_count > 0 )
		{
			const bool same[]{ ( std::is_same_v<Target, std::remove_const_t<M>> && TargetEncoding == Encoding )... };
			for ( size_t i = 0; i < entry_count; ++i )
				if ( same[i] )
					return i;
		}
		return 0;
	}

	template <size_t VarOffset, size_t AltIdx>
	[[nodiscard]] static consteval int_encoding alt_encoding_at()
	{
		int_encoding result = int_encoding::VARINT;
		if constexpr ( entry_count > 0 )
		{
			const size_t offsets[]{ Offset... };
			const size_t alts[]{ Alternative... };
			const int_encoding encs[]{ Encoding... };
			for ( size_t i = 0; i < entry_count; ++i )
				if ( offsets[i] == VarOffset && alts[i] == AltIdx + 1 )
					result = encs[i];
		}
		return result;
	}

	template <typename V, size_t VarOffset, size_t... Is>
	[[nodiscard]] static consteval const value_desc* oneof_sub_of( std::index_sequence<Is...> )
	{
		constexpr bool all_varint = ( ( alt_encoding_at<VarOffset, Is>() == int_encoding::VARINT ) && ... );
		if constexpr ( all_varint )
			return &value_descriptor<V>::value;
		else
			return &oneof_value_desc<V, alt_encoding_at<VarOffset, Is>()...>;
	}

	template <typename V, size_t VarOffset, size_t... Is>
	[[nodiscard]] static consteval size_t oneof_key_of( std::index_sequence<Is...> )
	{
		constexpr bool all_varint = ( ( alt_encoding_at<VarOffset, Is>() == int_encoding::VARINT ) && ... );
		if constexpr ( all_varint )
			return type_id_of<V, int_encoding::VARINT>();
		else
			return entry_count + VarOffset;
	}

	template <typename FieldM, size_t FieldOffset, size_t FieldAlt, int_encoding FieldEnc>
	[[nodiscard]] static consteval const value_desc* row_sub_of()
	{
		using U = std::remove_const_t<FieldM>;
		if constexpr ( FieldAlt != 0 && is_oneof<U> )
			return oneof_sub_of<U, FieldOffset>( std::make_index_sequence<U::alternative_count>{} );
		else
			return sub_desc_of<FieldM, FieldEnc>();
	}

	template <typename FieldM, size_t FieldOffset, size_t FieldAlt, int_encoding FieldEnc>
	[[nodiscard]] static consteval size_t row_key_of()
	{
		using U = std::remove_const_t<FieldM>;
		if constexpr ( FieldAlt != 0 && is_oneof<U> )
			return oneof_key_of<U, FieldOffset>( std::make_index_sequence<U::alternative_count>{} );
		else
			return type_id_of<U, FieldEnc>();
	}

	struct plan
	{
		size_t subs_n;
		size_t words_n;
		bool has_two_word;
		bool has_wide;
		uint32_t max_number;
		std::array<size_t, entry_count> sub_row_idx;
		std::array<field_entry, entry_count> entries;
	};

	[[nodiscard]] static consteval plan build_plan()
	{
		list_traits<field_list<T, field_at<M, Number, Offset, Alternative, Encoding>...>>::check();
		struct raw_row
		{
			size_t orig_idx;
			uint32_t number;
			size_t offset;
			size_t alternative;
			size_t type_id;
			uint8_t base_op;
		};
		std::array<raw_row, entry_count> rows{ raw_row{ 0,
		                                                Number,
		                                                Offset,
		                                                Alternative,
		                                                row_key_of<M, Offset, Alternative, Encoding>(),
		                                                base_op_of<M, Encoding>() }... };
		for ( size_t i = 0; i < entry_count; ++i )
			rows[i].orig_idx = i;
		std::sort( rows.begin(), rows.end(), []( const raw_row& a, const raw_row& b ) { return a.number < b.number; } );

		plan p{};
		std::array<size_t, entry_count> sub_ids{};
		// Put a `pb::oneof` descriptor first (`subs[0]`) so its alternatives fit in 2 halfwords.
		for ( unsigned pass = 0; pass < 2; ++pass )
		{
			for ( size_t i = 0; i < entry_count; ++i )
			{
				if ( rows[i].base_op != op_sub_base || ( ( rows[i].alternative != 0 ) != ( pass == 0 ) ) )
					continue;
				bool found = false;
				for ( size_t j = 0; j < p.subs_n; ++j )
					if ( sub_ids[j] == rows[i].type_id )
						found = true;
				if ( !found )
				{
					sub_ids[p.subs_n] = rows[i].type_id;
					p.sub_row_idx[p.subs_n++] = rows[i].orig_idx;
				}
			}
		}

		uint32_t prev_number = 0;
		for ( size_t i = 0; i < entry_count; ++i )
		{
			uint16_t sub_idx = 0;
			if ( rows[i].base_op == op_sub_base )
			{
				for ( size_t j = 0; j < p.subs_n; ++j )
					if ( sub_ids[j] == rows[i].type_id )
						sub_idx = static_cast<uint16_t>( j );
			}
			p.entries[i] = field_entry{
				rows[i].number,
				static_cast<uint16_t>( rows[i].offset ),
				static_cast<uint16_t>( rows[i].alternative ),
				sub_idx,
				rows[i].base_op,
			};
			if ( rows[i].number > p.max_number )
				p.max_number = rows[i].number;
			if ( fits_one_halfword( p.entries[i], prev_number ) )
				p.words_n += 1u;
			else if ( fits_two_halfwords( p.entries[i] ) )
			{
				p.has_two_word = true;
				p.words_n += 2u;
			}
			else
			{
				p.has_wide = true;
				p.words_n += 5u;
			}
			prev_number = rows[i].number;
		}
		return p;
	}

	static constexpr plan layout = build_plan();
	static_assert( layout.subs_n <= 255 && layout.words_n <= ( message_always_emit - 1u ) );

	using table_type = message_table_data<layout.subs_n, layout.words_n>;

	[[nodiscard]] static consteval table_type make()
	{
		if constexpr ( layout.subs_n > 0 && layout.words_n > 0 )
			static_assert( offsetof( table_type, words ) == layout.subs_n * sizeof( const value_desc* ) );

		table_type out{};
		if constexpr ( layout.subs_n > 0 )
		{
			const std::array<const value_desc*, entry_count> row_subs{
				row_sub_of<M, Offset, Alternative, Encoding>()...
			};
			for ( size_t j = 0; j < layout.subs_n; ++j )
				out.subs[j] = row_subs[layout.sub_row_idx[j]];
		}
		if constexpr ( layout.words_n > 0 )
		{
			size_t w = 0;
			uint32_t prev_number = 0;
			for ( size_t i = 0; i < entry_count; ++i )
			{
				const field_entry& e = layout.entries[i];
				if ( fits_one_halfword( e, prev_number ) )
				{
					const uint32_t op =
					  e.base_op == op_sub_base ? ( uint32_t{ op_sub_base } + e.sub_idx ) : uint32_t{ e.base_op };
					const uint32_t delta = e.number - prev_number - 1u;
					out.words[w++] =
					  static_cast<uint16_t>( ( delta << 12 ) | ( static_cast<uint32_t>( e.offset ) << 5 ) | op );
				}
				else if ( fits_two_halfwords( e ) )
				{
					const uint32_t op = e.alternative != 0 ? ( uint32_t{ op_oneof_base } + e.alternative - 1u )
					                         : e.base_op == op_sub_base ? ( uint32_t{ op_sub_base } + e.sub_idx )
					                                                    : uint32_t{ e.base_op };
					const uint32_t packed =
					  0x80000000u | ( op << 24 ) | ( static_cast<uint32_t>( e.offset ) << 12 ) | e.number;
					out.words[w++] = static_cast<uint16_t>( packed >> 16 );
					out.words[w++] = static_cast<uint16_t>( packed & 0xFFFFu );
				}
				else
				{
					out.words[w++] = static_cast<uint16_t>( 0xFF00u | e.base_op );
					out.words[w++] = static_cast<uint16_t>( e.number & 0xFFFFu );
					out.words[w++] = static_cast<uint16_t>( e.number >> 16 );
					out.words[w++] = e.offset;
					out.words[w++] = static_cast<uint16_t>( ( static_cast<uint32_t>( e.sub_idx ) << 8 ) | e.alternative );
				}
				prev_number = e.number;
			}
		}
		return out;
	}

	static constexpr table_type value = make();
};

template <typename T, int_encoding Encoding>
[[nodiscard]] consteval value_desc describe_value()
{
	constexpr field_kind kind = kind_of<T>();

	if constexpr ( kind == field_kind::SCALAR )
		return { .kind = kind, .scalar = scalar_code_of<T, Encoding>(), .words = 0, .size = 0 };
	else if constexpr ( std::is_same_v<T, std::string_view> )
		return { .kind = kind, .scalar = 0, .words = 0, .sequence = nullptr };
	else if constexpr ( kind == field_kind::FIXED_BYTES )
		return { .kind = kind, .scalar = 0, .words = 0, .size = static_cast<uint32_t>( sequence_traits<T>::capacity ) };
	else if constexpr ( std::is_same_v<T, std::span<const uint8_t>> )
		// Only this exact type is the bytes view that the interpreter copies as
		// one object. A span with a static extent has a different layout: it
		// goes through its accessor, as each other sequence.
		return { .kind = kind, .scalar = 0, .words = 0, .sequence = nullptr };
	else if constexpr ( kind == field_kind::STRING || kind == field_kind::BYTES || kind == field_kind::REPEATED )
		return { .kind = kind, .scalar = 0, .words = 0, .sequence = &sequence_descriptor<T, Encoding> };
	else if constexpr ( kind == field_kind::MESSAGE )
	{
		using list = field_list_of<T>;
		const void* table = nullptr;
		if constexpr ( field_table<list>::layout.words_n > 0 )
			table = &field_table<list>::value;
		constexpr uint16_t words =
		  static_cast<uint16_t>( field_table<list>::layout.words_n ) | ( is_kv_pair<T> ? message_always_emit : uint16_t{ 0 } );
		return {
			.kind = kind,
			.scalar = static_cast<uint8_t>( field_table<list>::layout.subs_n ),
			.words = words,
			.table = table,
		};
	}
	else if constexpr ( kind == field_kind::POINTER )
		return { .kind = field_kind::POINTER,
		         .scalar = 0,
		         .words = 0,
		         .pointer = &pointer_descriptor<std::remove_const_t<std::remove_pointer_t<T>>> };
	else if constexpr ( kind == field_kind::OPTIONAL )
	{
		static_assert( optional_access::storage_offset<T> == 0 );
		static_assert( optional_access::flag_offset<T> == sizeof( typename T::value_type ) );
		static_assert( optional_access::flag_offset<T> <= max_offset,
		               "pb: member_offset_too_large: a member must be at an offset of 65535 bytes or less" );
		return { .kind = kind,
		         .scalar = 0,
		         .words = static_cast<uint16_t>( optional_access::flag_offset<T> ),
		         .inner = &value_descriptor<std::remove_const_t<typename T::value_type>, Encoding>::value };
	}
	else
		return default_oneof_value_desc<T>::value;
}

template <typename T, int_encoding Encoding>
constexpr value_desc value_descriptor<T, Encoding>::value = describe_value<T, Encoding>();

////////////////////////////////////////////////////////////////////////////////
// Schema feature derivation from `pb::fields_of`

template <typename T>
inline constexpr bool is_type_list = false;
template <typename... Ts>
inline constexpr bool is_type_list<type_list<Ts...>> = true;

template <typename T, int_encoding Encoding = int_encoding::VARINT, bool IsRoot = false, typename... Visited>
[[nodiscard]] consteval feature_set scan_type();

template <typename L, typename... Visited>
struct scan_list;

template <typename T,
          typename... M,
          uint32_t... Number,
          size_t... Offset,
          size_t... Alternative,
          int_encoding... Encoding,
          typename... Visited>
struct scan_list<field_list<T, field_at<M, Number, Offset, Alternative, Encoding>...>, Visited...>
{
	[[nodiscard]] static consteval feature_set run()
	{
		feature_set f{};
		using tbl = field_table<field_list<T, field_at<M, Number, Offset, Alternative, Encoding>...>>;
		if constexpr ( tbl::layout.has_wide )
			f.table = table_format::WIDE;
		else if constexpr ( tbl::layout.has_two_word )
			f.table = table_format::COMPACT;
		f.multi_byte_tags = tbl::layout.max_number > 15u;

		if constexpr ( sizeof...( M ) > 0 )
		{
			auto scan_field = []<typename FM, size_t Alt, int_encoding Enc>() consteval {
				using U = std::remove_const_t<FM>;
				if constexpr ( Alt != 0 && is_oneof<U> )
				{
					feature_set of{};
					of.oneof = true;
					return of | scan_type<std::remove_const_t<typename U::template alternative_t<Alt>>, Enc, false, Visited...>();
				}
				else
				{
					return scan_type<U, Enc, false, Visited...>();
				}
			};
			f = ( f | ... | scan_field.template operator()<M, Alternative, Encoding>() );
		}
		return f;
	}
};

template <typename T, int_encoding Encoding, bool IsRoot, typename... Visited>
[[nodiscard]] consteval feature_set scan_type()
{
	using U = std::remove_const_t<T>;
	constexpr field_kind kind = kind_of<U>();
	feature_set f{};

	if constexpr ( kind == field_kind::SCALAR )
	{
		constexpr uint8_t code = scalar_code_of<U, Encoding>();
		if constexpr ( code == scalar_bool )
			f.bool_scalar = true;
		else if constexpr ( is_scalar_zigzag( code ) )
			f.zigzag = true;
		else if constexpr ( ( code & scalar_fixed ) != 0 )
		{
			if constexpr ( ( code & scalar_size_mask ) == 2 )
				f.fixed32 = true;
			else
			{
				f.fixed64 = true;
				f.int64 = true;
			}
		}
		else if constexpr ( code == scalar_enum )
		{
			f.unsigned_enum32 = true;
			f.signed_varint = true;
		}
		else if constexpr ( ( code & scalar_signed ) != 0 )
			f.signed_varint = true;

		if constexpr ( ( sizeof( U ) == 1 || sizeof( U ) == 2 ) && !std::is_same_v<U, bool> )
			f.narrow_int = true;
		if constexpr ( sizeof( U ) == 8 )
			f.int64 = true;
		return f;
	}
	else if constexpr ( std::is_same_v<U, std::string_view> )
	{
		f.view_string = true;
		return f;
	}
	else if constexpr ( std::is_same_v<U, std::span<const uint8_t>> )
	{
		f.view_bytes = true;
		return f;
	}
	else if constexpr ( kind == field_kind::FIXED_BYTES )
	{
		f.fixed_bytes = true;
		return f;
	}
	else if constexpr ( kind == field_kind::STRING )
	{
		f.owned_string = true;
		if constexpr ( sequence_access::count_size<U> > 1 )
			f.count_16 = true;
		return f;
	}
	else if constexpr ( kind == field_kind::BYTES )
	{
		f.owned_bytes = true;
		if constexpr ( is_std_span<U> )
			f.span_sequence = true;
		else if constexpr ( sequence_access::count_size<U> > 1 )
			f.count_16 = true;
		return f;
	}
	else if constexpr ( kind == field_kind::OPTIONAL )
	{
		f.optional = true;
		return f | scan_type<std::remove_const_t<typename U::value_type>, Encoding, false, Visited...>();
	}
	else if constexpr ( kind == field_kind::POINTER )
	{
		f.pointer = true;
		f.submessage = true;
		using P = std::remove_const_t<std::remove_pointer_t<U>>;
		if constexpr ( is_one_of<P, Visited...> )
		{
			f.max_depth = 32;
			return f;
		}
		else
			return f | scan_type<P, int_encoding::VARINT, false, Visited...>();
	}
	else if constexpr ( kind == field_kind::REPEATED )
	{
		using E = element_t<U>;
		if constexpr ( kind_of<E>() == field_kind::SCALAR )
			f.repeated_scalar = true;
		else
			f.repeated_compound = true;

		if constexpr ( is_map<U> )
		{
			f.map = true;
			f.submessage = true;
			if constexpr ( sequence_access::count_size<U> > 1 )
				f.count_16 = true;
		}
		else if constexpr ( is_repeated<U> )
		{
			if constexpr ( sequence_access::count_size<U> > 1 )
				f.count_16 = true;
		}
		else if constexpr ( is_std_array<U> )
			f.array_repeated = true;
		else
			f.span_sequence = true;

		return f | scan_type<E, Encoding, false, Visited...>();
	}
	else if constexpr ( kind == field_kind::MESSAGE )
	{
		if constexpr ( !IsRoot )
			f.submessage = true;
		if constexpr ( is_kv_pair<U> )
			f.map = true;
		if constexpr ( is_one_of<U, Visited...> )
		{
			f.max_depth = 32;
			return f;
		}
		else
			return f | scan_list<field_list_of<U>, U, Visited...>::run();
	}
	else
	{
		return f;
	}
}

template <typename T>
struct scan_item
{
	[[nodiscard]] static consteval feature_set run()
	{
		return scan_type<T, int_encoding::VARINT, true>();
	}
};

template <typename... Ts>
struct scan_item<type_list<Ts...>>
{
	[[nodiscard]] static consteval feature_set run()
	{
		return ( feature_set{} | ... | scan_item<Ts>::run() );
	}
};

/// `true` when `T` reaches a dynamic `std::span<const E>` repeated field that needs `reserve`.
template <typename T, typename... Visited>
[[nodiscard]] consteval bool has_dynamic_span();

template <typename V>
struct oneof_has_dynamic_span;

template <typename... A>
struct oneof_has_dynamic_span<oneof<A...>>
{
	template <typename... Visited>
	[[nodiscard]] static consteval bool run()
	{
		return ( has_dynamic_span<std::remove_const_t<A>, Visited...>() || ... );
	}
};

template <typename L>
struct list_has_dynamic_span;

template <typename T,
          typename... M,
          uint32_t... Number,
          size_t... Offset,
          size_t... Alternative,
          int_encoding... Encoding>
struct list_has_dynamic_span<field_list<T, field_at<M, Number, Offset, Alternative, Encoding>...>>
{
	template <typename... Visited>
	[[nodiscard]] static consteval bool run()
	{
		return ( has_dynamic_span<std::remove_const_t<M>, Visited...>() || ... );
	}
};

template <typename T, typename... Visited>
[[nodiscard]] consteval bool has_dynamic_span()
{
	constexpr field_kind kind = kind_of<T>();
	if constexpr ( kind == field_kind::REPEATED )
		return ( is_std_span<T> && !is_fixed_span<T> ) || has_dynamic_span<element_t<T>, Visited...>();
	else if constexpr ( kind == field_kind::POINTER )
		return has_dynamic_span<std::remove_const_t<std::remove_pointer_t<T>>, Visited...>();
	else if constexpr ( kind == field_kind::OPTIONAL )
		return has_dynamic_span<std::remove_const_t<typename T::value_type>, Visited...>();
	else if constexpr ( kind == field_kind::ONEOF )
		return oneof_has_dynamic_span<T>::template run<Visited...>();
	else if constexpr ( kind == field_kind::MESSAGE && !is_one_of<T, Visited...> )
		return list_has_dynamic_span<field_list_of<T>>::template run<T, Visited...>();
	else
		return false;
}

////////////////////////////////////////////////////////////////////////////////
// Part 2: interpreter (`engine<Key>`).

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
			if ( entry.base_op < op_string )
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
						bits = sign ? static_cast<emit_scalar_t>( static_cast<int8_t>( narrow ) ) : narrow;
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

	MICROPB_ENTRY static inline std::expected<size_t, error> decode_span(
	  const value_desc& message, std::span<const uint8_t> in, void* object, size_t object_size, arena& memory )
	{
		return decode_root( message, in, object, object_size, &memory, reserve );
	}
};

#undef MICROPB_ENTRY

} // namespace detail

////////////////////////////////////////////////////////////////////////////////

/// Minimum `pb::feature_set` required to encode and decode all listed message types
/// and `pb::type_list<...>` bundles.
template <typename... Ts>
[[nodiscard]] consteval feature_set features_of()
{
	return ( feature_set{} | ... | detail::scan_item<Ts>::run() );
}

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
