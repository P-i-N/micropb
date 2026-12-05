#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <memory>
#include <optional>
#include <span>
#include <stddef.h>
#include <stdint.h>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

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

/// Gives the codec the `_items` and `_count` members of `repeated`, `bytes` and `string`.
struct sequence_access;

/// Gives the codec the `_storage` and `_index` members of `oneof`.
struct oneof_access;

/// Gives `pb::match` the `_storage` member of `oneof`.
struct match_access;

/// Gives the codec the `_storage` and `_has_value` members of `optional`.
struct optional_access;

template <typename T>
inline constexpr bool is_std_optional = false;
template <typename T>
inline constexpr bool is_std_optional<std::optional<T>> = true;

template <typename T>
union optional_storage
{
	struct
	{} empty;
	T value;

	constexpr optional_storage() noexcept : empty{} {}
	constexpr optional_storage( const optional_storage& ) = default;
	constexpr optional_storage& operator=( const optional_storage& ) = default;
	constexpr ~optional_storage() = default;
};

/// Smallest unsigned integer type that holds counts `0..N`.
template <size_t N>
using count_type_t = std::conditional_t<N <= 255, uint8_t, std::conditional_t<N <= 65535, uint16_t, size_t>>;

template <size_t I, typename... Ts>
struct type_at;

template <typename Head, typename... Tail>
struct type_at<0, Head, Tail...>
{
	using type = Head;
};

template <size_t I, typename Head, typename... Tail>
struct type_at<I, Head, Tail...> : type_at<I - 1, Tail...>
{};

template <typename T, typename... Ts>
inline constexpr size_t type_count_v = ( static_cast<size_t>( std::is_same_v<T, Ts> ) + ... + 0 );

template <typename T, typename... Ts>
[[nodiscard]] consteval size_t find_type_index()
{
	constexpr bool match[]{ std::is_same_v<T, Ts>... };
	for ( size_t i = 0; i < sizeof...( Ts ); ++i )
		if ( match[i] )
			return i + 1;
	return 0;
}

template <typename U, typename... Ts>
[[nodiscard]] consteval size_t find_convertible_index()
{
	using D = std::decay_t<U>;
	if constexpr ( type_count_v<D, Ts...> == 1 )
		return find_type_index<D, Ts...>();
	else if constexpr ( type_count_v<D, Ts...> == 0 )
	{
		constexpr bool conv[]{ ( !std::is_same_v<std::remove_cv_t<Ts>, bool> && std::is_convertible_v<U, Ts> )... };
		size_t found = 0;
		for ( size_t i = 0; i < sizeof...( Ts ); ++i )
		{
			if ( conv[i] )
			{
				if ( found != 0 )
					return 0;
				found = i + 1;
			}
		}
		return found;
	}
	else
		return 0;
}

template <typename... Ts>
union oneof_storage;

template <>
union oneof_storage<>
{};

template <typename Head, typename... Tail>
union oneof_storage<Head, Tail...>
{
	struct
	{} empty;
	Head head;
	oneof_storage<Tail...> tail;

	constexpr oneof_storage() noexcept : empty{} {}
	constexpr oneof_storage( const oneof_storage& ) = default;
	constexpr oneof_storage& operator=( const oneof_storage& ) = default;
	constexpr ~oneof_storage() = default;

	template <size_t I, typename... Args>
	constexpr auto& emplace_at( Args&&... args )
	{
		if constexpr ( I == 0 )
		{
			std::construct_at( const_cast<std::remove_const_t<Head>*>( &head ), std::forward<Args>( args )... );
			return head;
		}
		else
		{
			std::construct_at( &tail );
			return tail.template emplace_at<I - 1>( std::forward<Args>( args )... );
		}
	}

	template <size_t I>
	[[nodiscard]] constexpr auto& at() noexcept
	{
		if constexpr ( I == 0 )
			return head;
		else
			return tail.template at<I - 1>();
	}

	template <size_t I>
	[[nodiscard]] constexpr const auto& at() const noexcept
	{
		if constexpr ( I == 0 )
			return head;
		else
			return tail.template at<I - 1>();
	}
};

} // namespace detail

////////////////////////////////////////////////////////////////////////////////

/// Sequence that keeps up to `N` items in the object. Does not allocate.
template <typename T, size_t N>
struct repeated
{
	static constexpr size_t max_size = N;

	constexpr repeated() noexcept( std::is_nothrow_default_constructible_v<T> )
	{
		if consteval
		{
			_items = {};
		}
	}

	template <size_t M>
		requires( M <= N )
	constexpr repeated( const T ( &items )[M] ) : _count( static_cast<count_type>( M ) )
	{
		if consteval
		{
			_items = {};
		}
		std::copy_n( items, M, _items.data() );
	}

	[[nodiscard]] constexpr size_t size() const noexcept { return _count; }
	[[nodiscard]] constexpr size_t capacity() const noexcept { return N; }
	[[nodiscard]] constexpr bool empty() const noexcept { return _count == 0; }

	[[nodiscard]] constexpr T* data() noexcept { return _items.data(); }
	[[nodiscard]] constexpr const T* data() const noexcept { return _items.data(); }

	[[nodiscard]] constexpr T* begin() noexcept { return _items.data(); }
	[[nodiscard]] constexpr T* end() noexcept { return _items.data() + _count; }
	[[nodiscard]] constexpr const T* begin() const noexcept { return _items.data(); }
	[[nodiscard]] constexpr const T* end() const noexcept { return _items.data() + _count; }

	/// `index` must be less than `size()`.
	[[nodiscard]] constexpr T& operator[]( size_t index ) noexcept { return _items[index]; }
	[[nodiscard]] constexpr const T& operator[]( size_t index ) const noexcept { return _items[index]; }

	[[nodiscard]] constexpr std::span<T> span() noexcept { return { _items.data(), _count }; }
	[[nodiscard]] constexpr std::span<const T> span() const noexcept { return { _items.data(), _count }; }

	/// Returns `false` and does not add `item` when the sequence is full.
	[[nodiscard]] constexpr bool push_back( const T& item )
	{
		if ( _count == N )
			return false;

		_items[_count++] = item;
		return true;
	}

	constexpr void clear() noexcept { _count = 0; }

	template <size_t M>
	[[nodiscard]] constexpr bool operator==( const repeated<T, M>& other ) const
	{
		return _count == other.size() && std::equal( begin(), end(), other.begin() );
	}

private:
	friend struct detail::sequence_access;

	using count_type = detail::count_type_t<N>;

	std::array<T, N> _items;
	count_type _count = 0;
};

/// Key-value pair of a proto3 `map<K, V>` field.
template <typename K,
          typename V,
          int_encoding KeyEnc = int_encoding::VARINT,
          int_encoding ValEnc = int_encoding::VARINT>
struct kv_pair
{
	using key_type = K;
	using mapped_type = V;
	static constexpr int_encoding key_encoding = KeyEnc;
	static constexpr int_encoding value_encoding = ValEnc;

	K key = {};
	V value = {};

	[[nodiscard]] constexpr bool operator==( const kv_pair& ) const = default;
};

namespace detail {

template <typename Pair>
using kv_pair_field_list = field_list<Pair,
                                      field_at<typename Pair::key_type, 1, offsetof( Pair, key ), 0, Pair::key_encoding>,
                                      field_at<typename Pair::mapped_type, 2, offsetof( Pair, value ), 0, Pair::value_encoding>>;

} // namespace detail

template <typename K, typename V, int_encoding KeyEnc, int_encoding ValEnc>
struct fields_of<kv_pair<K, V, KeyEnc, ValEnc>> : detail::kv_pair_field_list<kv_pair<K, V, KeyEnc, ValEnc>>
{};

