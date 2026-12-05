#pragma once

#include <concepts>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

#include "./base.hpp"

namespace pb {

namespace detail {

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

} // namespace detail

////////////////////////////////////////////////////////////////////////////////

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

} // namespace pb
