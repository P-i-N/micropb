#pragma once

#include <algorithm>
#include <bit>
#include <cstring>
#include <expected>
#include <limits>
#include <span>
#include <stddef.h>
#include <stdint.h>
#include <string_view>
#include <type_traits>
#include <variant>

#include "./base.hpp"
#include "./features.hpp"

namespace pb {

////////////////////////////////////////////////////////////////////////////////

namespace detail {

/// Compact depth counter type: 1 byte for depths under 255, else 2 bytes.
template <uint16_t MaxDepth>
using depth_t_for = std::conditional_t<( MaxDepth < 255 ), uint8_t, uint16_t>;

/// Gives the codec access to the submessage nesting depth of `basic_writer` and `basic_reader`.
struct depth_access;

} // namespace detail

////////////////////////////////////////////////////////////////////////////////

/// Field number and wire type of one field in the encoded stream.
struct field_key
{
	uint32_t number;
	wire_type type;
};

////////////////////////////////////////////////////////////////////////////////

/// Writes wire primitives into a fixed buffer. The writer does not write a byte
/// that does not fit, but it counts the byte: `size()` is the size that the
/// output needs, and `fits()` tells if the span holds all of it. A writer
/// without a span only counts. The writer never writes past the span.
template <uint64_t Key = detail::default_writer_key>
struct basic_writer
{
	static constexpr feature_set features = detail::unpack_features( Key );
	static_assert( features.max_depth <= detail::max_allowed_depth );

	/// 32-bit varint accumulator when only unsigned/ZigZag 32-bit varints are encoded;
	/// 64-bit otherwise (needed for 64-bit fields and 10-byte negative `int32` varints).
	using varint_t = std::conditional_t<features.int64 || features.signed_varint, uint64_t, uint32_t>;

	constexpr basic_writer() = default;
	constexpr explicit basic_writer( std::span<uint8_t> out ) : _out( out ) {}

	constexpr void write_varint( varint_t value )
	{
		while ( value >= 0x80 )
		{
			put( static_cast<uint8_t>( value | 0x80 ) );
			value >>= 7;
		}
		put( static_cast<uint8_t>( value ) );
	}

	constexpr void write_fixed32( uint32_t value )
	{
		if ( !std::is_constant_evaluated() )
		{
			if constexpr ( std::endian::native == std::endian::little )
			{
				write_raw( &value, 4 );
				return;
			}
		}
		write_le( value, 4 );
	}

	constexpr void write_fixed64( uint64_t value )
	{
		if ( !std::is_constant_evaluated() )
		{
			if constexpr ( std::endian::native == std::endian::little )
			{
				write_raw( &value, 8 );
				return;
			}
		}
		write_le( value, 8 );
	}

	/// Writes all items of `bytes`, or none of them when they do not all fit.
	/// `bytes` is a contiguous range of `uint8_t` or `char`.
	template <typename B>
	constexpr void write_bytes( const B& bytes )
	{
		if ( !std::is_constant_evaluated() )
		{
			write_raw( bytes.data(), bytes.size() );
			return;
		}
		if ( _pos <= _out.size() && bytes.size() <= _out.size() - _pos )
			std::copy( bytes.begin(), bytes.end(), _out.data() + _pos );
		advance( bytes.size() );
	}

	constexpr void write_key( uint32_t number, wire_type type )
	{
		const uint32_t key = ( number << 3 ) | static_cast<uint32_t>( type );
		if constexpr ( !features.multi_byte_tags )
			put( static_cast<uint8_t>( key ) );
		else
			write_varint( key );
	}

	/// Counts `count` bytes and writes nothing. The count stops at the largest
	/// `size_t`: a size that is too large for the type never fits.
	constexpr void advance( size_t count )
	{
		constexpr size_t limit = size_t( -1 );
		_pos = count > limit - _pos ? limit : _pos + count;
	}

