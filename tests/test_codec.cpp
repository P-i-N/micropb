#include <array>
#include <cstring>
#include <optional>
#include <span>
#include <stddef.h>
#include <stdint.h>
#include <string_view>

#include <micropb/codec.hpp>

namespace {

namespace d = pb::detail;
using K = pb::field_kind;

struct plain
{
	uint8_t a;
	uint32_t b;
	double c;
};

struct nothing
{};

struct holder
{
	uint32_t id;
	plain child;
	pb::optional<float> maybe;
	pb::repeated<float, 4> floats;
	pb::repeated<uint8_t, 16> blob;
	std::array<uint8_t, 6> mac;
	std::span<const int32_t> view;
	std::string_view name;
	nothing none;
	pb::oneof<plain, float> choice;
};

enum class small : uint8_t
{
	ZERO
};
enum class level : int32_t
{
	ZERO
};

} // namespace

template <>
struct pb::fields_of<plain> : pb::field_list<plain,
                                             pb::field_at<decltype( plain::a ), 1, offsetof( plain, a )>,
                                             pb::field_at<decltype( plain::b ), 2, offsetof( plain, b )>,
                                             pb::field_at<decltype( plain::c ), 3, offsetof( plain, c )>>
{};

template <>
struct pb::fields_of<nothing> : pb::field_list<nothing>
{};

template <>
struct pb::fields_of<holder> : pb::field_list<holder,
                                              pb::field_at<decltype( holder::id ), 1, offsetof( holder, id )>,
                                              pb::field_at<decltype( holder::child ), 5, offsetof( holder, child )>,
                                              pb::field_at<decltype( holder::maybe ), 6, offsetof( holder, maybe )>,
                                              pb::field_at<decltype( holder::floats ), 7, offsetof( holder, floats )>,
                                              pb::field_at<decltype( holder::blob ), 8, offsetof( holder, blob )>,
                                              pb::field_at<decltype( holder::mac ), 9, offsetof( holder, mac )>,
                                              pb::field_at<decltype( holder::view ), 10, offsetof( holder, view )>,
                                              pb::field_at<decltype( holder::name ), 11, offsetof( holder, name )>,
                                              pb::field_at<decltype( holder::none ), 12, offsetof( holder, none )>,
                                              pb::field_at<decltype( holder::choice ), 13, offsetof( holder, choice ), 1>,
                                              pb::field_at<decltype( holder::choice ), 14, offsetof( holder, choice ), 2>>
{};