/// Fixed-capacity proto3 `map<K, V>` that keeps up to `N` entries in the object.
/// Does not allocate. Lookup is linear in `size()`.
template <typename K,
          typename V,
          size_t N,
          int_encoding KeyEnc = int_encoding::VARINT,
          int_encoding ValEnc = int_encoding::VARINT>
struct map
{
	using key_type = K;
	using mapped_type = V;
	using value_type = kv_pair<K, V, KeyEnc, ValEnc>;
	static constexpr size_t max_size = N;

	constexpr map() = default;

	template <size_t M>
		requires( M <= N )
	constexpr map( const value_type ( &items )[M] )
	{
		for ( size_t i = 0; i < M; ++i )
			static_cast<void>( insert_or_assign( items[i].key, items[i].value ) );
	}

	[[nodiscard]] constexpr size_t size() const noexcept { return _count; }
	[[nodiscard]] constexpr size_t capacity() const noexcept { return N; }
	[[nodiscard]] constexpr bool empty() const noexcept { return _count == 0; }
	[[nodiscard]] constexpr bool full() const noexcept { return _count == N; }

	[[nodiscard]] constexpr value_type* data() noexcept { return _items.data(); }
	[[nodiscard]] constexpr const value_type* data() const noexcept { return _items.data(); }

	[[nodiscard]] constexpr value_type* begin() noexcept { return _items.data(); }
	[[nodiscard]] constexpr value_type* end() noexcept { return _items.data() + _count; }
	[[nodiscard]] constexpr const value_type* begin() const noexcept { return _items.data(); }
	[[nodiscard]] constexpr const value_type* end() const noexcept { return _items.data() + _count; }

	[[nodiscard]] constexpr std::span<value_type> span() noexcept { return { _items.data(), _count }; }
	[[nodiscard]] constexpr std::span<const value_type> span() const noexcept { return { _items.data(), _count }; }

	/// Returns a pointer to the value for `key`, or null if absent.
	template <typename Key = K>
	[[nodiscard]] constexpr V* find( const Key& key ) noexcept
	{
		for ( size_t i = 0; i < _count; ++i )
			if ( _items[i].key == key )
				return &_items[i].value;
		return nullptr;
	}

	template <typename Key = K>
	[[nodiscard]] constexpr const V* find( const Key& key ) const noexcept
	{
		for ( size_t i = 0; i < _count; ++i )
			if ( _items[i].key == key )
				return &_items[i].value;
		return nullptr;
	}

	template <typename Key = K>
	[[nodiscard]] constexpr bool contains( const Key& key ) const noexcept
	{
		return find( key ) != nullptr;
	}

	/// Updates the entry for `key`, or appends a new one. Returns `false` when full.
	[[nodiscard]] constexpr bool insert_or_assign( const K& key, const V& value )
	{
		if ( V* existing = find( key ) )
		{
			*existing = value;
			return true;
		}
		if ( _count == N )
			return false;
		_items[_count++] = value_type{ key, value };
		return true;
	}

	/// Removes the entry for `key`. Returns `true` if an entry was removed.
	template <typename Key = K>
	[[nodiscard]] constexpr bool erase( const Key& key )
	{
		for ( size_t i = 0; i < _count; ++i )
		{
			if ( _items[i].key == key )
			{
				for ( size_t j = i + 1; j < _count; ++j )
					_items[j - 1] = _items[j];
				--_count;
				return true;
			}
		}
		return false;
	}

	constexpr void clear() noexcept { _count = 0; }

	template <size_t M>
	[[nodiscard]] constexpr bool operator==( const map<K, V, M, KeyEnc, ValEnc>& other ) const
	{
		if ( _count != other.size() )
			return false;
		for ( size_t i = 0; i < _count; ++i )
		{
			const V* found = other.find( _items[i].key );
			if ( found == nullptr || !( *found == _items[i].value ) )
				return false;
		}
		return true;
	}

private:
	friend struct detail::sequence_access;

	using count_type = detail::count_type_t<N>;

	std::array<value_type, N> _items;
	count_type _count = 0;
};

/// Byte sequence that keeps up to `N` bytes in the object. Does not allocate.
template <size_t N>
struct bytes
{
	static constexpr size_t max_size = N;

	constexpr bytes() noexcept
	{
		if consteval
		{
			_items = {};
		}
	}

	template <size_t M>
		requires( M <= N )
	constexpr bytes( const uint8_t ( &data )[M] ) noexcept : _count( static_cast<count_type>( M ) )
	{
		if consteval
		{
			_items = {};
		}
		std::copy_n( data, M, _items.data() );
	}

	template <size_t M>
		requires( M <= N )
	constexpr bytes( const std::array<uint8_t, M>& data ) noexcept : _count( static_cast<count_type>( M ) )
	{
		if consteval
		{
			_items = {};
		}
		std::copy_n( data.data(), M, _items.data() );
	}

	[[nodiscard]] constexpr size_t size() const noexcept { return _count; }
	[[nodiscard]] constexpr size_t capacity() const noexcept { return N; }
	[[nodiscard]] constexpr bool empty() const noexcept { return _count == 0; }

	[[nodiscard]] constexpr uint8_t* data() noexcept { return _items.data(); }
	[[nodiscard]] constexpr const uint8_t* data() const noexcept { return _items.data(); }

	[[nodiscard]] constexpr uint8_t* begin() noexcept { return _items.data(); }
	[[nodiscard]] constexpr uint8_t* end() noexcept { return _items.data() + _count; }
	[[nodiscard]] constexpr const uint8_t* begin() const noexcept { return _items.data(); }
	[[nodiscard]] constexpr const uint8_t* end() const noexcept { return _items.data() + _count; }

	/// `index` must be less than `size()`.
	[[nodiscard]] constexpr uint8_t& operator[]( size_t index ) noexcept { return _items[index]; }
	[[nodiscard]] constexpr const uint8_t& operator[]( size_t index ) const noexcept { return _items[index]; }

	[[nodiscard]] constexpr std::span<uint8_t> span() noexcept { return { _items.data(), _count }; }
	[[nodiscard]] constexpr std::span<const uint8_t> span() const noexcept { return { _items.data(), _count }; }
	[[nodiscard]] constexpr operator std::span<const uint8_t>() const noexcept { return span(); }

	/// Returns `false` and does not add `byte` when full.
	[[nodiscard]] constexpr bool push_back( uint8_t byte ) noexcept
	{
		if ( _count == N )
			return false;

		_items[_count++] = byte;
		return true;
	}

	/// Copies `data` into the buffer. Returns `false` without changing the buffer when `data.size() > N`.
	[[nodiscard]] constexpr bool assign( std::span<const uint8_t> data ) noexcept
	{
		if ( data.size() > N )
			return false;

		std::copy_n( data.data(), data.size(), _items.data() );
		_count = static_cast<count_type>( data.size() );
		return true;
	}

	constexpr void clear() noexcept { _count = 0; }

	template <size_t M>
	[[nodiscard]] constexpr bool operator==( const bytes<M>& other ) const noexcept
	{
		return _count == other.size() && std::equal( begin(), end(), other.begin() );
	}

	[[nodiscard]] friend constexpr bool operator==( const bytes& a, std::span<const uint8_t> b ) noexcept
	{
		return a.size() == b.size() && std::equal( a.begin(), a.end(), b.begin() );
	}

private:
	friend struct detail::sequence_access;

	using count_type = detail::count_type_t<N>;

	std::array<uint8_t, N> _items;
	count_type _count = 0;
};

