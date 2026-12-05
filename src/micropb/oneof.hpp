#pragma once

#include <memory>
#include <stddef.h>
#include <type_traits>
#include <utility>

#include "./base.hpp"

namespace pb {

namespace detail {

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

} // namespace detail

} // namespace pb