namespace {

using plain_table = d::field_table<d::field_list_of<plain>>;
using holder_table = d::field_table<d::field_list_of<holder>>;
using full_engine = d::engine<d::pack_features( pb::all_features )>;
constexpr const d::value_desc& p = d::value_descriptor<plain>::value;
constexpr const d::value_desc& h = d::value_descriptor<holder>::value;

template <typename Table>
consteval d::field_entry entry_at( size_t index )
{
	size_t pos = 0;
	uint32_t prev = 0;
	d::field_entry entry{};
	for ( size_t i = 0; i <= index; ++i )
	{
		entry = full_engine::decode_entry( Table::value.words.data(), pos, prev );
		prev = entry.number;
	}
	return entry;
}

template <typename Table>
consteval d::value_desc type_at( size_t index )
{
	const d::value_desc* const* subs = nullptr;
	if constexpr ( Table::layout.subs_n > 0 )
		subs = Table::value.subs.data();
	return full_engine::resolve_type( subs, entry_at<Table>( index ) );
}

////////////////////////////////////////////////////////////////////////////////

// `plain`: three inline scalars at offsets 0, 4, 8, numbers 1, 2, 3, zero compound pointers, 3 halfwords (6 B).
static_assert( p.kind == K::MESSAGE && p.scalar == 0 && p.words == 3 && sizeof( plain_table::value ) == 6 );
static_assert( entry_at<plain_table>( 0 ).offset == 0 && entry_at<plain_table>( 1 ).offset == 4 &&
               entry_at<plain_table>( 2 ).offset == 8 );
static_assert( entry_at<plain_table>( 2 ).number == 3 && type_at<plain_table>( 2 ).kind == K::SCALAR &&
               entry_at<plain_table>( 0 ).alternative == 0 );
static_assert( type_at<plain_table>( 1 ).scalar == d::scalar_code_of<uint32_t>() );

// `holder`: 9 1-halfword entries + 2 2-halfword oneof entries = 13 halfwords, and 8 deduplicated compound pointers.
static_assert( h.kind == K::MESSAGE && h.scalar == 8 && h.words == 13 );
static_assert( entry_at<holder_table>( 1 ).number == 5 && entry_at<holder_table>( 8 ).number == 12 &&
               entry_at<holder_table>( 10 ).number == 14 );
static_assert( type_at<holder_table>( 1 ).kind == K::MESSAGE && type_at<holder_table>( 1 ).table == p.table );
static_assert( type_at<holder_table>( 2 ).kind == K::OPTIONAL &&
               type_at<holder_table>( 2 ).inner == &d::value_descriptor<float>::value );
static_assert( type_at<holder_table>( 3 ).kind == K::REPEATED &&
               type_at<holder_table>( 3 ).sequence->storage == d::sequence_storage::REPEATED_8 &&
               type_at<holder_table>( 3 ).sequence->capacity == 4 &&
               type_at<holder_table>( 3 ).sequence->element_size == 4 &&
               type_at<holder_table>( 3 ).sequence->element == &d::value_descriptor<float>::value );
static_assert( type_at<holder_table>( 4 ).kind == K::BYTES && type_at<holder_table>( 4 ).sequence->capacity == 16 );
static_assert( type_at<holder_table>( 5 ).kind == K::FIXED_BYTES && type_at<holder_table>( 5 ).size == 6 );
static_assert( type_at<holder_table>( 6 ).kind == K::REPEATED &&
               type_at<holder_table>( 6 ).sequence->storage == d::sequence_storage::ACCESSOR &&
               type_at<holder_table>( 6 ).sequence->element == &d::value_descriptor<int32_t>::value );
static_assert( type_at<holder_table>( 7 ).kind == K::STRING );
static_assert( type_at<holder_table>( 8 ).kind == K::MESSAGE && type_at<holder_table>( 8 ).words == 0 );
static_assert( entry_at<holder_table>( 9 ).alternative == 1 && entry_at<holder_table>( 10 ).alternative == 2 &&
               entry_at<holder_table>( 9 ).offset == entry_at<holder_table>( 10 ).offset &&
               entry_at<holder_table>( 9 ).sub_idx == 0 && entry_at<holder_table>( 10 ).sub_idx == 0 &&
               type_at<holder_table>( 9 ).kind == K::ONEOF &&
               type_at<holder_table>( 9 ).oneof[0] == &d::value_descriptor<plain>::value &&
               type_at<holder_table>( 9 ).oneof[1] == &d::value_descriptor<float>::value );

static_assert( d::value_descriptor<std::span<const uint8_t>>::value.kind == K::BYTES &&
               d::value_descriptor<std::span<const uint8_t>>::value.sequence == nullptr );
static_assert( d::value_descriptor<std::array<float, 3>>::value.sequence->storage == d::sequence_storage::ARRAY &&
               d::value_descriptor<std::array<float, 3>>::value.sequence->capacity == 3 );

static_assert( d::scalar_code_of<bool>() == ( 0 | d::scalar_bool ) );
static_assert( d::scalar_code_of<int8_t>() == ( 0 | d::scalar_signed ) );
static_assert( d::scalar_code_of<uint16_t>() == 1 && d::scalar_code_of<uint64_t>() == 3 );
static_assert( d::scalar_code_of<int32_t, pb::int_encoding::ZIGZAG>() == ( 2 | d::scalar_signed | d::scalar_zigzag ) );
static_assert( d::scalar_code_of<float>() == ( 2 | d::scalar_fixed ) &&
               d::value_descriptor<int64_t, pb::int_encoding::FIXED>::value.scalar == ( 3 | d::scalar_fixed ) );
static_assert( d::scalar_code_of<small>() == 0 );
static_assert( d::scalar_code_of<level>() == ( 2 | d::scalar_signed ) );

static_assert( sizeof( d::value_desc ) <= 2 * sizeof( void* ) );

////////////////////////////////////////////////////////////////////////////////

bool test_optional_accessor()
{
	using opt = pb::optional<plain>;
	const d::value_desc& desc = d::value_descriptor<opt>::value;
	opt value;
	if ( desc.kind != K::OPTIONAL || desc.words != sizeof( plain ) || desc.inner != &d::value_descriptor<plain>::value ||
	     *static_cast<const bool*>( d::member_at( &value, desc.words ) ) )
		return false;

	value.emplace().b = 7;
	if ( !*static_cast<const bool*>( d::member_at( &value, desc.words ) ) || value->b != 7 )
		return false;

	std::memset( static_cast<void*>( &value ), 0, sizeof value );
	return !value.has_value() && !*static_cast<const bool*>( d::member_at( &value, desc.words ) );
}

bool test_variant_accessor()
{
	using choice = pb::oneof<plain, float>;
	const d::value_desc& desc = d::value_descriptor<choice>::value;
	choice value;
	if ( d::oneof_index( desc, &value ) != 0 )
		return false;

	value.emplace<plain>().b = 7;
	if ( d::oneof_index( desc, &value ) != 1 || pb::get_if<plain>( &value )->b != 7 )
		return false;

	d::set_oneof_index( desc, &value, 0 );
	return !value.has_value() && value.index() == 0;
}

bool test_sequence_accessor()
{
	constexpr std::array<int32_t, 3> items{ 1, 2, 3 };
	std::span<const int32_t> view( items );
	const d::sequence_desc& view_desc = *d::value_descriptor<std::span<const int32_t>>::value.sequence;
	const d::span_desc& span = *view_desc.span;
	const d::sequence_view a = span.access( &view );
	if ( a.count != 3 || a.data != items.data() )
		return false;

	if ( view_desc.element_size != 4 || view_desc.storage != d::sequence_storage::ACCESSOR )
		return false;

	// Only a `std::span<const T>` has a binder: `decode` sets it to a block in the arena.
	std::array<int32_t, 2> block{ 5, 6 };
	span.bind( &view, block.data(), 2 );
	return view.data() == block.data() && view.size() == 2 && span.element_align == alignof( int32_t ) &&
	       span.construct == &d::construct_item<int32_t> &&
	       d::value_descriptor<pb::repeated<float, 4>>::value.sequence->span == nullptr &&
	       d::value_descriptor<std::array<float, 2>>::value.sequence->span == nullptr;
}

/// A span with more items than the capacity of its block fails closed: the count takes no block
/// (`ARENA_FULL`), and the fill adds no item (`TRUNCATED`).
bool test_block_bound()
{
	// A block with the capacity 1 and 2 items: a span that `decode` did not bind.
	alignas( size_t ) std::array<unsigned char, sizeof( size_t ) + 2 * sizeof( int32_t )> block{};
	const size_t capacity = 1;
	std::memcpy( block.data(), &capacity, sizeof capacity );
	const auto* first = reinterpret_cast<const int32_t*>( block.data() + sizeof( size_t ) );
	std::span<const int32_t> view( first, 2 );

	const d::sequence_desc& desc = *d::value_descriptor<std::span<const int32_t>>::value.sequence;
	std::array<uint8_t, 64> storage{};
	pb::arena memory( storage );
	constexpr std::array<uint8_t, 1> value{ 0x05 };
	const pb::field_key key{ 1, pb::wire_type::VARINT };

	full_engine::decode_context record{ full_engine::reader_t( value ), &memory, &full_engine::reserve };
	full_engine::decode_repeated( record, key, desc, &view );
	full_engine::decode_context element{ full_engine::reader_t( value ), &memory, &full_engine::reserve };
	full_engine::decode_element( element, key.type, desc, &view );
	return record.in.failed() && record.in.status().error() == pb::error::ARENA_FULL && element.in.failed() &&
	       element.in.status().error() == pb::error::TRUNCATED && memory.used() == 0 && view.data() == first &&
	       view.size() == 2;
}

////////////////////////////////////////////////////////////////////////////////

enum class mode : uint8_t
{
	OFF,
	ON,
	MAX = 200
};
enum class grade : int32_t
{
	LOW = -5,
	ZERO = 0,
	HIGH = 5
};

struct inner
{
	int32_t x;
	std::string_view label;
	int64_t z;
};

struct pose
{
	pb::repeated<float, 3> pos;
	pb::repeated<float, 4> rot;
};

struct ping
{
	uint32_t seq;
};

using choice = pb::oneof<pose, ping, uint32_t>;

/// One member of each kind, with the storage types that `decode` accepts.
struct all
{
	bool flag;
	int8_t i8;
	int16_t i16;
	int32_t i32;
	int64_t i64;
	uint8_t u8;
	uint16_t u16;
	uint32_t u32;
	uint64_t u64;
	int32_t s32;
	int64_t s64;
	uint32_t fx32;
	uint64_t fx64;
	int32_t sfx32;
	int64_t sfx64;
	float f;
	double d;
	mode m;
	grade g;
	std::string_view name;
	std::span<const uint8_t> view;
	std::array<uint8_t, 6> mac;
	pb::repeated<uint8_t, 16> blob;
	inner child;
	pb::optional<int32_t> maybe;
	pb::optional<inner> maybe_child;
	pb::repeated<int32_t, 8> ints;
	pb::repeated<int32_t, 4> zz;
	pb::repeated<double, 2> ds;
	pb::repeated<inner, 3> items;
	pb::repeated<std::string_view, 3> names;
	choice payload;
	int16_t tail;
};

/// The same message, with the storage types that only `encode` accepts in the
/// place of the sequences of scalars.
struct all_views
{
	bool flag;
	int8_t i8;
	int16_t i16;
	int32_t i32;
	int64_t i64;
	uint8_t u8;
	uint16_t u16;
	uint32_t u32;
	uint64_t u64;
	int32_t s32;
	int64_t s64;
	uint32_t fx32;
	uint64_t fx64;
	int32_t sfx32;
	int64_t sfx64;
	float f;
	double d;
	mode m;
	grade g;
	std::string_view name;
	std::span<const uint8_t> view;
	std::array<uint8_t, 6> mac;
	pb::repeated<uint8_t, 16> blob;
	inner child;
	pb::optional<int32_t> maybe;
	pb::optional<inner> maybe_child;
	std::span<const int32_t> ints;
	std::span<const int32_t> zz;
	std::array<double, 2> ds;
	pb::repeated<inner, 3> items;
	pb::repeated<std::string_view, 3> names;
	choice payload;
	int16_t tail;
};

} // namespace