	/// `true` when the span has no space: from here, the writer only counts the bytes.
	[[nodiscard]] constexpr bool counts_only() const { return _pos >= _out.size(); }

	/// Number of bytes that the output needs. It is the number of bytes that
	/// the writer wrote only when `fits()` is `true`.
	[[nodiscard]] constexpr size_t size() const { return _pos; }

	[[nodiscard]] constexpr bool fits() const { return _pos <= _out.size(); }

	/// Prefix of the buffer that the writer has used, clamped to the buffer size.
	[[nodiscard]] constexpr std::span<uint8_t> used_span() const
	{
		return _out.first( _pos < _out.size() ? _pos : _out.size() );
	}

	/// Unused suffix of the buffer. Empty when full or when `fits()` is `false`.
	[[nodiscard]] constexpr std::span<uint8_t> remaining_span() const
	{
		return _pos < _out.size() ? _out.subspan( _pos ) : std::span<uint8_t>{};
	}

private:
	friend struct detail::depth_access;

	constexpr void put( uint8_t byte )
	{
		if ( _pos < _out.size() )
		{
			if constexpr ( features.fast )
			{
				_out[_pos++] = byte;
				return;
			}
			else
			{
				_out[_pos] = byte;
			}
		}
		advance( 1 );
	}

	void write_raw( const void* src, size_t count )
	{
		if ( count == 0 )
			return;
		if ( _pos <= _out.size() && count <= _out.size() - _pos )
			std::memcpy( _out.data() + _pos, src, count );
		advance( count );
	}

	constexpr void write_le( uint64_t value, size_t count )
	{
		for ( size_t i = 0; i < count; ++i )
			put( static_cast<uint8_t>( value >> ( 8 * i ) ) );
	}

	std::span<uint8_t> _out;
	size_t _pos = 0;
	[[no_unique_address]] std::conditional_t<features.max_depth != 0,
	                                         detail::depth_t_for<features.max_depth>,
	                                         std::monostate>
	  _depth{};
};

using writer = basic_writer<>;

////////////////////////////////////////////////////////////////////////////////

/// Reads wire primitives from a byte span. Every read checks the remaining
/// bytes first, so the reader never reads past the span.
/// The first read that fails sets the error and moves the reader to the end of
/// the input. Each read after that returns 0 or an empty span, and the error
/// stays. The caller can read many values without a check, and examine
/// `failed()` or `status()` after them.
template <uint64_t Key = detail::default_reader_key>
struct basic_reader
{
	static constexpr feature_set features = detail::unpack_features( Key );
	static_assert( features.max_depth <= detail::max_allowed_depth );

	/// Largest field number of proto3.
	static constexpr uint32_t max_field_number = detail::max_field_number;

	constexpr explicit basic_reader( std::span<const uint8_t> in ) : _in( in ) {}

	[[nodiscard]] constexpr uint64_t read_varint()
	{
		uint64_t value = 0;
		size_t i = 0;
		if constexpr ( features.fast )
		{
			if ( _pos >= _in.size() )
			{
				fail( error::TRUNCATED );
				return 0;
			}
			const uint8_t first = _in[_pos];
			if ( first < 0x80 )
			{
				++_pos;
				return first;
			}
			value = first & 0x7Fu;
			i = 1;
		}
		for ( ; i < 10; ++i )
		{
			if ( _pos + i >= _in.size() )
			{
				fail( error::TRUNCATED );
				return 0;
			}

			const uint8_t byte = _in[_pos + i];
			if ( i == 9 && byte > 1 )
				break;

			value |= static_cast<uint64_t>( byte & 0x7Fu ) << ( 7 * i );
			if ( ( byte & 0x80 ) == 0 )
			{
				_pos += i + 1;
				return value;
			}
		}
		fail( error::INVALID_VARINT );
		return 0;
	}

