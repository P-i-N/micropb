#pragma once

#include <stddef.h>
#include <stdint.h>
#include <type_traits>

namespace pb {

////////////////////////////////////////////////////////////////////////////////

/// Error codes of the codec. Functions return them as `std::expected` values.
enum class error : uint8_t
{
	/// encode: the output span is too short.
	BUFFER_TOO_SMALL,
	/// decode: the input ends in a field, or a length prefix is larger than the remaining input.
	TRUNCATED,
	/// decode: a varint is longer than 10 bytes or has more than 64 bits.
	INVALID_VARINT,
	/// decode: a key has wire type 3, 4, 6 or 7.
	INVALID_WIRE_TYPE,
	/// decode: a known field has a wire type that does not match its declared type.
	WIRE_TYPE_MISMATCH,
	/// decode: a key has field number 0 or a field number above 2^29 - 1.
	INVALID_TAG,
	/// decode: a field has more elements or bytes than its `pb::repeated`, `pb::bytes`, `pb::string` or `std::array` holds.
	CAPACITY_EXCEEDED,
	/// decode: the arena has no space for a repeated span or message pointer.
	ARENA_FULL,
	/// decode/reader: a varint or zigzag value is outside the range of the target type.
	OUT_OF_RANGE,
	/// encode/decode: nested submessage depth exceeds `feature_set::max_depth`.
	MAX_DEPTH_EXCEEDED,
	/// decode: an unknown field number arrived when `feature_set::reject_unknown` is true.
	UNKNOWN_FIELD,
};

/// Wire types of proto3 that this library supports. It does not support the group types (3, 4).
enum class wire_type : uint8_t
{
	VARINT = 0,
	FIXED64 = 1,
	LENGTH_DELIMITED = 2,
	FIXED32 = 5,
};

////////////////////////////////////////////////////////////////////////////////

/// Wire encoding of an integer field, element, optional value or oneof alternative.
enum class int_encoding : uint8_t
{
	VARINT,
	ZIGZAG,
	FIXED,
};

////////////////////////////////////////////////////////////////////////////////

/// One field of a message: the type `M` of the member, the field number, the
/// offset of the member in bytes, the 1-based `pb::oneof` alternative index
/// (0 for plain members), and the wire encoding for integer scalars.
template <typename M,
          uint32_t Number,
          size_t Offset,
          size_t Alternative = 0,
          int_encoding Encoding = int_encoding::VARINT>
struct field_at
{};

/// The fields of the message type `T`, in any order.
template <typename T, typename... Fields>
struct field_list
{};

/// The field list of the message type `T`: a struct that derives from
/// `pb::field_list<T, ...>`. `protoc-gen-micropb` or a person writes a
/// specialization:
///
///     template <>
///     struct pb::fields_of<ping> : pb::field_list<ping,
///         pb::field_at<decltype(ping::seq), 1, offsetof(ping, seq)>> {};
template <typename T>
struct fields_of;

/// List of message types, emitted per `.proto` file by `protoc-gen-micropb`
/// so callers can join module schemas into one `pb::feature_set`.
template <typename... Ts>
struct type_list
{};

////////////////////////////////////////////////////////////////////////////////

namespace detail {

/// Largest field number of proto3.
inline constexpr uint32_t max_field_number = ( 1u << 29 ) - 1;

template <typename T, typename... U>
inline constexpr bool is_one_of = ( std::is_same_v<T, U> || ... );

/// A standard integer type: any integer type by size and sign, but not `bool` and not the character types.
/// `int32_t` is `int` on a PC and `long` on `arm-none-eabi`. The rule accepts both.
template <typename T>
[[nodiscard]] consteval bool is_standard_integer()
{
	return std::is_integral_v<T> && !std::is_volatile_v<T> &&
	       ( sizeof( T ) == 1 || sizeof( T ) == 2 || sizeof( T ) == 4 || sizeof( T ) == 8 ) &&
	       !is_one_of<std::remove_cv_t<T>, bool, char, wchar_t, char8_t, char16_t, char32_t>;
}

/// Number of bytes that `value` uses as a varint (1 to 10).
template <typename T>
[[nodiscard]] constexpr size_t varint_size( T value )
{
	size_t size = 1;
	while ( value >= 0x80 )
	{
		value >>= 7;
		++size;
	}
	return size;
}

[[nodiscard]] constexpr uint32_t zigzag_encode( int32_t value )
{
	return ( static_cast<uint32_t>( value ) << 1 ) ^ static_cast<uint32_t>( value >> 31 );
}

[[nodiscard]] constexpr uint64_t zigzag_encode( int64_t value )
{
	return ( static_cast<uint64_t>( value ) << 1 ) ^ static_cast<uint64_t>( value >> 63 );
}

[[nodiscard]] constexpr int32_t zigzag_decode( uint32_t value )
{
	return static_cast<int32_t>( ( value >> 1 ) ^ ( ~( value & 1 ) + 1 ) );
}

[[nodiscard]] constexpr int64_t zigzag_decode( uint64_t value )
{
	return static_cast<int64_t>( ( value >> 1 ) ^ ( ~( value & 1 ) + 1 ) );
}

/// Smallest unsigned integer type that holds counts `0..N`.
template <size_t N>
using count_type_t = std::conditional_t<N <= 255, uint8_t, std::conditional_t<N <= 65535, uint16_t, size_t>>;

/// Gives the codec the `_items` and `_count` members of `repeated`, `map`, `bytes` and `string`.
struct sequence_access;

/// Gives the codec the `_storage` and `_index` members of `oneof`.
struct oneof_access;

/// Gives `pb::match` the `_storage` member of `oneof`.
struct match_access;

/// Gives the codec the `_storage` and `_has_value` members of `optional`.
struct optional_access;

} // namespace detail

} // namespace pb