/// Null-terminated text that keeps up to `N` bytes (plus a trailing `'\0'`) in the object. Does not allocate.
template <size_t N>
struct string
{
	static constexpr size_t max_size = N;

	constexpr string() noexcept
	{
		if consteval
		{
			_items.fill( '\0' );
		}
		else
		{
			_items[0] = '\0';
		}
	}

	/// Copies characters from `text` up to the first `'\0'` (at most `M - 1` bytes).
	template <size_t M>
		requires( M >= 1 && M - 1 <= N )
	constexpr string( const char ( &text )[M] ) noexcept
	{
		if consteval
		{
			_items.fill( '\0' );
		}
		const char* stop = std::find( text, text + ( M - 1 ), '\0' );
		_count = static_cast<count_type>( stop - text );
		std::copy_n( text, _count, _items.data() );
		_items[_count] = '\0';
	}

	[[nodiscard]] constexpr size_t size() const noexcept { return _count; }
	[[nodiscard]] constexpr size_t length() const noexcept { return _count; }
	[[nodiscard]] constexpr size_t capacity() const noexcept { return N; }
	[[nodiscard]] constexpr bool empty() const noexcept { return _count == 0; }

	[[nodiscard]] constexpr const char* c_str() const noexcept { return _items.data(); }
	[[nodiscard]] constexpr char* data() noexcept { return _items.data(); }
	[[nodiscard]] constexpr const char* data() const noexcept { return _items.data(); }

	[[nodiscard]] constexpr char* begin() noexcept { return _items.data(); }
	[[nodiscard]] constexpr char* end() noexcept { return _items.data() + _count; }
	[[nodiscard]] constexpr const char* begin() const noexcept { return _items.data(); }
	[[nodiscard]] constexpr const char* end() const noexcept { return _items.data() + _count; }

	/// `index` must be less than `size()`.
	[[nodiscard]] constexpr char& operator[]( size_t index ) noexcept { return _items[index]; }
	[[nodiscard]] constexpr const char& operator[]( size_t index ) const noexcept { return _items[index]; }

	[[nodiscard]] constexpr std::string_view view() const noexcept { return { _items.data(), _count }; }
	[[nodiscard]] constexpr operator std::string_view() const noexcept { return view(); }

	/// Returns `false` and does not add `ch` when full.
	[[nodiscard]] constexpr bool push_back( char ch ) noexcept
	{
		if ( _count == N )
			return false;

		_items[_count++] = ch;
		_items[_count] = '\0';
		return true;
	}

	/// Copies `text` into the buffer. Returns `false` without changing the buffer when `text.size() > N`.
	[[nodiscard]] constexpr bool assign( std::string_view text ) noexcept
	{
		if ( text.size() > N )
			return false;

		std::copy_n( text.data(), text.size(), _items.data() );
		_count = static_cast<count_type>( text.size() );
		_items[_count] = '\0';
		return true;
	}

	constexpr void clear() noexcept
	{
		_count = 0;
		_items[0] = '\0';
	}

	template <size_t M>
	[[nodiscard]] constexpr bool operator==( const string<M>& other ) const noexcept
	{
		return view() == other.view();
	}

	[[nodiscard]] friend constexpr bool operator==( const string& a, std::string_view b ) noexcept
	{
		return a.view() == b;
	}

private:
	friend struct detail::sequence_access;

	using count_type = detail::count_type_t<N>;

	std::array<char, N + 1> _items;
	count_type _count = 0;
};

/// Fixed-layout optional value for proto3 explicit presence. Does not allocate
/// and does not zero-initialize `T` when disengaged. Supports `std::nullopt`
/// and converts to and from `std::optional<T>`.
template <typename T>
struct optional
{
	static_assert( std::is_trivially_destructible_v<T>, "pb::optional value must be trivially destructible" );

	using value_type = T;

	constexpr optional() noexcept = default;
	constexpr optional( std::nullopt_t ) noexcept {}
	constexpr optional( const optional& ) = default;
	constexpr optional( optional&& ) = default;
	constexpr optional& operator=( const optional& ) = default;
	constexpr optional& operator=( optional&& ) = default;
	constexpr ~optional() = default;

	constexpr optional( const std::optional<T>& other )
		requires( !std::is_const_v<T> && std::is_copy_constructible_v<T> )
	{
		if ( other.has_value() )
			emplace( *other );
	}

	constexpr optional( std::optional<T>&& other )
		requires( !std::is_const_v<T> && std::is_move_constructible_v<T> )
	{
		if ( other.has_value() )
			emplace( std::move( *other ) );
	}

	template <typename... Args>
		requires std::is_constructible_v<T, Args...>
	constexpr explicit optional( std::in_place_t, Args&&... args )
	{
		emplace( std::forward<Args>( args )... );
	}

	template <typename U = T>
		requires( !std::is_same_v<std::remove_cvref_t<U>, optional> &&
		          !detail::is_std_optional<std::remove_cvref_t<U>> &&
		          !std::is_same_v<std::remove_cvref_t<U>, std::in_place_t> &&
		          !std::is_same_v<std::remove_cvref_t<U>, std::nullopt_t> && std::is_constructible_v<T, U> )
	constexpr explicit( !std::is_convertible_v<U, T> ) optional( U&& value )
	{
		emplace( std::forward<U>( value ) );
	}

	constexpr optional& operator=( std::nullopt_t ) noexcept
	{
		reset();
		return *this;
	}

	constexpr optional& operator=( const std::optional<T>& other )
		requires( !std::is_const_v<T> && std::is_copy_constructible_v<T> && std::is_copy_assignable_v<T> )
	{
		if ( !other.has_value() )
			reset();
		else if ( _has_value )
			_storage.value = *other;
		else
			emplace( *other );
		return *this;
	}

	constexpr optional& operator=( std::optional<T>&& other )
		requires( !std::is_const_v<T> && std::is_move_constructible_v<T> && std::is_move_assignable_v<T> )
	{
		if ( !other.has_value() )
			reset();
		else if ( _has_value )
			_storage.value = std::move( *other );
		else
			emplace( std::move( *other ) );
		return *this;
	}

	template <typename U = T>
		requires( !std::is_same_v<std::remove_cvref_t<U>, optional> &&
		          !detail::is_std_optional<std::remove_cvref_t<U>> &&
		          !std::is_same_v<std::remove_cvref_t<U>, std::nullopt_t> && std::is_constructible_v<T, U> &&
		          std::is_assignable_v<T&, U> )
	constexpr optional& operator=( U&& value )
	{
		if ( _has_value )
			_storage.value = std::forward<U>( value );
		else
			emplace( std::forward<U>( value ) );
		return *this;
	}

	[[nodiscard]] constexpr operator std::optional<T>() const&
		requires( !std::is_const_v<T> && std::is_copy_constructible_v<T> )
	{
		if ( _has_value )
			return std::optional<T>( std::in_place, _storage.value );
		return std::nullopt;
	}

	[[nodiscard]] constexpr operator std::optional<T>() &&
		requires( !std::is_const_v<T> && std::is_move_constructible_v<T> )
	{
		if ( _has_value )
			return std::optional<T>( std::in_place, std::move( _storage.value ) );
		return std::nullopt;
	}

	[[nodiscard]] constexpr bool has_value() const noexcept { return _has_value; }
	[[nodiscard]] constexpr explicit operator bool() const noexcept { return _has_value; }

	[[nodiscard]] constexpr T* operator->() noexcept { return &_storage.value; }
	[[nodiscard]] constexpr const T* operator->() const noexcept { return &_storage.value; }

