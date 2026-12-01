#include <array>
#include <cstring>
#include <optional>
#include <span>
#include <stddef.h>
#include <stdint.h>
#include <string_view>
#include <type_traits>

#include <micropb/types.hpp>

using namespace pb;

namespace {

constexpr bool test_repeated()
{
	repeated<int, 2> r;
	if ( !r.push_back( 1 ) || !r.push_back( 2 ) || r.push_back( 3 ) )
		return false;
	if ( r.size() != 2 || r[1] != 2 || r.data()[0] != 1 || r.span().size() != 2 )
		return false;

	const repeated<int, 4> same{ { 1, 2 } };
	if ( !( r == same ) )
		return false;

	r.clear();
	return r.empty() && !( r == same );
}

constexpr bool test_bytes()
{
	bytes<4> b;
	if ( !b.empty() || b.capacity() != 4 || !b.push_back( 0x10 ) || !b.push_back( 0x20 ) )
		return false;

	const bytes<8> from_c{ { 0x10, 0x20 } };
	const bytes<4> from_array( std::array<uint8_t, 2>{ 0x10, 0x20 } );
	if ( b != from_c || b != from_array || b != std::span<const uint8_t>( from_array ) )
		return false;

	const std::array<uint8_t, 5> too_long{ 1, 2, 3, 4, 5 };
	if ( b.assign( too_long ) || b.size() != 2 )
		return false;

	const std::array<uint8_t, 3> three{ 7, 8, 9 };
	if ( !b.assign( three ) || b.size() != 3 || b[2] != 9 )
		return false;

	b.clear();
	return b.empty();
}

constexpr bool test_string()
{
	string<8> s;
	if ( !s.empty() || s.capacity() != 8 || s.c_str()[0] != '\0' || s != "" )
		return false;

	const string<8> lit = "ambient";
	const string<16> wider = "ambient";
	if ( lit.size() != 7 || lit.length() != 7 || lit != wider || lit != "ambient" || "ambient" != lit ||
	     lit.c_str()[7] != '\0' )
		return false;

	char padded[8] = "hi";
	const string<8> from_buf( padded );
	if ( from_buf.size() != 2 || from_buf != "hi" || from_buf.c_str()[2] != '\0' )
		return false;

	if ( s.assign( "012345678" ) || !s.empty() )
		return false;
	if ( !s.assign( "sensor" ) || !s.push_back( '1' ) || !s.push_back( '2' ) || s.push_back( '3' ) )
		return false;
	if ( s != "sensor12" || s.c_str()[8] != '\0' )
		return false;

	const pb::optional<string<8>> opt = "ok";
	const pb::oneof<bool, string<8>> var = "ok";
	if ( !opt || *opt != "ok" || !pb::holds_alternative<string<8>>( var ) || *pb::get_if<string<8>>( &var ) != "ok" )
		return false;

	const string<0> zero = "";
	s.clear();
	return s.empty() && s.c_str()[0] == '\0' && zero.empty() && zero.c_str()[0] == '\0';
}

constexpr bool test_optional()
{
	optional<int32_t> a;
	if ( a.has_value() || static_cast<bool>( a ) || a != std::nullopt || std::nullopt != a || a.value_or( 9 ) != 9 )
		return false;

	optional<int32_t> b = std::nullopt;
	if ( b != a || b.has_value() )
		return false;

	a = 42;
	if ( !a.has_value() || !a || *a != 42 || a.value() != 42 || a != 42 || 42 != a || a == std::nullopt ||
	     a.value_or( 9 ) != 42 || a == b )
		return false;

	b = a;
	if ( b != a || *b != 42 )
		return false;

	a = std::nullopt;
	if ( a.has_value() || a == 42 || a == b )
		return false;

	optional<string<8>> text( std::in_place, "hi" );
	if ( !text || text->size() != 2 || *text != "hi" )
		return false;
	text.emplace( "ok" );
	if ( *text != "ok" )
		return false;

	// Heterogeneous optional comparison (both disengaged and engaged) and rvalue accessors.
	const optional<string<8>> short_empty;
	const optional<string<16>> wide_empty;
	const optional<string<16>> wide_ok = "ok";
	if ( short_empty != wide_empty || text != wide_ok || wide_ok != text || short_empty == wide_ok )
		return false;
	if ( optional<int32_t>( 7 ).value() != 7 || optional<int32_t>( 7 ).value_or( 9 ) != 7 ||
	     optional<int32_t>{}.value_or( 9 ) != 9 )
		return false;

	text.reset();
	return !text.has_value() && text == std::nullopt;
}

constexpr bool test_optional_std_conversion()
{
	auto take_std = []( std::optional<int32_t> v ) { return v; };
	auto take_pb = []( optional<int32_t> v ) { return v; };

	// Disengaged <-> std::optional
	const std::optional<int32_t> std_empty = std::nullopt;
	optional<int32_t> pb_from_empty = std_empty;
	std::optional<int32_t> std_from_empty = pb_from_empty;
	if ( pb_from_empty.has_value() || std_from_empty.has_value() || !( pb_from_empty == std_empty ) ||
	     !( std_empty == pb_from_empty ) || pb_from_empty != std_empty || std_empty != pb_from_empty )
		return false;

	// Engaged lvalue & rvalue <-> std::optional
	std::optional<int32_t> std_val = 42;
	optional<int32_t> pb_val = std_val;
	optional<int32_t> pb_moved = std::optional<int32_t>( 99 );
	std::optional<int32_t> std_from_pb = pb_val;
	std::optional<int32_t> std_from_moved = optional<int32_t>( 77 );
	if ( !pb_val || *pb_val != 42 || pb_val != std_val || std_val != pb_val || pb_val == std_empty )
		return false;
	if ( !pb_moved || *pb_moved != 99 || !std_from_pb || *std_from_pb != 42 || !std_from_moved || *std_from_moved != 77 )
		return false;
	if ( take_std( pb_val ) != 42 || take_std( optional<int32_t>{} ).has_value() || take_pb( std_val ) != 42 ||
	     take_pb( std_empty ).has_value() )
		return false;

	// Assignment in both directions across state transitions
	pb_from_empty = std_val;
	if ( !pb_from_empty || *pb_from_empty != 42 )
		return false;
	pb_from_empty = std::optional<int32_t>( 55 );
	if ( !pb_from_empty || *pb_from_empty != 55 )
		return false;
	pb_from_empty = std_empty;
	if ( pb_from_empty.has_value() )
		return false;
	pb_val = std::optional<int32_t>( std::nullopt );
	if ( pb_val.has_value() )
		return false;

	std_from_empty = pb_moved;
	if ( !std_from_empty || *std_from_empty != 99 )
		return false;
	std_from_empty = optional<int32_t>{};
	if ( std_from_empty.has_value() )
		return false;

	// `bool` must not go through explicit `operator bool()` on direct or copy init from `std::optional<bool>`.
	std::optional<bool> sb_empty = std::nullopt;
	std::optional<bool> sb_false = false;
	std::optional<bool> sb_true = true;
	optional<bool> pb_b_empty_direct( sb_empty );
	optional<bool> pb_b_empty_copy = sb_empty;
	optional<bool> pb_b_false( sb_false );
	optional<bool> pb_b_true = sb_true;
	std::optional<bool> sb_round_empty = pb_b_empty_copy;
	std::optional<bool> sb_round_false = pb_b_false;
	std::optional<bool> sb_round_true = pb_b_true;
	if ( pb_b_empty_direct.has_value() || pb_b_empty_copy.has_value() || !pb_b_false || *pb_b_false != false ||
	     !pb_b_true || *pb_b_true != true )
		return false;
	if ( sb_round_empty.has_value() || !sb_round_false || *sb_round_false != false || !sb_round_true ||
	     *sb_round_true != true )
		return false;

	// Struct/container value type (`pb::string<8>`).
	const std::optional<string<8>> std_str( "hi" );
	const optional<string<8>> pb_str = std_str;
	const std::optional<string<8>> std_str_back = pb_str;
	const optional<const int32_t> pb_const = 12;
	return pb_str == std_str && std_str == pb_str && std_str_back == "hi" && pb_const == 12;
}

constexpr bool test_oneof()
{
	oneof<uint32_t, string<8>> v;
	if ( v.has_value() || v.index() != 0 || v.get_if<uint32_t>() != nullptr )
		return false;

	v = uint32_t{ 42 };
	if ( !v.has_value() || v.index() != 1 || !v.holds<uint32_t>() || !v.holds<1>() || *v.get_if<uint32_t>() != 42 )
		return false;

	v.emplace<string<8>>( "hi" );
	if ( v.index() != 2 || !holds_alternative<string<8>>( v ) || *get_if<2>( &v ) != "hi" )
		return false;

	const oneof<uint32_t, string<8>> same( std::in_place_index<2>, "hi" );
	if ( !( v == same ) )
		return false;

	oneof<int32_t, int32_t> dup( std::in_place_index<2>, -7 );
	if ( dup.index() != 2 || *dup.get_if<2>() != -7 || dup.get_if<1>() != nullptr )
		return false;

	v.reset();
	return !v.has_value() && v.index() == 0 && !( v == same );
}

struct move_only_item
{
	int32_t v = 0;
	constexpr move_only_item() = default;
	constexpr explicit move_only_item( int32_t x ) : v( x ) {}
	constexpr move_only_item( move_only_item&& ) = default;
	constexpr move_only_item& operator=( move_only_item&& ) = default;
	move_only_item( const move_only_item& ) = delete;
	move_only_item& operator=( const move_only_item& ) = delete;
};

template <size_t N>
struct tagged_val
{
	int32_t v = 0;
};

constexpr bool test_match()
{
	// Distinct scalar alternatives (no cross-scalar collision, order-independent, Arm int vs int32_t).
	auto eval_scalar = []( const oneof<int32_t, uint32_t, float, bool>& v ) {
		return pb::match(
		  v,
		  []( float f ) -> int32_t { return static_cast<int32_t>( f * 10.0f ); },
		  []( std::monostate ) -> int32_t { return -1; },
		  []( int x ) -> int32_t { return x + 100; },
		  []( bool b ) -> int32_t { return b ? 1 : 0; },
		  []( uint32_t u ) -> int32_t { return static_cast<int32_t>( u + 200 ); } );
	};

	oneof<int32_t, uint32_t, float, bool> sc;
	if ( eval_scalar( sc ) != -1 )
		return false;
	sc = int32_t{ 5 };
	if ( eval_scalar( sc ) != 105 )
		return false;
	sc = uint32_t{ 7 };
	if ( eval_scalar( sc ) != 207 )
		return false;
	sc = 2.5f;
	if ( eval_scalar( sc ) != 25 )
		return false;
	sc = true;
	if ( eval_scalar( sc ) != 1 )
		return false;

	// `.options` view and narrow-integer conversions on plain handlers.
	auto eval_opts = []( const oneof<uint8_t, int16_t, string<8>, bytes<4>>& v ) {
		return pb::match(
		  v,
		  []( uint32_t u ) -> size_t { return u; },
		  []( int32_t s ) -> size_t { return static_cast<size_t>( s + 50 ); },
		  []( std::string_view sv ) -> size_t { return sv.size(); },
		  []( std::span<const uint8_t> sp ) -> size_t { return sp.size() * 10; },
		  []( std::monostate ) -> size_t { return 999; } );
	};

	oneof<uint8_t, int16_t, string<8>, bytes<4>> opts;
	if ( eval_opts( opts ) != 999 )
		return false;
	opts = uint8_t{ 12 };
	if ( eval_opts( opts ) != 12 )
		return false;
	opts = int16_t{ -10 };
	if ( eval_opts( opts ) != 40 )
		return false;
	opts = string<8>( "hello" );
	if ( eval_opts( opts ) != 5 )
		return false;
	opts = bytes<4>{ { 1, 2, 3 } };
	if ( eval_opts( opts ) != 30 )
		return false;

	const oneof<std::array<uint8_t, 3>, bool> fixed_b( std::array<uint8_t, 3>{ 4, 5, 6 } );
	const size_t fixed_len = pb::match(
	  fixed_b,
	  []( std::span<const uint8_t> sp ) { return sp.size(); },
	  []( bool ) -> size_t { return 0; },
	  []( std::monostate ) -> size_t { return 0; } );
	if ( fixed_len != 3 )
		return false;

	// Duplicate alternative types disambiguated with `pb::oneof_tag<I>`, plus `void` return and mutation.
	oneof<string<8>, string<8>, string<8>> log( std::in_place_index<2>, "info" );
	int tag_hit = 0;
	pb::match(
	  log,
	  [&]( oneof_tag<1>, std::string_view s ) { tag_hit = static_cast<int>( s.size() ); },
	  [&]( oneof_tag<2>, string<8>& s ) {
		  static_cast<void>( s.push_back( '!' ) );
		  tag_hit = 20 + static_cast<int>( s.size() );
	  },
	  [&]( oneof_tag<3>, std::string_view ) { tag_hit = 30; },
	  [&]( std::monostate ) { tag_hit = -1; } );
	if ( tag_hit != 25 || *log.get_if<2>() != "info!" )
		return false;

	// Reference return and rvalue move-only dispatch.
	const oneof<int32_t, int32_t> pair_ints( std::in_place_index<1>, 77 );
	constexpr int32_t fallback = 0;
	const int32_t& ref = pb::match(
	  pair_ints,
	  []( oneof_tag<1>, const int32_t& a ) -> const int32_t& { return a; },
	  []( oneof_tag<2>, const int32_t& b ) -> const int32_t& { return b; },
	  [&]( std::monostate ) -> const int32_t& { return fallback; } );
	if ( &ref != pair_ints.get_if<1>() || ref != 77 )
		return false;

	oneof<move_only_item, int32_t> mo( std::in_place_index<1>, 88 );
	const int32_t moved = pb::match(
	  std::move( mo ),
	  []( move_only_item m ) { return m.v; },
	  []( int32_t x ) { return x; },
	  []( std::monostate ) { return 0; } );
	if ( moved != 88 )
		return false;

	// More than 8 states (`0..10`) to exercise multi-block switch dispatch.
	using wide10 = oneof<tagged_val<1>,
	                     tagged_val<2>,
	                     tagged_val<3>,
	                     tagged_val<4>,
	                     tagged_val<5>,
	                     tagged_val<6>,
	                     tagged_val<7>,
	                     tagged_val<8>,
	                     tagged_val<9>,
	                     tagged_val<10>>;
	auto eval_wide = []( const wide10& w ) {
		return pb::match(
		  w,
		  []( std::monostate ) { return 0; },
		  []( const tagged_val<1>& x ) { return x.v; },
		  []( const tagged_val<2>& x ) { return x.v; },
		  []( const tagged_val<3>& x ) { return x.v; },
		  []( const tagged_val<4>& x ) { return x.v; },
		  []( const tagged_val<5>& x ) { return x.v; },
		  []( const tagged_val<6>& x ) { return x.v; },
		  []( const tagged_val<7>& x ) { return x.v; },
		  []( const tagged_val<8>& x ) { return x.v; },
		  []( const tagged_val<9>& x ) { return x.v; },
		  []( const tagged_val<10>& x ) { return x.v; } );
	};

	wide10 w;
	if ( eval_wide( w ) != 0 )
		return false;
	w = tagged_val<8>{ 80 };
	if ( eval_wide( w ) != 80 )
		return false;
	w = tagged_val<10>{ 100 };
	return eval_wide( w ) == 100;
}

constexpr bool test_arena_empty()
{
	std::array<uint8_t, 16> storage{};
	arena a{ std::span<uint8_t>( storage ) };
	if ( a.used() != 0 || a.capacity() != 16 || !a.used_span().empty() || a.remaining_span().size() != 16 ||
	     a.remaining_span().data() != storage.data() )
		return false;
	a.clear();
	return a.used() == 0 && a.used_span().empty() && a.remaining_span().size() == 16;
}

bool test_arena_allocate()
{
	alignas( 8 ) std::array<uint8_t, 64> storage{};
	arena a{ std::span<uint8_t>( storage ) };
	if ( a.allocate( 3, 1 ) == nullptr || a.used() != 3 || a.used_span().size() != 3 ||
	     a.used_span().data() != storage.data() || a.remaining_span().size() != 61 ||
	     a.remaining_span().data() != storage.data() + 3 )
		return false;
	void* p = a.allocate( 8, 8 );
	if ( p == nullptr || reinterpret_cast<uintptr_t>( p ) % 8 != 0 )
		return false;
	return a.used() >= 3 + 8 && a.used() <= 3 + 7 + 8 && a.used_span().size() == a.used() &&
	       a.remaining_span().size() == storage.size() - a.used();
}

bool test_arena_odd_start()
{
	alignas( 8 ) std::array<uint8_t, 65> storage{};
	arena a{ std::span<uint8_t>( storage ).subspan( 1 ) };
	void* p = a.allocate( 8, 8 );
	if ( p == nullptr || reinterpret_cast<uintptr_t>( p ) % 8 != 0 )
		return false;
	const auto address = reinterpret_cast<uintptr_t>( p );
	const auto first = reinterpret_cast<uintptr_t>( storage.data() );
	return address >= first + 1 && address + 8 <= first + storage.size();
}

bool test_arena_full()
{
	std::array<uint8_t, 16> storage{};
	arena a{ std::span<uint8_t>( storage ) };
	if ( a.allocate( 16, 1 ) == nullptr )
		return false;
	if ( a.allocate( 1, 1 ) != nullptr || a.used() != 16 || a.used_span().size() != 16 || !a.remaining_span().empty() )
		return false;
	a.clear();
	return a.used_span().empty() && a.remaining_span().size() == 16 && a.allocate( 16, 1 ) != nullptr;
}

bool test_arena_overflow()
{
	alignas( 8 ) std::array<uint8_t, 64> storage{};
	arena a{ std::span<uint8_t>( storage ) };
	if ( a.allocate( SIZE_MAX, 1 ) != nullptr || a.used() != 0 )
		return false;
	if ( a.allocate( 1, 1 ) == nullptr )
		return false;
	return a.allocate( SIZE_MAX - 2, 8 ) == nullptr && a.used() == 1;
}

constexpr bool test_map()
{
	map<string<8>, int32_t, 2> m;
	if ( !m.empty() || m.full() || m.size() != 0 || m.capacity() != 2 )
		return false;
	if ( !m.insert_or_assign( "a", 1 ) || !m.insert_or_assign( "b", 2 ) )
		return false;
	if ( !m.full() || m.size() != 2 || !m.contains( "a" ) || m.contains( "c" ) )
		return false;
	if ( m.insert_or_assign( "c", 3 ) )
		return false;
	// Updating an existing key works even when full.
	if ( !m.insert_or_assign( "a", 10 ) )
		return false;
	const int32_t* va = m.find( "a" );
	if ( va == nullptr || *va != 10 )
		return false;
	if ( !m.erase( "a" ) || m.erase( "a" ) || m.size() != 1 || m.contains( "a" ) )
		return false;
	if ( !m.insert_or_assign( "c", 30 ) )
		return false;

	// Order-independent equality and array construction with duplicate keys.
	const map<string<8>, int32_t, 4> same{ { { "c", 30 }, { "b", 1 }, { "b", 2 } } };
	if ( !( m == same ) )
		return false;

	m.clear();
	return m.empty() && m.size() == 0;
}

////////////////////////////////////////////////////////////////////////////////

static_assert( test_repeated() );
static_assert( test_bytes() );
static_assert( test_string() );
static_assert( test_optional() );
static_assert( test_optional_std_conversion() );
static_assert( test_oneof() );
static_assert( test_match() );
static_assert( test_map() );
static_assert( test_arena_empty() );

constexpr repeated<int32_t, 4> constexpr_repeated{};
constexpr repeated<int32_t, 4> constexpr_repeated_partial{ { 1, 2 } };
constexpr bytes<8> constexpr_bytes{};
constexpr bytes<8> constexpr_bytes_partial{ { 0x10, 0x20 } };
constexpr string<8> constexpr_string{};
constexpr optional<int32_t> constexpr_optional{};
constexpr oneof<int32_t, float> constexpr_oneof{};
constexpr oneof<int32_t, float> constexpr_oneof_copy = constexpr_oneof;
constexpr map<int32_t, int32_t, 4> constexpr_map{};
static_assert( constexpr_repeated.empty() && constexpr_repeated_partial.size() == 2 && constexpr_bytes.empty() &&
               constexpr_bytes_partial.size() == 2 && constexpr_string.empty() && !constexpr_optional.has_value() &&
               !constexpr_oneof_copy.has_value() && constexpr_map.empty() );
static_assert( std::is_trivially_copyable_v<optional<int32_t>> && std::is_trivially_destructible_v<optional<int32_t>> );
static_assert( std::is_trivially_copyable_v<optional<string<8>>> &&
               std::is_trivially_destructible_v<optional<string<8>>> );
static_assert( sizeof( optional<uint32_t> ) == 8 );
static_assert( std::is_trivially_copyable_v<oneof<int32_t, string<8>>> &&
               std::is_trivially_destructible_v<oneof<int32_t, string<8>>> );
static_assert( std::is_trivially_copyable_v<repeated<int, 4>> && std::is_trivially_destructible_v<repeated<int, 4>> );
static_assert( std::is_trivially_copyable_v<kv_pair<int32_t, int32_t>> &&
               std::is_trivially_destructible_v<kv_pair<int32_t, int32_t>> );
static_assert( std::is_trivially_copyable_v<map<int32_t, int32_t, 4>> &&
               std::is_trivially_destructible_v<map<int32_t, int32_t, 4>> );
static_assert( std::is_trivially_copyable_v<bytes<8>> && std::is_trivially_destructible_v<bytes<8>> );
static_assert( std::is_trivially_copyable_v<string<8>> && std::is_trivially_destructible_v<string<8>> );
static_assert( !std::is_constructible_v<string<4>, const char ( & )[6]> );
static_assert( !std::is_constructible_v<bytes<4>, const uint8_t ( & )[5]> );
static_assert( sizeof( error ) == 1 );
static_assert( sizeof( bytes<16> ) == 17 );
static_assert( sizeof( bytes<300> ) == 302 );
static_assert( sizeof( string<15> ) == 17 );
static_assert( sizeof( string<300> ) == 304 );
static_assert( sizeof( repeated<uint8_t, 8> ) == 9 );

} // namespace

int main()
{
	pb::string<8> runtime_empty;
	const bool ok = runtime_empty.c_str()[0] == '\0' && std::strlen( runtime_empty.c_str() ) == 0 && test_repeated() &&
	                test_bytes() && test_string() && test_optional() && test_optional_std_conversion() && test_oneof() &&
	                test_match() && test_arena_empty() && test_arena_allocate() && test_arena_odd_start() &&
	                test_arena_full() && test_arena_overflow();
	return ok ? 0 : 1;
}