template <>
struct pb::fields_of<inner>
  : pb::field_list<inner,
                   pb::field_at<decltype( inner::x ), 1, offsetof( inner, x )>,
                   pb::field_at<decltype( inner::label ), 2, offsetof( inner, label )>,
                   pb::field_at<decltype( inner::z ), 3, offsetof( inner, z ), 0, pb::int_encoding::ZIGZAG>>
{};

template <>
struct pb::fields_of<pose> : pb::field_list<pose,
                                            pb::field_at<decltype( pose::pos ), 1, offsetof( pose, pos )>,
                                            pb::field_at<decltype( pose::rot ), 2, offsetof( pose, rot )>>
{};

template <>
struct pb::fields_of<ping> : pb::field_list<ping, pb::field_at<decltype( ping::seq ), 1, offsetof( ping, seq )>>
{};

template <>
struct pb::fields_of<all>
  : pb::field_list<all,
                   pb::field_at<decltype( all::flag ), 1, offsetof( all, flag )>,
                   pb::field_at<decltype( all::i8 ), 2, offsetof( all, i8 )>,
                   pb::field_at<decltype( all::i16 ), 3, offsetof( all, i16 )>,
                   pb::field_at<decltype( all::i32 ), 4, offsetof( all, i32 )>,
                   pb::field_at<decltype( all::i64 ), 5, offsetof( all, i64 )>,
                   pb::field_at<decltype( all::u8 ), 6, offsetof( all, u8 )>,
                   pb::field_at<decltype( all::u16 ), 7, offsetof( all, u16 )>,
                   pb::field_at<decltype( all::u32 ), 8, offsetof( all, u32 )>,
                   pb::field_at<decltype( all::u64 ), 9, offsetof( all, u64 )>,
                   pb::field_at<decltype( all::s32 ), 10, offsetof( all, s32 ), 0, pb::int_encoding::ZIGZAG>,
                   pb::field_at<decltype( all::s64 ), 11, offsetof( all, s64 ), 0, pb::int_encoding::ZIGZAG>,
                   pb::field_at<decltype( all::fx32 ), 12, offsetof( all, fx32 ), 0, pb::int_encoding::FIXED>,
                   pb::field_at<decltype( all::fx64 ), 13, offsetof( all, fx64 ), 0, pb::int_encoding::FIXED>,
                   pb::field_at<decltype( all::sfx32 ), 14, offsetof( all, sfx32 ), 0, pb::int_encoding::FIXED>,
                   pb::field_at<decltype( all::sfx64 ), 15, offsetof( all, sfx64 ), 0, pb::int_encoding::FIXED>,
                   pb::field_at<decltype( all::f ), 16, offsetof( all, f )>,
                   pb::field_at<decltype( all::d ), 17, offsetof( all, d )>,
                   pb::field_at<decltype( all::m ), 18, offsetof( all, m )>,
                   pb::field_at<decltype( all::g ), 19, offsetof( all, g )>,
                   pb::field_at<decltype( all::name ), 20, offsetof( all, name )>,
                   pb::field_at<decltype( all::view ), 21, offsetof( all, view )>,
                   pb::field_at<decltype( all::mac ), 22, offsetof( all, mac )>,
                   pb::field_at<decltype( all::blob ), 23, offsetof( all, blob )>,
                   pb::field_at<decltype( all::child ), 24, offsetof( all, child )>,
                   pb::field_at<decltype( all::maybe ), 25, offsetof( all, maybe )>,
                   pb::field_at<decltype( all::maybe_child ), 26, offsetof( all, maybe_child )>,
                   pb::field_at<decltype( all::ints ), 27, offsetof( all, ints )>,
                   pb::field_at<decltype( all::zz ), 28, offsetof( all, zz ), 0, pb::int_encoding::ZIGZAG>,
                   pb::field_at<decltype( all::ds ), 29, offsetof( all, ds )>,
                   pb::field_at<decltype( all::items ), 30, offsetof( all, items )>,
                   pb::field_at<decltype( all::names ), 31, offsetof( all, names )>,
                   pb::field_at<decltype( all::payload ), 60, offsetof( all, payload ), 1>,
                   pb::field_at<decltype( all::payload ), 61, offsetof( all, payload ), 2>,
                   pb::field_at<decltype( all::payload ), 62, offsetof( all, payload ), 3>,
                   pb::field_at<decltype( all::tail ), 100, offsetof( all, tail )>>
{};

