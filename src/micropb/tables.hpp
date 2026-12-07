#pragma once

#include <algorithm>
#include <array>
#include <cstring>
#include <new>
#include <span>
#include <stddef.h>
#include <stdint.h>
#include <string_view>
#include <type_traits>
#include <utility>

#include "./arena.hpp"
#include "./base.hpp"
#include "./features.hpp"
#include "./schema.hpp"

// Compile-time message descriptors, constant ROM field tables, and schema
// feature derivation from `pb::fields_of`, independent of `pb::feature_set`.

namespace pb {

namespace detail {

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
	if constexpr ( is_string<S> || is_bytes<S> )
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

		if constexpr ( is_repeated<S> || is_map<S> )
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
		else
			f.count_8 = true;
		return f;
	}
	else if constexpr ( kind == field_kind::BYTES )
	{
		f.owned_bytes = true;
		if constexpr ( is_std_span<U> )
			f.span_sequence = true;
		else if constexpr ( sequence_access::count_size<U> > 1 )
			f.count_16 = true;
		else
			f.count_8 = true;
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
			else
				f.count_8 = true;
		}
		else if constexpr ( is_repeated<U> )
		{
			if constexpr ( sequence_access::count_size<U> > 1 )
				f.count_16 = true;
			else
				f.count_8 = true;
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

} // namespace detail

////////////////////////////////////////////////////////////////////////////////

/// Minimum `pb::feature_set` required to encode and decode all listed message types
/// and `pb::type_list<...>` bundles.
template <typename... Ts>
[[nodiscard]] consteval feature_set features_of()
{
	return ( feature_set{} | ... | detail::scan_item<Ts>::run() );
}

} // namespace pb