	[[nodiscard]] constexpr uint32_t read_fixed32()
	{
		const uint8_t* ptr = take( 4 );
		if ( ptr == nullptr )
			return 0;
		if ( !std::is_constant_evaluated() )
		{
			if constexpr ( std::endian::native == std::endian::little )
			{
				uint32_t value;
				std::memcpy( &value, ptr, 4 );
				return value;
			}
		}
		return static_cast<uint32_t>( read_le_bytes( ptr, 4 ) );
	}

	[[nodiscard]] constexpr uint64_t read_fixed64()
	{
		const uint8_t* ptr = take( 8 );
		if ( ptr == nullptr )
			return 0;
		if ( !std::is_constant_evaluated() )
		{
			if constexpr ( std::endian::native == std::endian::little )
			{
				uint64_t value;
				std::memcpy( &value, ptr, 8 );
				return value;
			}
		}
		return read_le_bytes( ptr, 8 );
	}

	/// Returns a view into the input. Does not copy.
	[[nodiscard]] constexpr std::span<const uint8_t> read_length_delimited()
	{
		// The comparison with the remaining bytes comes before an addition, so it
		// cannot overflow. After a failed `read_varint`, the length is 0 and no
		// bytes remain.
		const uint64_t length = read_varint();
		if ( length > remaining() )
		{
			fail( error::TRUNCATED );
			return {};
		}

		const std::span<const uint8_t> bytes{ _in.data() + _pos, static_cast<size_t>( length ) };
		_pos += bytes.size();
		return bytes;
	}

	/// The key is valid only when `failed()` is `false` after the call.
	[[nodiscard]] constexpr field_key read_key()
	{
		const uint64_t key = read_varint();
		if ( _failed )
			return {};

		// Field numbers 1..(2^29 - 1) fit in bits 31..3 of `key`.
		const auto lo = static_cast<uint32_t>( key );
		const uint32_t number = lo >> 3;
		if ( static_cast<uint32_t>( key >> 32 ) != 0 || number == 0 )
		{
			fail( error::INVALID_TAG );
			return {};
		}
		const auto type = static_cast<uint8_t>( lo & 7u );
		// Valid proto3 wire types: 0 (VARINT), 1 (FIXED64), 2 (LENGTH_DELIMITED), 5 (FIXED32).
		if ( ( ( 0x27u >> type ) & 1u ) == 0 )
		{
			fail( error::INVALID_WIRE_TYPE );
			return {};
		}
		return { number, static_cast<wire_type>( type ) };
	}

	/// Reads a varint into `out` and checks that it fits in `T`.
	/// Sets `error::OUT_OF_RANGE` when the value does not fit. Leaves `out` unchanged on failure.
	template <typename T>
		requires( !std::is_const_v<T> &&
		          ( std::is_same_v<T, bool> || detail::is_standard_integer<T>() ||
		            ( std::is_enum_v<T> && detail::is_standard_integer<std::underlying_type_t<T>>() ) ) )
	[[nodiscard]] constexpr bool read_varint( T& out )
	{
		if constexpr ( std::is_enum_v<T> )
		{
			std::underlying_type_t<T> value{};
			if ( !read_varint( value ) )
				return false;
			out = static_cast<T>( value );
			return true;
		}
		else
		{
			const uint64_t raw = read_varint();
			if ( _failed )
				return false;

			if constexpr ( std::is_same_v<T, bool> )
			{
				out = raw != 0;
				return true;
			}
			else if constexpr ( std::is_unsigned_v<T> )
			{
				if constexpr ( sizeof( T ) < sizeof( uint64_t ) )
				{
					if ( raw > std::numeric_limits<T>::max() )
					{
						fail( error::OUT_OF_RANGE );
						return false;
					}
				}
				out = static_cast<T>( raw );
				return true;
			}
			else
			{
				const int64_t value = static_cast<int64_t>( raw );
				if constexpr ( sizeof( T ) < sizeof( int64_t ) )
				{
					if ( value < std::numeric_limits<T>::min() || value > std::numeric_limits<T>::max() )
					{
						fail( error::OUT_OF_RANGE );
						return false;
					}
				}
				out = static_cast<T>( value );
				return true;
			}
		}
	}

