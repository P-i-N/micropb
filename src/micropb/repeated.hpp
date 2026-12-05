#pragma once

#include <algorithm>
#include <array>
#include <span>
#include <stddef.h>
#include <type_traits>

#include "./base.hpp"

namespace pb {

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

} // namespace pb