	[[nodiscard]] constexpr T& operator*() & noexcept { return _storage.value; }
	[[nodiscard]] constexpr const T& operator*() const& noexcept { return _storage.value; }
	[[nodiscard]] constexpr T&& operator*() && noexcept { return std::move( _storage.value ); }
	[[nodiscard]] constexpr const T&& operator*() const&& noexcept { return std::move( _storage.value ); }

	[[nodiscard]] constexpr T& value() & noexcept { return _storage.value; }
	[[nodiscard]] constexpr const T& value() const& noexcept { return _storage.value; }
	[[nodiscard]] constexpr T&& value() && noexcept { return std::move( _storage.value ); }
	[[nodiscard]] constexpr const T&& value() const&& noexcept { return std::move( _storage.value ); }

	template <typename U>
	[[nodiscard]] constexpr T value_or( U&& fallback ) const&
	{
		return _has_value ? _storage.value : static_cast<T>( std::forward<U>( fallback ) );
	}

	template <typename U>
	[[nodiscard]] constexpr T value_or( U&& fallback ) &&
	{
		return _has_value ? std::move( _storage.value ) : static_cast<T>( std::forward<U>( fallback ) );
	}

	template <typename... Args>
		requires std::is_constructible_v<T, Args...>
	constexpr T& emplace( Args&&... args )
	{
		std::construct_at( const_cast<std::remove_const_t<T>*>( &_storage.value ), std::forward<Args>( args )... );
		_has_value = true;
		return _storage.value;
	}

	constexpr void reset() noexcept { _has_value = false; }

private:
	friend struct detail::optional_access;

	detail::optional_storage<T> _storage;
	bool _has_value = false;
};

namespace detail {

template <typename T>
inline constexpr bool is_optional = false;
template <typename T>
inline constexpr bool is_optional<optional<T>> = true;

} // namespace detail

template <typename T, typename U>
	requires requires( const T& lhs, const U& rhs ) {
		{ lhs == rhs } -> std::convertible_to<bool>;
	}
[[nodiscard]] constexpr bool operator==( const optional<T>& a, const optional<U>& b )
{
	return a.has_value() == b.has_value() && ( !a.has_value() || *a == *b );
}

template <typename T, typename U>
	requires requires( const T& lhs, const U& rhs ) {
		{ lhs == rhs } -> std::convertible_to<bool>;
	}
[[nodiscard]] constexpr bool operator==( const optional<T>& a, const std::optional<U>& b )
{
	return a.has_value() == b.has_value() && ( !a.has_value() || *a == *b );
}

template <typename T, typename U>
	requires requires( const U& lhs, const T& rhs ) {
		{ lhs == rhs } -> std::convertible_to<bool>;
	}
[[nodiscard]] constexpr bool operator==( const std::optional<U>& a, const optional<T>& b )
{
	return a.has_value() == b.has_value() && ( !a.has_value() || *a == *b );
}

template <typename T, typename U>
	requires requires( const T& lhs, const U& rhs ) {
		{ lhs == rhs } -> std::convertible_to<bool>;
	}
[[nodiscard]] constexpr bool operator!=( const optional<T>& a, const std::optional<U>& b )
{
	return !( a == b );
}

template <typename T, typename U>
	requires requires( const U& lhs, const T& rhs ) {
		{ lhs == rhs } -> std::convertible_to<bool>;
	}
[[nodiscard]] constexpr bool operator!=( const std::optional<U>& a, const optional<T>& b )
{
	return !( a == b );
}

template <typename T>
[[nodiscard]] constexpr bool operator==( const optional<T>& a, std::nullopt_t ) noexcept
{
	return !a.has_value();
}

template <typename T, typename U>
	requires( !detail::is_optional<U> && !detail::is_std_optional<U> && !std::is_same_v<U, std::nullopt_t> &&
	          requires( const T& lhs, const U& rhs ) {
		          { lhs == rhs } -> std::convertible_to<bool>;
	          } )
[[nodiscard]] constexpr bool operator==( const optional<T>& a, const U& b )
{
	return a.has_value() && *a == b;
}

/// Tag type for 1-based `pb::oneof` alternative index `I`.
template <size_t I>
struct oneof_tag : std::integral_constant<size_t, I>
{};

/// Tagged union for proto3 `oneof` fields. Alternatives use 1-based indices
/// `1..sizeof...(Ts)` in declaration order; `index()` returns `0` when unset.
/// Does not allocate and requires no `std::monostate`.
template <typename... Ts>
struct oneof
{
	static_assert( sizeof...( Ts ) > 0, "pb::oneof must have at least one alternative" );
	static_assert( ( std::is_trivially_destructible_v<Ts> && ... ),
	               "pb::oneof alternatives must be trivially destructible" );

	static constexpr size_t alternative_count = sizeof...( Ts );

	template <size_t I>
		requires( I >= 1 && I <= sizeof...( Ts ) )
	using alternative_t = typename detail::type_at<I - 1, Ts...>::type;

	constexpr oneof() noexcept = default;

	template <size_t I, typename... Args>
		requires( I >= 1 && I <= sizeof...( Ts ) )
	constexpr explicit oneof( std::in_place_index_t<I>, Args&&... args )
	{
		emplace<I>( std::forward<Args>( args )... );
	}

	template <typename U>
		requires( !std::is_same_v<std::decay_t<U>, oneof> && detail::find_convertible_index<U, Ts...>() != 0 )
	constexpr oneof( U&& value )
	{
		emplace<detail::find_convertible_index<U, Ts...>()>( std::forward<U>( value ) );
	}

	[[nodiscard]] constexpr size_t index() const noexcept { return _index; }
	[[nodiscard]] constexpr bool has_value() const noexcept { return _index != 0; }
	[[nodiscard]] constexpr explicit operator bool() const noexcept { return _index != 0; }

	constexpr void reset() noexcept { _index = 0; }

	template <size_t I, typename... Args>
		requires( I >= 1 && I <= sizeof...( Ts ) )
	constexpr alternative_t<I>& emplace( Args&&... args )
	{
		alternative_t<I>& slot = _storage.template emplace_at<I - 1>( std::forward<Args>( args )... );
		_index = static_cast<index_type>( I );
		return slot;
	}

	template <typename T, typename... Args>
		requires( detail::type_count_v<T, Ts...> == 1 )
	constexpr T& emplace( Args&&... args )
	{
		return emplace<detail::find_type_index<T, Ts...>()>( std::forward<Args>( args )... );
	}

	template <size_t I>
		requires( I >= 1 && I <= sizeof...( Ts ) )
	[[nodiscard]] constexpr alternative_t<I>* get_if() noexcept
	{
		return _index == I ? &_storage.template at<I - 1>() : nullptr;
	}

	template <size_t I>
		requires( I >= 1 && I <= sizeof...( Ts ) )
	[[nodiscard]] constexpr const alternative_t<I>* get_if() const noexcept
	{
		return _index == I ? &_storage.template at<I - 1>() : nullptr;
	}

	template <typename T>
		requires( detail::type_count_v<T, Ts...> == 1 )
	[[nodiscard]] constexpr T* get_if() noexcept
	{
		return get_if<detail::find_type_index<T, Ts...>()>();
	}

	template <typename T>
		requires( detail::type_count_v<T, Ts...> == 1 )
	[[nodiscard]] constexpr const T* get_if() const noexcept
	{
		return get_if<detail::find_type_index<T, Ts...>()>();
	}

	template <size_t I>
		requires( I >= 1 && I <= sizeof...( Ts ) )
	[[nodiscard]] constexpr bool holds() const noexcept
	{
		return _index == I;
	}

	template <typename T>
		requires( detail::type_count_v<T, Ts...> == 1 )
	[[nodiscard]] constexpr bool holds() const noexcept
	{
		return holds<detail::find_type_index<T, Ts...>()>();
	}