template <>
struct pb::fields_of<all_views>
  : pb::field_list<all_views,
                   pb::field_at<decltype( all_views::flag ), 1, offsetof( all_views, flag )>,
                   pb::field_at<decltype( all_views::i8 ), 2, offsetof( all_views, i8 )>,
                   pb::field_at<decltype( all_views::i16 ), 3, offsetof( all_views, i16 )>,
                   pb::field_at<decltype( all_views::i32 ), 4, offsetof( all_views, i32 )>,
                   pb::field_at<decltype( all_views::i64 ), 5, offsetof( all_views, i64 )>,
                   pb::field_at<decltype( all_views::u8 ), 6, offsetof( all_views, u8 )>,
                   pb::field_at<decltype( all_views::u16 ), 7, offsetof( all_views, u16 )>,
                   pb::field_at<decltype( all_views::u32 ), 8, offsetof( all_views, u32 )>,
                   pb::field_at<decltype( all_views::u64 ), 9, offsetof( all_views, u64 )>,
                   pb::field_at<decltype( all_views::s32 ), 10, offsetof( all_views, s32 ), 0, pb::int_encoding::ZIGZAG>,
                   pb::field_at<decltype( all_views::s64 ), 11, offsetof( all_views, s64 ), 0, pb::int_encoding::ZIGZAG>,
                   pb::field_at<decltype( all_views::fx32 ), 12, offsetof( all_views, fx32 ), 0, pb::int_encoding::FIXED>,
                   pb::field_at<decltype( all_views::fx64 ), 13, offsetof( all_views, fx64 ), 0, pb::int_encoding::FIXED>,
                   pb::field_at<decltype( all_views::sfx32 ), 14, offsetof( all_views, sfx32 ), 0, pb::int_encoding::FIXED>,
                   pb::field_at<decltype( all_views::sfx64 ), 15, offsetof( all_views, sfx64 ), 0, pb::int_encoding::FIXED>,
                   pb::field_at<decltype( all_views::f ), 16, offsetof( all_views, f )>,
                   pb::field_at<decltype( all_views::d ), 17, offsetof( all_views, d )>,
                   pb::field_at<decltype( all_views::m ), 18, offsetof( all_views, m )>,
                   pb::field_at<decltype( all_views::g ), 19, offsetof( all_views, g )>,
                   pb::field_at<decltype( all_views::name ), 20, offsetof( all_views, name )>,
                   pb::field_at<decltype( all_views::view ), 21, offsetof( all_views, view )>,
                   pb::field_at<decltype( all_views::mac ), 22, offsetof( all_views, mac )>,
                   pb::field_at<decltype( all_views::blob ), 23, offsetof( all_views, blob )>,
                   pb::field_at<decltype( all_views::child ), 24, offsetof( all_views, child )>,
                   pb::field_at<decltype( all_views::maybe ), 25, offsetof( all_views, maybe )>,
                   pb::field_at<decltype( all_views::maybe_child ), 26, offsetof( all_views, maybe_child )>,
                   pb::field_at<decltype( all_views::ints ), 27, offsetof( all_views, ints )>,
                   pb::field_at<decltype( all_views::zz ), 28, offsetof( all_views, zz ), 0, pb::int_encoding::ZIGZAG>,
                   pb::field_at<decltype( all_views::ds ), 29, offsetof( all_views, ds )>,
                   pb::field_at<decltype( all_views::items ), 30, offsetof( all_views, items )>,
                   pb::field_at<decltype( all_views::names ), 31, offsetof( all_views, names )>,
                   pb::field_at<decltype( all_views::payload ), 60, offsetof( all_views, payload ), 1>,
                   pb::field_at<decltype( all_views::payload ), 61, offsetof( all_views, payload ), 2>,
                   pb::field_at<decltype( all_views::payload ), 62, offsetof( all_views, payload ), 3>,
                   pb::field_at<decltype( all_views::tail ), 100, offsetof( all_views, tail )>>
{};

namespace {

constexpr std::array<uint8_t, 3> raw{ 9, 8, 7 };
constexpr std::array<int32_t, 3> int_values{ 1, -1, 100000 };
constexpr std::array<int32_t, 2> zz_values{ -1, 2 };

template <typename R, typename V>
void append_all( R& sequence, const V& values )
{
	for ( const auto& value : values )
		static_cast<void>( sequence.push_back( value ) );
}

/// Sets the members that `all` and `all_views` have in the same form.
template <typename T>
void fill_common( T& v )
{
	v.flag = true;
	v.i8 = -100;
	v.i16 = -3;
	v.i32 = -2;
	v.i64 = -3;
	v.u8 = 200;
	v.u16 = 65535;
	v.u32 = 300;
	v.u64 = ~uint64_t{ 0 };
	v.s32 = -4;
	v.s64 = int64_t{ 1 } << 40;
	v.fx32 = 7;
	v.fx64 = uint64_t{ 1 } << 40;
	v.sfx32 = -8;
	v.sfx64 = -9;
	v.f = -0.0f;
	v.d = 2.5;
	v.m = mode::MAX;
	v.g = grade::LOW;
	v.name = "hello";
	v.view = raw;
	v.mac = { 1, 2, 3, 4, 5, 6 };
	append_all( v.blob, std::array<uint8_t, 4>{ 1, 2, 3, 4 } );
	v.child = { 5, "c", -6 };
	v.maybe = 0;
	v.maybe_child = inner{};
	append_all( v.items, std::array<inner, 3>{ inner{ 1, "a", 2 }, inner{}, inner{ 3, "", -4 } } );
	append_all( v.names, std::array<std::string_view, 2>{ "x", "" } );
	v.tail = -7;
}

using buffer = std::array<uint8_t, 512>;

/// `encode`, `decode` and `encode` again give the same bytes, and `encoded_size` agrees.
bool round_trips( const all& value )
{
	buffer first{};
	const auto size = pb::encode( value, first );
	if ( !size || pb::encoded_size( value ) != *size )
		return false;

	all back{};
	const auto used = pb::decode( std::span<const uint8_t>( first ).first( *size ), back );
	if ( !used || *used != *size )
		return false;

	buffer second{};
	const auto again = pb::encode( back, second );
	return again && *again == *size && pb::encoded_size( back ) == *size && first == second;
}

template <typename A, typename B>
bool same_bytes( const A& a, const B& b )
{
	buffer first{};
	buffer second{};
	const auto size_a = pb::encode( a, first );
	const auto size_b = pb::encode( b, second );
	return size_a && size_b && *size_a == *size_b && first == second;
}

bool test_all_kinds()
{
	const all empty{};
	// A nested message (key 2, length 1) and a fixed-length bytes field (key 2, length 1, 6 bytes) are
	// always on the wire.
	if ( !round_trips( empty ) || pb::encoded_size( empty ) != 12 )
		return false;

	all value{};
	fill_common( value );
	append_all( value.ints, int_values );
	append_all( value.zz, zz_values );
	append_all( value.ds, std::array<double, 2>{ 1.0, -2.0 } );

	all_views views{};
	fill_common( views );
	views.ints = int_values;
	views.zz = zz_values;
	views.ds = { 1.0, -2.0 };

	pose where{};
	append_all( where.pos, std::array<float, 3>{ 1, 2, 3 } );
	append_all( where.rot, std::array<float, 4>{ 0, 0, 0, 1 } );

	const choice payloads[]{ choice{}, where, ping{ 0 }, uint32_t{ 0 } };
	for ( const choice& payload : payloads )
	{
		value.payload = payload;
		views.payload = payload;
		if ( !round_trips( value ) || !same_bytes( value, views ) )
			return false;
	}
	return true;
}

} // namespace