	/// Reads a ZigZag-encoded varint into `out` and checks that it fits in `T`.
	/// Sets `error::OUT_OF_RANGE` when the value does not fit. Leaves `out` unchanged on failure.
	template <typename T>
		requires( !std::is_const_v<T> && detail::is_standard_integer<T>() && std::is_signed_v<T> )
	[[nodiscard]] constexpr bool read_zigzag( T& out )
	{
		const uint64_t raw = read_varint();
		if ( _failed )
			return false;

		const int64_t value = detail::zigzag_decode( raw );
		if constexpr ( sizeof( T ) < sizeof( int64_t ) )
		{
			if ( value < std::numeric_limits<T>::min() || value > std::numeric_limits<T>::max() )
			{
				fail( error::OUT_OF_RANGE );
				return false;
			}
		}
		out = static_cast<T>( value );
		return true;
	}

	/// Reads a 4- or 8-byte little-endian fixed value into `out`. Leaves `out` unchanged on failure.
	template <typename T>
		requires( !std::is_const_v<T> &&
		          ( detail::is_one_of<T, float, double> ||
		            ( detail::is_standard_integer<T>() && ( sizeof( T ) == 4 || sizeof( T ) == 8 ) ) ) )
	[[nodiscard]] constexpr bool read_fixed( T& out )
	{
		if constexpr ( sizeof( T ) == 4 )
		{
			const uint32_t raw = read_fixed32();
			if ( _failed )
				return false;
			out = std::bit_cast<T>( raw );
			return true;
		}
		else
		{
			const uint64_t raw = read_fixed64();
			if ( _failed )
				return false;
			out = std::bit_cast<T>( raw );
			return true;
		}
	}

	/// Reads a length-delimited byte view into `out`. Leaves `out` unchanged on failure.
	[[nodiscard]] constexpr bool read_bytes( std::span<const uint8_t>& out )
	{
		const auto bytes = read_length_delimited();
		if ( _failed )
			return false;
		out = bytes;
		return true;
	}

	/// Reads a length-delimited string view into `out`. Leaves `out` unchanged on failure.
	[[nodiscard]] bool read_string( std::string_view& out )
	{
		const auto bytes = read_length_delimited();
		if ( _failed )
			return false;
		out = { reinterpret_cast<const char*>( bytes.data() ), bytes.size() };
		return true;
	}

	constexpr void skip( wire_type type )
	{
		switch ( type )
		{
			case wire_type::VARINT: static_cast<void>( read_varint() ); break;
			case wire_type::FIXED32: static_cast<void>( take( 4 ) ); break;
			case wire_type::FIXED64: static_cast<void>( take( 8 ) ); break;
			case wire_type::LENGTH_DELIMITED: static_cast<void>( read_length_delimited() ); break;
		}
	}

	/// Sets the error, if there is none, and moves the reader to the end.
	constexpr void fail( error code )
	{
		if ( !_failed )
			_error = code;
		_failed = true;
		_pos = _in.size();
	}

	/// Takes the error of `part`, a reader of a section of this input.
	constexpr void absorb( const basic_reader& part )
	{
		if ( part._failed )
			fail( part._error );
	}

	[[nodiscard]] constexpr bool failed() const { return _failed; }

	[[nodiscard]] constexpr std::expected<void, error> status() const
	{
		if ( _failed )
			return std::unexpected( _error );
		return {};
	}

	/// `true` at the end of the input, and after a failure.
	[[nodiscard]] constexpr bool empty() const { return _pos == _in.size(); }

	/// Prefix of the input that the reader has consumed.
	[[nodiscard]] constexpr std::span<const uint8_t> used_span() const { return _in.first( _pos ); }