	[[nodiscard]] constexpr bool operator==( const oneof& other ) const
	{
		if ( _index != other._index )
			return false;
		if ( _index == 0 )
			return true;
		return equal_at( other, std::make_index_sequence<sizeof...( Ts )>{} );
	}

private:
	friend struct detail::oneof_access;
	friend struct detail::match_access;

	using index_type = detail::count_type_t<sizeof...( Ts )>;

	template <size_t... Is>
	[[nodiscard]] constexpr bool equal_at( const oneof& other, std::index_sequence<Is...> ) const
	{
		bool eq = false;
		static_cast<void>(
		  ( ( _index == Is + 1 && ( eq = ( _storage.template at<Is>() == other._storage.template at<Is>() ), true ) ) ||
		    ... ) );
		return eq;
	}

	detail::oneof_storage<Ts...> _storage;
	index_type _index = 0;
};

template <size_t I, typename... Ts>
[[nodiscard]] constexpr auto* get_if( oneof<Ts...>* value ) noexcept
{
	return value != nullptr ? value->template get_if<I>() : nullptr;
}

template <size_t I, typename... Ts>
[[nodiscard]] constexpr auto* get_if( const oneof<Ts...>* value ) noexcept
{
	return value != nullptr ? value->template get_if<I>() : nullptr;
}

template <typename T, typename... Ts>
[[nodiscard]] constexpr T* get_if( oneof<Ts...>* value ) noexcept
{
	return value != nullptr ? value->template get_if<T>() : nullptr;
}

template <typename T, typename... Ts>
[[nodiscard]] constexpr const T* get_if( const oneof<Ts...>* value ) noexcept
{
	return value != nullptr ? value->template get_if<T>() : nullptr;
}

template <typename T, typename... Ts>
[[nodiscard]] constexpr bool holds_alternative( const oneof<Ts...>& value ) noexcept
{
	return value.template holds<T>();
}

namespace detail {

template <typename T>
inline constexpr bool is_oneof = false;
template <typename... Ts>
inline constexpr bool is_oneof<oneof<Ts...>> = true;

struct match_access
{
	template <size_t I, typename Oneof>
	[[nodiscard]] static constexpr decltype( auto ) slot( Oneof&& value ) noexcept
	{
		return std::forward_like<Oneof>( value._storage.template at<I - 1>() );
	}
};

template <typename Oneof, size_t I>
struct match_arg
{
	using type = decltype( match_access::slot<I>( std::declval<Oneof>() ) );
};

template <typename Oneof>
struct match_arg<Oneof, 0>
{
	using type = std::monostate&&;
};

template <typename Oneof, size_t I>
using match_arg_t = typename match_arg<Oneof, I>::type;

template <typename T, typename U>
inline constexpr bool is_view_of = false;
template <size_t N>
inline constexpr bool is_view_of<string<N>, std::string_view> = true;
template <size_t N>
inline constexpr bool is_view_of<bytes<N>, std::span<const uint8_t>> = true;
template <size_t N>
inline constexpr bool is_view_of<std::array<uint8_t, N>, std::span<const uint8_t>> = true;

template <typename T, typename U>
[[nodiscard]] consteval bool same_or_view()
{
	if constexpr ( std::same_as<T, U> )
		return true;
	else if constexpr ( is_standard_integer<T>() && is_standard_integer<U>() )
		return std::is_signed_v<T> == std::is_signed_v<U> &&
		       ( sizeof( T ) == sizeof( U ) || ( sizeof( T ) < 4 && sizeof( U ) == 4 ) );
	else
		return is_view_of<T, U>;
}

template <typename Ref>
struct strict_arg
{
	using value_type = std::remove_cvref_t<Ref>;

	template <typename U>
		requires( ( std::is_const_v<std::remove_reference_t<Ref>> || !std::same_as<std::remove_cvref_t<U>, value_type> ) &&
		          same_or_view<value_type, std::remove_cvref_t<U>>() && std::convertible_to<Ref, U> )
	operator U() const noexcept;

	template <typename U>
		requires( std::same_as<std::remove_cvref_t<U>, value_type> && std::convertible_to<Ref, U&> )
	operator U&() const noexcept;