namespace {

template <size_t I>
struct alt_tag
{
	uint32_t v;
};

template <typename Seq>
struct wide_variant_msg;

template <size_t... I>
struct wide_variant_msg<std::index_sequence<I...>>
{
	using variant_t = pb::oneof<alt_tag<I>...>;
	variant_t first;
	pb::oneof<int32_t, double> second;
	pb::repeated<uint8_t, 4100> pad;
	uint32_t far_scalar;
	uint32_t max_tag_scalar;
};

using wide_msg = wide_variant_msg<std::make_index_sequence<33>>;

} // namespace

template <size_t I>
struct pb::fields_of<alt_tag<I>> : pb::field_list<alt_tag<I>, pb::field_at<decltype( alt_tag<I>::v ), 1, 0>>
{};

template <size_t... I>
pb::field_list<
  wide_msg,
  pb::field_at<decltype( wide_msg::first ), static_cast<uint32_t>( I + 1 ), offsetof( wide_msg, first ), I + 1>...,
  pb::field_at<decltype( wide_msg::second ), 100, offsetof( wide_msg, second ), 1>,
  pb::field_at<decltype( wide_msg::second ), 101, offsetof( wide_msg, second ), 2>,
  pb::field_at<decltype( wide_msg::pad ), 200, offsetof( wide_msg, pad )>,
  pb::field_at<decltype( wide_msg::far_scalar ), 4096, offsetof( wide_msg, far_scalar )>,
  pb::field_at<decltype( wide_msg::max_tag_scalar ),
               pb::detail::max_field_number,
               offsetof( wide_msg, max_tag_scalar )>>
make_wide_list( std::index_sequence<I...> );

template <>
struct pb::fields_of<wide_msg> : decltype( make_wide_list( std::make_index_sequence<33>{} ) )
{};

namespace {

/// Exercises 5-halfword field entries: alternative 33 (> 32), a second `pb::oneof`
/// (`sub_idx == 1`), member offsets > 4095, and field numbers 4096 and 2^29 - 1.
bool test_wide_entries()
{
	using wt = d::field_table<d::field_list_of<wide_msg>>;
	static_assert( wt::entry_count == 38 && wt::layout.words_n == 32 * 2 + 1 + 5 * 5 + 1 );

	wide_msg tx{};
	tx.first.emplace<33>( alt_tag<32>{ 42 } );
	tx.second = 3.5;
	tx.far_scalar = 777;
	tx.max_tag_scalar = 999;

	std::array<uint8_t, 128> wire{};
	const auto n = pb::codec<pb::all_features>::encode( tx, wire );
	if ( !n || pb::codec<pb::all_features>::encoded_size( tx ) != *n )
		return false;

	wide_msg rx{};
	rx.first.emplace<1>( alt_tag<0>{ 9 } );
	rx.second = int32_t{ 5 };
	if ( !pb::codec<pb::all_features>::decode( std::span<const uint8_t>( wire ).first( *n ), rx ) )
		return false;

	const auto* a33 = pb::get_if<33>( &rx.first );
	const auto* s2 = pb::get_if<double>( &rx.second );
	return a33 != nullptr && a33->v == 42 && s2 != nullptr && *s2 == 3.5 && rx.far_scalar == 777 &&
	       rx.max_tag_scalar == 999 && rx.pad.empty();
}

struct encoded_compounds
{
	pb::optional<int32_t> opt_zz;
	pb::optional<uint32_t> opt_fx;
	pb::oneof<int32_t, uint32_t> oneof_enc;
};

} // namespace

template <>
struct pb::fields_of<encoded_compounds>
  : pb::field_list<
      encoded_compounds,
      pb::field_at<decltype( encoded_compounds::opt_zz ), 1, offsetof( encoded_compounds, opt_zz ), 0, pb::int_encoding::ZIGZAG>,
      pb::field_at<decltype( encoded_compounds::opt_fx ), 2, offsetof( encoded_compounds, opt_fx ), 0, pb::int_encoding::FIXED>,
      pb::field_at<decltype( encoded_compounds::oneof_enc ), 3, offsetof( encoded_compounds, oneof_enc ), 1, pb::int_encoding::ZIGZAG>,
      pb::field_at<decltype( encoded_compounds::oneof_enc ), 4, offsetof( encoded_compounds, oneof_enc ), 2, pb::int_encoding::FIXED>>
{};

namespace {

/// `pb::int_encoding` works on `pb::optional` values and `pb::oneof` alternatives.
bool test_encoded_compounds()
{
	// field 1 (varint zigzag -1 -> 0x01): 0x08 0x01
	// field 2 (fixed32 0x04030201):       0x15 0x01 0x02 0x03 0x04
	// field 3 (varint zigzag -2 -> 0x03): 0x18 0x03
	constexpr auto expected_a = std::to_array<uint8_t>( { 0x08, 0x01, 0x15, 0x01, 0x02, 0x03, 0x04, 0x18, 0x03 } );
	encoded_compounds tx_a{ .opt_zz = -1, .opt_fx = 0x04030201u, .oneof_enc = int32_t{ -2 } };
	std::array<uint8_t, 16> out_a{};
	const auto n_a = pb::encode( tx_a, out_a );
	if ( !n_a || *n_a != expected_a.size() || !std::equal( expected_a.begin(), expected_a.end(), out_a.begin() ) )
		return false;

	encoded_compounds rx_a{};
	if ( !pb::decode( expected_a, rx_a ) || rx_a.opt_zz != -1 || rx_a.opt_fx != 0x04030201u ||
	     !pb::holds_alternative<int32_t>( rx_a.oneof_enc ) || *pb::get_if<int32_t>( &rx_a.oneof_enc ) != -2 )
		return false;

	// field 4 (fixed32 0x89ABCDEF): 0x25 0xEF 0xCD 0xAB 0x89
	constexpr auto expected_b = std::to_array<uint8_t>( { 0x25, 0xEF, 0xCD, 0xAB, 0x89 } );
	encoded_compounds tx_b{ .opt_zz = std::nullopt, .opt_fx = std::nullopt, .oneof_enc = uint32_t{ 0x89ABCDEFu } };
	std::array<uint8_t, 16> out_b{};
	const auto n_b = pb::encode( tx_b, out_b );
	if ( !n_b || *n_b != expected_b.size() || !std::equal( expected_b.begin(), expected_b.end(), out_b.begin() ) )
		return false;

	if ( !pb::decode( expected_b, rx_a ) || rx_a.opt_zz.has_value() || rx_a.opt_fx.has_value() ||
	     !pb::holds_alternative<uint32_t>( rx_a.oneof_enc ) ||
	     *pb::get_if<uint32_t>( &rx_a.oneof_enc ) != 0x89ABCDEFu )
		return false;
	return true;
}

struct map_sub
{
	int32_t x = 0;

