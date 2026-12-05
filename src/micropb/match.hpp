#pragma once

#include <array>
#include <concepts>
#include <span>
#include <stddef.h>
#include <stdint.h>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include "./base.hpp"
#include "./bytes.hpp"
#include "./oneof.hpp"
#include "./string.hpp"

namespace pb {

namespace detail {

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

////////////////////////////////////////////////////////////////////////////////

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

} // namespace pb
