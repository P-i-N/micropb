#pragma once

#include <algorithm>
#include <array>
#include <span>
#include <stddef.h>
#include <stdint.h>

#include "./base.hpp"

namespace pb {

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

} // namespace pb