	[[nodiscard]] constexpr bool operator==( const map_sub& ) const = default;
};

struct map_holder
{
	pb::map<pb::string<8>, int32_t, 2> s2i = {};
	pb::map<int32_t, uint32_t, 4, pb::int_encoding::ZIGZAG, pb::int_encoding::FIXED> zz = {};
	pb::map<uint32_t, map_sub, 4> subs = {};
};

struct map_span_holder
{
	std::span<const pb::kv_pair<std::string_view, int32_t>> s2i = {};
};

} // namespace

template <>
struct pb::fields_of<map_sub> : pb::field_list<map_sub, pb::field_at<decltype( map_sub::x ), 1, offsetof( map_sub, x )>>
{};

template <>
struct pb::fields_of<map_holder>
  : pb::field_list<map_holder,
                   pb::field_at<decltype( map_holder::s2i ), 1, offsetof( map_holder, s2i )>,
                   pb::field_at<decltype( map_holder::zz ), 2, offsetof( map_holder, zz )>,
                   pb::field_at<decltype( map_holder::subs ), 3, offsetof( map_holder, subs )>>
{};

template <>
struct pb::fields_of<map_span_holder>
  : pb::field_list<map_span_holder, pb::field_at<decltype( map_span_holder::s2i ), 1, offsetof( map_span_holder, s2i )>>
{};

namespace {

/// `pb::map` and `std::span<const pb::kv_pair<...>>` wire bytes match `protoc --encode`.
bool test_maps()
{
	// `protoc --encode` bytes for:
	//   s2i { key: "a" value: 1 } s2i { key: "" value: 0 }
	//   zz { key: -1 value: 42 }
	//   subs { key: 7 value { x: 9 } } subs { key: 8 value {} }
	constexpr auto expected = std::to_array<uint8_t>( {
	  0x0a, 0x05, 0x0a, 0x01, 0x61, 0x10, 0x01, // s2i["a"] = 1
	  0x0a, 0x04, 0x0a, 0x00, 0x10, 0x00,       // s2i[""] = 0
	  0x12, 0x07, 0x08, 0x01, 0x15, 0x2a, 0x00, 0x00, 0x00, // zz[-1] = 42
	  0x1a, 0x06, 0x08, 0x07, 0x12, 0x02, 0x08, 0x09,       // subs[7] = {9}
	  0x1a, 0x04, 0x08, 0x08, 0x12, 0x00,                   // subs[8] = {}
	} );

	map_holder tx{
		.s2i = { { { "a", 1 }, { "", 0 } } },
		.zz = { { { -1, 42u } } },
		.subs = { { { 7u, map_sub{ 9 } }, { 8u, map_sub{ 0 } } } },
	};
	std::array<uint8_t, 64> out{};
	const auto n = pb::encode( tx, out );
	if ( !n || *n != expected.size() || !std::equal( expected.begin(), expected.end(), out.begin() ) )
		return false;

	map_holder rx{};
	if ( !pb::decode( expected, rx ) )
		return false;
	if ( !( rx.s2i == tx.s2i ) || !( rx.zz == tx.zz ) || !( rx.subs == tx.subs ) )
		return false;

	// Duplicate keys on the wire overwrite in-place, even when capacity (2) is full.
	constexpr auto dup_wire = std::to_array<uint8_t>( {
	  0x0a, 0x05, 0x0a, 0x01, 0x61, 0x10, 0x01, // "a" -> 1
	  0x0a, 0x05, 0x0a, 0x01, 0x62, 0x10, 0x02, // "b" -> 2
	  0x0a, 0x05, 0x0a, 0x01, 0x61, 0x10, 0x09, // "a" -> 9 (overwrites)
	} );
	if ( !pb::decode( dup_wire, rx ) )
		return false;
	if ( rx.s2i.size() != 2 || !rx.zz.empty() || !rx.subs.empty() )
		return false;
	const int32_t* va = rx.s2i.find( "a" );
	const int32_t* vb = rx.s2i.find( "b" );
	if ( va == nullptr || *va != 9 || vb == nullptr || *vb != 2 )
		return false;

	// A third distinct key exceeds capacity 2.
	constexpr auto over_wire = std::to_array<uint8_t>( {
	  0x0a, 0x05, 0x0a, 0x01, 0x61, 0x10, 0x01,
	  0x0a, 0x05, 0x0a, 0x01, 0x62, 0x10, 0x02,
	  0x0a, 0x05, 0x0a, 0x01, 0x63, 0x10, 0x03,
	} );
	const auto over = pb::decode( over_wire, rx );
	if ( over.has_value() || over.error() != pb::error::CAPACITY_EXCEEDED )
		return false;

	// Unbounded `std::span<const pb::kv_pair<...>>` round-trips via scratch memory.
	constexpr std::array<pb::kv_pair<std::string_view, int32_t>, 2> pairs{
		pb::kv_pair<std::string_view, int32_t>{ "a", 1 },
		pb::kv_pair<std::string_view, int32_t>{ "", 0 },
	};
	const map_span_holder span_tx{ .s2i = pairs };
	const auto sn = pb::encode( span_tx, out );
	if ( !sn || *sn != 13 || !std::equal( expected.begin(), expected.begin() + 13, out.begin() ) )
		return false;

	uint8_t scratch[128]{};
	map_span_holder span_rx{};
	if ( !pb::decode( std::span( out ).first( *sn ), span_rx, scratch ) )
		return false;
	return span_rx.s2i.size() == 2 && span_rx.s2i[0].key == "a" && span_rx.s2i[0].value == 1 &&
	       span_rx.s2i[1].key.empty() && span_rx.s2i[1].value == 0;
}

struct many_compounds
{
	pb::optional<alt_tag<0>> f0;
	pb::optional<alt_tag<1>> f1;
	pb::optional<alt_tag<2>> f2;
	pb::optional<alt_tag<3>> f3;
	pb::optional<alt_tag<4>> f4;
	pb::optional<alt_tag<5>> f5;
	pb::optional<alt_tag<6>> f6;
	pb::optional<alt_tag<7>> f7;
	pb::optional<alt_tag<8>> f8;
	pb::optional<alt_tag<9>> f9;
	pb::optional<alt_tag<10>> f10;
	pb::optional<alt_tag<11>> f11;
	pb::optional<alt_tag<12>> f12;
	pb::optional<alt_tag<13>> f13;
	pb::optional<alt_tag<14>> f14;
	pb::optional<alt_tag<15>> f15;
	pb::optional<alt_tag<16>> f16;
	pb::optional<alt_tag<17>> f17;
	pb::optional<alt_tag<18>> f18;
	pb::optional<alt_tag<19>> f19;
	pb::optional<alt_tag<20>> f20;
	pb::optional<alt_tag<21>> f21;
	pb::optional<alt_tag<22>> f22;
	pb::optional<alt_tag<23>> f23;
	pb::optional<alt_tag<24>> f24;
	pb::optional<alt_tag<25>> f25;
	pb::optional<alt_tag<26>> f26;
	pb::optional<alt_tag<27>> f27;
	pb::optional<alt_tag<28>> f28;
	pb::optional<alt_tag<29>> f29;
	pb::optional<alt_tag<30>> f30;
	pb::optional<alt_tag<31>> f31;
	pb::optional<alt_tag<32>> f32;
	pb::optional<alt_tag<33>> f33;
	pb::optional<alt_tag<34>> f34;
	pb::optional<alt_tag<35>> f35;
	pb::optional<alt_tag<36>> f36;
	pb::optional<alt_tag<37>> f37;
	pb::optional<alt_tag<38>> f38;
	pb::optional<alt_tag<39>> f39;
	pb::optional<alt_tag<40>> f40;
	pb::optional<alt_tag<41>> f41;
	pb::optional<alt_tag<42>> f42;
	pb::optional<alt_tag<43>> f43;
	pb::optional<alt_tag<44>> f44;
	pb::optional<alt_tag<45>> f45;
	pb::optional<alt_tag<46>> f46;
	pb::optional<alt_tag<47>> f47;
	pb::optional<alt_tag<48>> f48;
	pb::optional<alt_tag<49>> f49;
	pb::optional<alt_tag<50>> f50;
	pb::optional<alt_tag<51>> f51;
	pb::optional<alt_tag<52>> f52;
	pb::optional<alt_tag<53>> f53;
	pb::optional<alt_tag<54>> f54;
	pb::optional<alt_tag<55>> f55;
	pb::optional<alt_tag<56>> f56;
	pb::optional<alt_tag<57>> f57;
	pb::optional<alt_tag<58>> f58;
	pb::optional<alt_tag<59>> f59;
	pb::optional<alt_tag<60>> f60;
	pb::optional<alt_tag<61>> f61;
	pb::optional<alt_tag<62>> f62;
	pb::optional<alt_tag<63>> f63;
	pb::optional<alt_tag<64>> f64;
	pb::optional<alt_tag<65>> f65;
	pb::optional<alt_tag<66>> f66;
	pb::optional<alt_tag<67>> f67;
	pb::optional<alt_tag<68>> f68;
	pb::optional<alt_tag<69>> f69;
	pb::optional<alt_tag<70>> f70;
	pb::optional<alt_tag<71>> f71;
	pb::optional<alt_tag<72>> f72;
	pb::optional<alt_tag<73>> f73;
};

} // namespace