	template <typename U>
		requires( std::same_as<std::remove_cvref_t<U>, value_type> && !std::is_lvalue_reference_v<Ref> &&
		          std::convertible_to<Ref, U&&> )
	operator U&&() const noexcept;
};

template <typename F, typename Oneof, size_t I>
[[nodiscard]] consteval bool tagged_accepts()
{
	if constexpr ( I == 0 )
		return false;
	else
		return std::invocable<F, oneof_tag<I>, match_arg_t<Oneof, I>> &&
		       std::invocable<F, strict_arg<oneof_tag<I>&&>, match_arg_t<Oneof, I>>;
}

template <typename F, typename Oneof, size_t I>
[[nodiscard]] consteval bool plain_accepts()
{
	using arg_type = match_arg_t<Oneof, I>;
	return std::invocable<F, arg_type> && std::invocable<F, strict_arg<arg_type>>;
}

template <typename F, typename Oneof, size_t I>
[[nodiscard]] consteval bool accepts_state()
{
	return tagged_accepts<F, Oneof, I>() || plain_accepts<F, Oneof, I>();
}

enum class match_check : uint8_t
{
	OK,
	AMBIGUOUS,
	UNUSED,
	UNHANDLED,
};

template <size_t I, typename Oneof, typename... Fs>
inline constexpr std::array<bool, sizeof...( Fs )> state_row_v{ accepts_state<Fs, Oneof, I>()... };

template <typename Oneof, typename... Fs, size_t... Is>
[[nodiscard]] consteval match_check check_match_impl( std::index_sequence<Is...> )
{
	constexpr size_t state_n = sizeof...( Is );
	constexpr size_t fn_n = sizeof...( Fs );
	if constexpr ( fn_n == 0 )
	{
		return match_check::UNHANDLED;
	}
	else
	{
		constexpr std::array<bool, fn_n> matrix[state_n]{ state_row_v<Is, Oneof, Fs...>... };
		for ( size_t i = 0; i < state_n; ++i )
		{
			size_t matches = 0;
			for ( size_t j = 0; j < fn_n; ++j )
				matches += matrix[i][j] ? 1u : 0u;
			if ( matches > 1 )
				return match_check::AMBIGUOUS;
		}
		for ( size_t j = 0; j < fn_n; ++j )
		{
			size_t matches = 0;
			for ( size_t i = 0; i < state_n; ++i )
				matches += matrix[i][j] ? 1u : 0u;
			if ( matches > 1 )
				return match_check::AMBIGUOUS;
			if ( matches == 0 )
				return match_check::UNUSED;
		}
		for ( size_t i = 0; i < state_n; ++i )
		{
			size_t matches = 0;
			for ( size_t j = 0; j < fn_n; ++j )
				matches += matrix[i][j] ? 1u : 0u;
			if ( matches == 0 )
				return match_check::UNHANDLED;
		}
		return match_check::OK;
	}
}

template <typename Oneof, typename... Fs>
[[nodiscard]] consteval match_check check_match()
{
	return check_match_impl<Oneof, Fs...>(
	  std::make_index_sequence<std::remove_cvref_t<Oneof>::alternative_count + 1>{} );
}

template <size_t I, typename Oneof, typename... Fs>
[[nodiscard]] consteval size_t matched_fn_index()
{
	constexpr bool ok[]{ accepts_state<Fs, Oneof, I>()... };
	for ( size_t j = 0; j < sizeof...( Fs ); ++j )
		if ( ok[j] )
			return j;
	return 0;
}

template <size_t J, typename Head, typename... Tail>
[[nodiscard]] constexpr decltype( auto ) pack_at( Head&& head, Tail&&... tail ) noexcept
{
	if constexpr ( J == 0 )
	{
		( static_cast<void>( tail ), ... );
		return std::forward<Head>( head );
	}
	else
	{
		static_cast<void>( head );
		return pack_at<J - 1>( std::forward<Tail>( tail )... );
	}
}

template <size_t I, typename Oneof, typename F>
constexpr decltype( auto ) invoke_match_state( Oneof&& value, F&& fn )
{
	if constexpr ( I == 0 )
	{
		static_cast<void>( value );
		return std::forward<F>( fn )( std::monostate{} );
	}
	else if constexpr ( tagged_accepts<F, Oneof, I>() )
	{
		return std::forward<F>( fn )( oneof_tag<I>{}, match_access::slot<I>( std::forward<Oneof>( value ) ) );
	}
	else
	{
		return std::forward<F>( fn )( match_access::slot<I>( std::forward<Oneof>( value ) ) );
	}
}

template <size_t I, typename Oneof, typename... Fs>
constexpr decltype( auto ) dispatch_state( Oneof&& value, Fs&&... fns )
{
	constexpr size_t j = matched_fn_index<I, Oneof, Fs...>();
	return invoke_match_state<I>( std::forward<Oneof>( value ), pack_at<j>( std::forward<Fs>( fns )... ) );
}

template <size_t I, typename Oneof, typename... Fs>
using state_return_t = decltype( dispatch_state<I>( std::declval<Oneof>(), std::declval<Fs>()... ) );

template <typename A, typename B>
[[nodiscard]] consteval bool same_return_type()
{
	if constexpr ( std::same_as<A, B> )
		return true;
	else if constexpr ( is_standard_integer<A>() && is_standard_integer<B>() && !std::is_const_v<A> &&
	                    !std::is_const_v<B> )
		return std::is_signed_v<A> == std::is_signed_v<B> && sizeof( A ) == sizeof( B );
	else
		return false;
}

template <typename Oneof, typename... Fs, size_t... Is>
[[nodiscard]] consteval bool check_match_return_impl( std::index_sequence<Is...> )
{
	using R0 = state_return_t<0, Oneof, Fs...>;
	return ( same_return_type<R0, state_return_t<Is, Oneof, Fs...>>() && ... );
}

template <typename Oneof, typename... Fs>
[[nodiscard]] consteval bool check_match_return()
{
	return check_match_return_impl<Oneof, Fs...>(
	  std::make_index_sequence<std::remove_cvref_t<Oneof>::alternative_count + 1>{} );
}

template <typename Oneof, typename... Fs, size_t... Is>
consteval auto deduce_match_return( std::index_sequence<Is...> ) -> typename std::conditional_t<
  ( std::same_as<state_return_t<0, Oneof, Fs...>, state_return_t<Is, Oneof, Fs...>> && ... ),
  std::type_identity<state_return_t<0, Oneof, Fs...>>,
  std::common_type<state_return_t<Is, Oneof, Fs...>...>>::type;

template <typename Oneof, typename... Fs>
using match_return_t = decltype( deduce_match_return<Oneof, Fs...>(
  std::make_index_sequence<std::remove_cvref_t<Oneof>::alternative_count + 1>{} ) );

template <size_t I, typename R, typename Oneof, typename... Fs>
constexpr R dispatch_case( Oneof&& value, Fs&&... fns )
{
	if constexpr ( I <= std::remove_cvref_t<Oneof>::alternative_count )
	{
		return dispatch_state<I>( std::forward<Oneof>( value ), std::forward<Fs>( fns )... );
	}
	else
	{
		static_cast<void>( value );
		( static_cast<void>( fns ), ... );
		std::unreachable();
	}
}

template <size_t Base, typename Oneof, typename... Fs>
constexpr decltype( auto ) dispatch_match( size_t idx, Oneof&& value, Fs&&... fns )
{
	using R = match_return_t<Oneof, Fs...>;
	constexpr size_t max_idx = std::remove_cvref_t<Oneof>::alternative_count;
	switch ( idx )
	{
		case Base + 0: return dispatch_case<Base + 0, R>( std::forward<Oneof>( value ), std::forward<Fs>( fns )... );
		case Base + 1: return dispatch_case<Base + 1, R>( std::forward<Oneof>( value ), std::forward<Fs>( fns )... );
		case Base + 2: return dispatch_case<Base + 2, R>( std::forward<Oneof>( value ), std::forward<Fs>( fns )... );
		case Base + 3: return dispatch_case<Base + 3, R>( std::forward<Oneof>( value ), std::forward<Fs>( fns )... );
		case Base + 4: return dispatch_case<Base + 4, R>( std::forward<Oneof>( value ), std::forward<Fs>( fns )... );
		case Base + 5: return dispatch_case<Base + 5, R>( std::forward<Oneof>( value ), std::forward<Fs>( fns )... );
		case Base + 6: return dispatch_case<Base + 6, R>( std::forward<Oneof>( value ), std::forward<Fs>( fns )... );
		case Base + 7: return dispatch_case<Base + 7, R>( std::forward<Oneof>( value ), std::forward<Fs>( fns )... );
		default:
			if constexpr ( Base + 8 <= max_idx )
			{
				return dispatch_match<Base + 8>( idx, std::forward<Oneof>( value ), std::forward<Fs>( fns )... );
			}
			else
			{
				static_cast<void>( value );
				( static_cast<void>( fns ), ... );
				std::unreachable();
			}
	}
}

} // namespace detail

/// Calls the one callable in `fns` that matches the active alternative of `value`
/// (or `std::monostate` when unset) and returns its result. Each alternative and
/// `std::monostate` must match one distinct callable, and all callables must
/// return the same type. Use `(pb::oneof_tag<I>, value)` to disambiguate
/// alternatives that share a type.
template <typename Oneof, typename... Fs>
	requires detail::is_oneof<std::remove_cvref_t<Oneof>>
constexpr decltype( auto ) match( Oneof&& value, Fs&&... fns )
{
	constexpr detail::match_check status = detail::check_match<Oneof, Fs...>();
	if constexpr ( status == detail::match_check::AMBIGUOUS )
		static_assert( status == detail::match_check::OK,
		               "pb: match_ambiguous: each alternative and std::monostate must match a single callable" );
	else if constexpr ( status == detail::match_check::UNUSED )
		static_assert( status == detail::match_check::OK,
		               "pb: match_unused: a callable in pb::match matches no alternative" );
	else if constexpr ( status == detail::match_check::UNHANDLED )
		static_assert( status == detail::match_check::OK,
		               "pb: match_unhandled: pb::match requires a callable for each alternative and std::monostate" );
	else if constexpr ( !detail::check_match_return<Oneof, Fs...>() )
		static_assert( detail::check_match_return<Oneof, Fs...>(),
		               "pb: match_return_type: all callables in pb::match must return the same type" );
	else
		return detail::dispatch_match<0>( value.index(), std::forward<Oneof>( value ), std::forward<Fs>( fns )... );
}

/// Memory for `std::span<const T>` repeated fields and `const T*` message
/// pointers that `decode` makes. The caller owns the storage. The arena gives
/// out aligned blocks from the start of the storage and never frees one block:
/// `clear()` frees all. Does not allocate.
struct arena
{
	constexpr explicit arena( std::span<uint8_t> storage ) : _storage( storage ) {}

	/// Bytes that the blocks use, with the padding for alignment.
	[[nodiscard]] constexpr size_t used() const { return _used; }
	[[nodiscard]] constexpr size_t capacity() const { return _storage.size(); }