	/// Unread suffix of the input. Empty at the end of the input and after a failure.
	[[nodiscard]] constexpr std::span<const uint8_t> remaining_span() const { return _in.subspan( _pos ); }

private:
	friend struct detail::depth_access;

	[[nodiscard]] constexpr size_t remaining() const { return _in.size() - _pos; }

	[[nodiscard]] constexpr const uint8_t* take( size_t count )
	{
		if ( remaining() < count )
		{
			fail( error::TRUNCATED );
			return nullptr;
		}
		const uint8_t* ptr = _in.data() + _pos;
		_pos += count;
		return ptr;
	}

	[[nodiscard]] static constexpr uint64_t read_le_bytes( const uint8_t* ptr, size_t count )
	{
		uint64_t value = 0;
		for ( size_t i = 0; i < count; ++i )
			value |= static_cast<uint64_t>( ptr[i] ) << ( 8 * i );
		return value;
	}

	std::span<const uint8_t> _in;
	size_t _pos = 0;
	error _error{};
	bool _failed = false;
	[[no_unique_address]] std::conditional_t<features.max_depth != 0,
	                                         detail::depth_t_for<features.max_depth>,
	                                         std::monostate>
	  _depth{};
};

using reader = basic_reader<>;

namespace detail {

struct depth_access
{
	template <uint64_t Key>
	[[nodiscard]] static constexpr uint16_t depth( const basic_writer<Key>& w ) noexcept
	{
		if constexpr ( basic_writer<Key>::features.max_depth == 0 )
			return 0;
		else
			return w._depth;
	}

	template <uint64_t Key>
	[[nodiscard]] static constexpr bool depth_exceeded( const basic_writer<Key>& w ) noexcept
	{
		if constexpr ( basic_writer<Key>::features.max_depth == 0 )
			return false;
		else
			return w._depth > basic_writer<Key>::features.max_depth;
	}

	template <uint64_t Key>
	static constexpr void reset( basic_writer<Key>& w ) noexcept
	{
		if constexpr ( basic_writer<Key>::features.max_depth != 0 )
			w._depth = 0;
	}

	template <uint64_t Key>
	static constexpr void enter( basic_writer<Key>& w ) noexcept
	{
		if constexpr ( basic_writer<Key>::features.max_depth != 0 )
			++w._depth;
	}

	template <uint64_t Key>
	static constexpr void leave( basic_writer<Key>& w ) noexcept
	{
		if constexpr ( basic_writer<Key>::features.max_depth != 0 )
			--w._depth;
	}

	template <uint64_t Key>
	static constexpr void fail( basic_writer<Key>& w ) noexcept
	{
		if constexpr ( basic_writer<Key>::features.max_depth != 0 )
			w._depth = static_cast<depth_t_for<basic_writer<Key>::features.max_depth>>(
			  basic_writer<Key>::features.max_depth + 1 );
	}

	template <uint64_t Key>
	[[nodiscard]] static constexpr basic_writer<Key> counter( const basic_writer<Key>& w ) noexcept
	{
		basic_writer<Key> out;
		if constexpr ( basic_writer<Key>::features.max_depth != 0 )
			out._depth = w._depth;
		return out;
	}

	template <uint64_t Key>
	[[nodiscard]] static constexpr uint16_t depth( const basic_reader<Key>& r ) noexcept
	{
		if constexpr ( basic_reader<Key>::features.max_depth == 0 )
			return 0;
		else
			return r._depth;
	}

	template <uint64_t Key>
	[[nodiscard]] static constexpr basic_reader<Key> nested( const basic_reader<Key>& r,
	                                                         std::span<const uint8_t> bytes ) noexcept
	{
		basic_reader<Key> part( bytes );
		if constexpr ( basic_reader<Key>::features.max_depth != 0 )
			part._depth = static_cast<depth_t_for<basic_reader<Key>::features.max_depth>>( r._depth + 1 );
		return part;
	}
};

} // namespace detail

} // namespace pb