template <>
struct pb::fields_of<many_compounds>
  : pb::field_list<many_compounds,
                   pb::field_at<decltype( many_compounds::f0 ), 1, offsetof( many_compounds, f0 )>,
                   pb::field_at<decltype( many_compounds::f1 ), 2, offsetof( many_compounds, f1 )>,
                   pb::field_at<decltype( many_compounds::f2 ), 3, offsetof( many_compounds, f2 )>,
                   pb::field_at<decltype( many_compounds::f3 ), 4, offsetof( many_compounds, f3 )>,
                   pb::field_at<decltype( many_compounds::f4 ), 5, offsetof( many_compounds, f4 )>,
                   pb::field_at<decltype( many_compounds::f5 ), 6, offsetof( many_compounds, f5 )>,
                   pb::field_at<decltype( many_compounds::f6 ), 7, offsetof( many_compounds, f6 )>,
                   pb::field_at<decltype( many_compounds::f7 ), 8, offsetof( many_compounds, f7 )>,
                   pb::field_at<decltype( many_compounds::f8 ), 9, offsetof( many_compounds, f8 )>,
                   pb::field_at<decltype( many_compounds::f9 ), 10, offsetof( many_compounds, f9 )>,
                   pb::field_at<decltype( many_compounds::f10 ), 11, offsetof( many_compounds, f10 )>,
                   pb::field_at<decltype( many_compounds::f11 ), 12, offsetof( many_compounds, f11 )>,
                   pb::field_at<decltype( many_compounds::f12 ), 13, offsetof( many_compounds, f12 )>,
                   pb::field_at<decltype( many_compounds::f13 ), 14, offsetof( many_compounds, f13 )>,
                   pb::field_at<decltype( many_compounds::f14 ), 15, offsetof( many_compounds, f14 )>,
                   pb::field_at<decltype( many_compounds::f15 ), 16, offsetof( many_compounds, f15 )>,
                   pb::field_at<decltype( many_compounds::f16 ), 17, offsetof( many_compounds, f16 )>,
                   pb::field_at<decltype( many_compounds::f17 ), 18, offsetof( many_compounds, f17 )>,
                   pb::field_at<decltype( many_compounds::f18 ), 19, offsetof( many_compounds, f18 )>,
                   pb::field_at<decltype( many_compounds::f19 ), 20, offsetof( many_compounds, f19 )>,
                   pb::field_at<decltype( many_compounds::f20 ), 21, offsetof( many_compounds, f20 )>,
                   pb::field_at<decltype( many_compounds::f21 ), 22, offsetof( many_compounds, f21 )>,
                   pb::field_at<decltype( many_compounds::f22 ), 23, offsetof( many_compounds, f22 )>,
                   pb::field_at<decltype( many_compounds::f23 ), 24, offsetof( many_compounds, f23 )>,
                   pb::field_at<decltype( many_compounds::f24 ), 25, offsetof( many_compounds, f24 )>,
                   pb::field_at<decltype( many_compounds::f25 ), 26, offsetof( many_compounds, f25 )>,
                   pb::field_at<decltype( many_compounds::f26 ), 27, offsetof( many_compounds, f26 )>,
                   pb::field_at<decltype( many_compounds::f27 ), 28, offsetof( many_compounds, f27 )>,
                   pb::field_at<decltype( many_compounds::f28 ), 29, offsetof( many_compounds, f28 )>,
                   pb::field_at<decltype( many_compounds::f29 ), 30, offsetof( many_compounds, f29 )>,
                   pb::field_at<decltype( many_compounds::f30 ), 31, offsetof( many_compounds, f30 )>,
                   pb::field_at<decltype( many_compounds::f31 ), 32, offsetof( many_compounds, f31 )>,
                   pb::field_at<decltype( many_compounds::f32 ), 33, offsetof( many_compounds, f32 )>,
                   pb::field_at<decltype( many_compounds::f33 ), 34, offsetof( many_compounds, f33 )>,
                   pb::field_at<decltype( many_compounds::f34 ), 35, offsetof( many_compounds, f34 )>,
                   pb::field_at<decltype( many_compounds::f35 ), 36, offsetof( many_compounds, f35 )>,
                   pb::field_at<decltype( many_compounds::f36 ), 37, offsetof( many_compounds, f36 )>,
                   pb::field_at<decltype( many_compounds::f37 ), 38, offsetof( many_compounds, f37 )>,
                   pb::field_at<decltype( many_compounds::f38 ), 39, offsetof( many_compounds, f38 )>,
                   pb::field_at<decltype( many_compounds::f39 ), 40, offsetof( many_compounds, f39 )>,
                   pb::field_at<decltype( many_compounds::f40 ), 41, offsetof( many_compounds, f40 )>,
                   pb::field_at<decltype( many_compounds::f41 ), 42, offsetof( many_compounds, f41 )>,
                   pb::field_at<decltype( many_compounds::f42 ), 43, offsetof( many_compounds, f42 )>,
                   pb::field_at<decltype( many_compounds::f43 ), 44, offsetof( many_compounds, f43 )>,
                   pb::field_at<decltype( many_compounds::f44 ), 45, offsetof( many_compounds, f44 )>,
                   pb::field_at<decltype( many_compounds::f45 ), 46, offsetof( many_compounds, f45 )>,
                   pb::field_at<decltype( many_compounds::f46 ), 47, offsetof( many_compounds, f46 )>,
                   pb::field_at<decltype( many_compounds::f47 ), 48, offsetof( many_compounds, f47 )>,
                   pb::field_at<decltype( many_compounds::f48 ), 49, offsetof( many_compounds, f48 )>,
                   pb::field_at<decltype( many_compounds::f49 ), 50, offsetof( many_compounds, f49 )>,
                   pb::field_at<decltype( many_compounds::f50 ), 51, offsetof( many_compounds, f50 )>,
                   pb::field_at<decltype( many_compounds::f51 ), 52, offsetof( many_compounds, f51 )>,
                   pb::field_at<decltype( many_compounds::f52 ), 53, offsetof( many_compounds, f52 )>,
                   pb::field_at<decltype( many_compounds::f53 ), 54, offsetof( many_compounds, f53 )>,
                   pb::field_at<decltype( many_compounds::f54 ), 55, offsetof( many_compounds, f54 )>,
                   pb::field_at<decltype( many_compounds::f55 ), 56, offsetof( many_compounds, f55 )>,
                   pb::field_at<decltype( many_compounds::f56 ), 57, offsetof( many_compounds, f56 )>,
                   pb::field_at<decltype( many_compounds::f57 ), 58, offsetof( many_compounds, f57 )>,
                   pb::field_at<decltype( many_compounds::f58 ), 59, offsetof( many_compounds, f58 )>,
                   pb::field_at<decltype( many_compounds::f59 ), 60, offsetof( many_compounds, f59 )>,
                   pb::field_at<decltype( many_compounds::f60 ), 61, offsetof( many_compounds, f60 )>,
                   pb::field_at<decltype( many_compounds::f61 ), 62, offsetof( many_compounds, f61 )>,
                   pb::field_at<decltype( many_compounds::f62 ), 63, offsetof( many_compounds, f62 )>,
                   pb::field_at<decltype( many_compounds::f63 ), 64, offsetof( many_compounds, f63 )>,
                   pb::field_at<decltype( many_compounds::f64 ), 65, offsetof( many_compounds, f64 )>,
                   pb::field_at<decltype( many_compounds::f65 ), 66, offsetof( many_compounds, f65 )>,
                   pb::field_at<decltype( many_compounds::f66 ), 67, offsetof( many_compounds, f66 )>,
                   pb::field_at<decltype( many_compounds::f67 ), 68, offsetof( many_compounds, f67 )>,
                   pb::field_at<decltype( many_compounds::f68 ), 69, offsetof( many_compounds, f68 )>,
                   pb::field_at<decltype( many_compounds::f69 ), 70, offsetof( many_compounds, f69 )>,
                   pb::field_at<decltype( many_compounds::f70 ), 71, offsetof( many_compounds, f70 )>,
                   pb::field_at<decltype( many_compounds::f71 ), 72, offsetof( many_compounds, f71 )>,
                   pb::field_at<decltype( many_compounds::f72 ), 73, offsetof( many_compounds, f72 )>,
                   pb::field_at<decltype( many_compounds::f73 ), 74, offsetof( many_compounds, f73 )>>
{};

