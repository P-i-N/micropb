#pragma once

#include <algorithm>
#include <array>
#include <stddef.h>
#include <string_view>

#include "./base.hpp"

namespace pb {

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

} // namespace pb