	/// Prefix of the storage that the arena has allocated, including alignment padding.
	[[nodiscard]] constexpr std::span<uint8_t> used_span() const { return _storage.first( _used ); }

	/// Unallocated suffix of the storage.
	[[nodiscard]] constexpr std::span<uint8_t> remaining_span() const { return _storage.subspan( _used ); }

	/// Frees all blocks. Each message that `decode` wrote with this arena is then not valid.
	constexpr void clear() { _used = 0; }

	/// A block of `size` bytes at a multiple of `alignment`, or null when the
	/// storage is too small. `alignment` is a power of 2.
	[[nodiscard]] void* allocate( size_t size, size_t alignment )
	{
		const auto address = reinterpret_cast<uintptr_t>( _storage.data() ) + _used;
		const size_t padding = ( ( address + alignment - 1 ) & ~( alignment - 1 ) ) - address;
		const size_t remaining = _storage.size() - _used;
		if ( padding > remaining || size > remaining - padding )
			return nullptr;

		uint8_t* block = _storage.data() + _used + padding;
		_used += padding + size;
		return block;
	}

private:
	std::span<uint8_t> _storage;
	size_t _used = 0;
};

static_assert( sizeof( arena ) == sizeof( std::span<uint8_t> ) + sizeof( size_t ) );

////////////////////////////////////////////////////////////////////////////////

/// List of message types, emitted per `.proto` file by `protoc-gen-micropb`
/// so callers can join module schemas into one `pb::feature_set`.
template <typename... Ts>
struct type_list
{};

/// Encoding width of the ROM field tables that an interpreter supports.
enum class table_format : uint8_t
{
	/// 1-halfword entries only (no `pb::oneof`, offsets <= 127, tag delta 1..8, <= 10 compound types).
	SHORT = 0,
	/// 1- and 2-halfword entries (tags and offsets <= 4095, <= 73 compound types, 1 `pb::oneof` <= 32 alts).
	COMPACT = 1,
	/// 1-, 2-, and 5-halfword entries (tags <= 2^29 - 1, offsets <= 65535, <= 255 compound types, multiple oneofs).
	WIDE = 2,
};

/// Compile-time feature configuration for `pb::codec<F>`. Every capability flag
/// starts at `false`, so `operator|` joins two sets cleanly.
struct feature_set
{
	// Compound and container capabilities (derived by `pb::features_of`).
	bool optional = false;
	bool oneof = false;
	bool submessage = false;
	bool pointer = false;
	bool repeated_scalar = false;
	bool repeated_compound = false;
	bool span_sequence = false;
	bool array_repeated = false;
	bool map = false;
	bool count_16 = false;
	bool view_string = false;
	bool view_bytes = false;
	bool owned_string = false;
	bool owned_bytes = false;
	bool fixed_bytes = false;

	// Scalar and wire-encoding capabilities (derived by `pb::features_of`).
	bool int64 = false;
	bool signed_varint = false;
	bool zigzag = false;
	bool fixed32 = false;
	bool fixed64 = false;
	bool narrow_int = false;
	bool bool_scalar = false;
	bool unsigned_enum32 = false;

	// Table and encode-tag bounds (derived by `pb::features_of`).
	table_format table = table_format::SHORT;
	bool multi_byte_tags = false;

	// Policy and tuning knobs.
	uint16_t max_depth = 0;
	bool copy_view = false;
	bool reject_unknown = false;
	bool fast = false;

	[[nodiscard]] constexpr bool has_repeated() const noexcept
	{
		return repeated_scalar || repeated_compound || map;
	}

	[[nodiscard]] constexpr bool has_string_or_bytes() const noexcept
	{
		return view_string || view_bytes || owned_string || owned_bytes || fixed_bytes;
	}

	/// `true` when this feature set supports every schema capability required by `req`.
	/// Codec policy/tuning flags (`copy_view`, `reject_unknown`, `fast`) are not schema requirements.
	[[nodiscard]] constexpr bool covers( feature_set req ) const noexcept
	{
		return ( !req.optional || optional ) && ( !req.oneof || oneof ) && ( !req.submessage || submessage ) &&
		       ( !req.pointer || pointer ) && ( !req.repeated_scalar || repeated_scalar ) &&
		       ( !req.repeated_compound || repeated_compound ) && ( !req.span_sequence || span_sequence ) &&
		       ( !req.array_repeated || array_repeated ) && ( !req.map || map ) && ( !req.count_16 || count_16 ) &&
		       ( !req.view_string || view_string ) && ( !req.view_bytes || view_bytes ) &&
		       ( !req.owned_string || owned_string ) && ( !req.owned_bytes || owned_bytes ) &&
		       ( !req.fixed_bytes || fixed_bytes ) && ( !req.int64 || int64 ) &&
		       ( !req.signed_varint || signed_varint ) && ( !req.zigzag || zigzag ) && ( !req.fixed32 || fixed32 ) &&
		       ( !req.fixed64 || fixed64 ) && ( !req.narrow_int || narrow_int ) && ( !req.bool_scalar || bool_scalar ) &&
		       ( !req.unsigned_enum32 || unsigned_enum32 ) && ( req.table <= table ) &&
		       ( !req.multi_byte_tags || multi_byte_tags ) && ( req.max_depth == 0 || max_depth != 0 );
	}

	[[nodiscard]] friend constexpr feature_set operator|( feature_set a, feature_set b ) noexcept
	{
		return {
			.optional = a.optional || b.optional,
			.oneof = a.oneof || b.oneof,
			.submessage = a.submessage || b.submessage,
			.pointer = a.pointer || b.pointer,
			.repeated_scalar = a.repeated_scalar || b.repeated_scalar,
			.repeated_compound = a.repeated_compound || b.repeated_compound,
			.span_sequence = a.span_sequence || b.span_sequence,
			.array_repeated = a.array_repeated || b.array_repeated,
			.map = a.map || b.map,
			.count_16 = a.count_16 || b.count_16,
			.view_string = a.view_string || b.view_string,
			.view_bytes = a.view_bytes || b.view_bytes,
			.owned_string = a.owned_string || b.owned_string,
			.owned_bytes = a.owned_bytes || b.owned_bytes,
			.fixed_bytes = a.fixed_bytes || b.fixed_bytes,
			.int64 = a.int64 || b.int64,
			.signed_varint = a.signed_varint || b.signed_varint,
			.zigzag = a.zigzag || b.zigzag,
			.fixed32 = a.fixed32 || b.fixed32,
			.fixed64 = a.fixed64 || b.fixed64,
			.narrow_int = a.narrow_int || b.narrow_int,
			.bool_scalar = a.bool_scalar || b.bool_scalar,
			.unsigned_enum32 = a.unsigned_enum32 || b.unsigned_enum32,
			.table = a.table > b.table ? a.table : b.table,
			.multi_byte_tags = a.multi_byte_tags || b.multi_byte_tags,
			.max_depth = a.max_depth > b.max_depth ? a.max_depth : b.max_depth,
			.copy_view = a.copy_view || b.copy_view,
			.reject_unknown = a.reject_unknown || b.reject_unknown,
			.fast = a.fast || b.fast,
		};
	}

	constexpr bool operator==( const feature_set& ) const = default;
};