namespace {

/// Exercises a 5-halfword entry triggered solely by > 73 distinct compound member types.
bool test_wide_compound_types()
{
	using mt = d::field_table<d::field_list_of<many_compounds>>;
	static_assert( mt::layout.subs_n == 74 && mt::layout.has_wide );

	many_compounds tx{};
	tx.f0 = alt_tag<0>{ 11 };
	tx.f72 = alt_tag<72>{ 22 };
	tx.f73 = alt_tag<73>{ 33 };

	std::array<uint8_t, 64> wire{};
	const auto n = pb::codec<pb::all_features>::encode( tx, wire );
	if ( !n || pb::codec<pb::all_features>::encoded_size( tx ) != *n )
		return false;

	many_compounds rx{};
	if ( !pb::codec<pb::all_features>::decode( std::span<const uint8_t>( wire ).first( *n ), rx ) )
		return false;
	return rx.f0 && rx.f0->v == 11 && !rx.f1.has_value() && rx.f72 && rx.f72->v == 22 && rx.f73 && rx.f73->v == 33;
}

} // namespace

int main()
{
	const bool ok = test_optional_accessor() && test_variant_accessor() && test_sequence_accessor() &&
	                test_block_bound() && test_all_kinds() && test_wide_entries() && test_wide_compound_types() &&
	                test_encoded_compounds() && test_maps();
	return ok ? 0 : 1;
}