/// Default feature set used by free `pb::encode`, `pb::decode`, and `pb::encoded_size`:
/// all proto3 field kinds, compact 2-halfword tables, max depth 32, zero-copy views, and small-ROM mode.
inline constexpr feature_set default_features{
	.optional = true,
	.oneof = true,
	.submessage = true,
	.pointer = true,
	.repeated_scalar = true,
	.repeated_compound = true,
	.span_sequence = true,
	.array_repeated = true,
	.map = true,
	.count_16 = true,
	.view_string = true,
	.view_bytes = true,
	.owned_string = true,
	.owned_bytes = true,
	.fixed_bytes = true,
	.int64 = true,
	.signed_varint = true,
	.zigzag = true,
	.fixed32 = true,
	.fixed64 = true,
	.narrow_int = true,
	.bool_scalar = true,
	.unsigned_enum32 = true,
	.table = table_format::COMPACT,
	.multi_byte_tags = true,
	.max_depth = 32,
	.copy_view = false,
	.reject_unknown = false,
	.fast = false,
};

/// Full feature set with wide 5-halfword table support enabled.
inline constexpr feature_set all_features = default_features | feature_set{ .table = table_format::WIDE };

namespace detail {

inline constexpr uint16_t max_allowed_depth = 65534;

/// Normalizes implied and redundant fields so equivalent feature sets produce one key.
[[nodiscard]] constexpr feature_set canonical_features( feature_set f ) noexcept
{
	if ( f.fixed64 )
		f.int64 = true;
	if ( f.unsigned_enum32 )
		f.signed_varint = true;
	if ( f.map || f.pointer )
		f.submessage = true;
	if ( !f.has_repeated() )
		f.array_repeated = false;
	if ( !f.has_repeated() && !f.owned_bytes )
		f.span_sequence = false;
	if ( !f.has_repeated() && !f.owned_string && !f.owned_bytes )
		f.count_16 = false;
	if ( !f.view_string && !f.view_bytes )
		f.copy_view = false;
	if ( !f.submessage )
		f.max_depth = 0;
	if ( f.oneof && f.table == table_format::SHORT )
		f.table = table_format::COMPACT;
	return f;
}

/// Packs `f` into a `uint64_t` bitfield without canonicalization (also used to build feature masks).
[[nodiscard]] constexpr uint64_t pack_features_raw( feature_set f ) noexcept
{
	uint64_t key = 0;
	key |= uint64_t{ f.optional } << 0;
	key |= uint64_t{ f.oneof } << 1;
	key |= uint64_t{ f.submessage } << 2;
	key |= uint64_t{ f.pointer } << 3;
	key |= uint64_t{ f.repeated_scalar } << 4;
	key |= uint64_t{ f.repeated_compound } << 5;
	key |= uint64_t{ f.span_sequence } << 6;
	key |= uint64_t{ f.array_repeated } << 7;
	key |= uint64_t{ f.map } << 8;
	key |= uint64_t{ f.count_16 } << 9;
	key |= uint64_t{ f.view_string } << 10;
	key |= uint64_t{ f.view_bytes } << 11;
	key |= uint64_t{ f.owned_string } << 12;
	key |= uint64_t{ f.owned_bytes } << 13;
	key |= uint64_t{ f.fixed_bytes } << 14;
	key |= uint64_t{ f.copy_view } << 15;
	key |= uint64_t{ f.int64 } << 16;
	key |= uint64_t{ f.signed_varint } << 17;
	key |= uint64_t{ f.zigzag } << 18;
	key |= uint64_t{ f.fixed32 } << 19;
	key |= uint64_t{ f.fixed64 } << 20;
	key |= uint64_t{ f.narrow_int } << 21;
	key |= uint64_t{ f.bool_scalar } << 22;
	key |= uint64_t{ f.unsigned_enum32 } << 23;
	key |= uint64_t{ static_cast<uint8_t>( f.table ) } << 24;
	key |= uint64_t{ f.multi_byte_tags } << 26;
	key |= uint64_t{ f.reject_unknown } << 27;
	key |= uint64_t{ f.fast } << 28;
	key |= uint64_t{ f.max_depth } << 32;
	return key;
}

/// Packs a feature set into a compact `uint64_t` NTTP key after canonicalization.
[[nodiscard]] constexpr uint64_t pack_features( feature_set raw ) noexcept
{
	return pack_features_raw( canonical_features( raw ) );
}

/// Unpacks a packed key back into a named `feature_set` for `if constexpr` dispatch.
[[nodiscard]] constexpr feature_set unpack_features( uint64_t key ) noexcept
{
	return {
		.optional = ( ( key >> 0 ) & 1u ) != 0,
		.oneof = ( ( key >> 1 ) & 1u ) != 0,
		.submessage = ( ( key >> 2 ) & 1u ) != 0,
		.pointer = ( ( key >> 3 ) & 1u ) != 0,
		.repeated_scalar = ( ( key >> 4 ) & 1u ) != 0,
		.repeated_compound = ( ( key >> 5 ) & 1u ) != 0,
		.span_sequence = ( ( key >> 6 ) & 1u ) != 0,
		.array_repeated = ( ( key >> 7 ) & 1u ) != 0,
		.map = ( ( key >> 8 ) & 1u ) != 0,
		.count_16 = ( ( key >> 9 ) & 1u ) != 0,
		.view_string = ( ( key >> 10 ) & 1u ) != 0,
		.view_bytes = ( ( key >> 11 ) & 1u ) != 0,
		.owned_string = ( ( key >> 12 ) & 1u ) != 0,
		.owned_bytes = ( ( key >> 13 ) & 1u ) != 0,
		.fixed_bytes = ( ( key >> 14 ) & 1u ) != 0,
		.int64 = ( ( key >> 16 ) & 1u ) != 0,
		.signed_varint = ( ( key >> 17 ) & 1u ) != 0,
		.zigzag = ( ( key >> 18 ) & 1u ) != 0,
		.fixed32 = ( ( key >> 19 ) & 1u ) != 0,
		.fixed64 = ( ( key >> 20 ) & 1u ) != 0,
		.narrow_int = ( ( key >> 21 ) & 1u ) != 0,
		.bool_scalar = ( ( key >> 22 ) & 1u ) != 0,
		.unsigned_enum32 = ( ( key >> 23 ) & 1u ) != 0,
		.table = static_cast<table_format>( ( key >> 24 ) & 3u ),
		.multi_byte_tags = ( ( key >> 26 ) & 1u ) != 0,
		.max_depth = static_cast<uint16_t>( ( key >> 32 ) & 0xFFFFu ),
		.copy_view = ( ( key >> 15 ) & 1u ) != 0,
		.reject_unknown = ( ( key >> 27 ) & 1u ) != 0,
		.fast = ( ( key >> 28 ) & 1u ) != 0,
	};
}

/// Bits of a packed key that affect `basic_writer`.
inline constexpr uint64_t writer_feature_mask = pack_features_raw( {
  .int64 = true,
  .signed_varint = true,
  .multi_byte_tags = true,
  .max_depth = 0xFFFFu,
  .fast = true,
} );

/// Bits of a packed key that affect `basic_reader`.
inline constexpr uint64_t reader_feature_mask = pack_features_raw( {
  .max_depth = 0xFFFFu,
  .fast = true,
} );

inline constexpr uint64_t default_feature_key = pack_features( default_features );
inline constexpr uint64_t default_writer_key = default_feature_key & writer_feature_mask;
inline constexpr uint64_t default_reader_key = default_feature_key & reader_feature_mask;

static_assert( unpack_features( pack_features( feature_set{} ) ) == feature_set{} );
static_assert( unpack_features( pack_features( default_features ) ) == default_features );
static_assert( unpack_features( pack_features( all_features ) ) == all_features );
static_assert( unpack_features( pack_features( feature_set{ .submessage = true, .max_depth = max_allowed_depth } ) )
                 .max_depth == max_allowed_depth );

} // namespace detail

} // namespace pb
