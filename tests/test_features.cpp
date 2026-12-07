#include <array>
#include <cstring>
#include <limits>
#include <span>
#include <stddef.h>
#include <stdint.h>
#include <string_view>

#include <micropb/micropb.hpp>

namespace {

enum class sensor_mode : int32_t
{
	IDLE = 0,
	RUN = 1,
	FAULT = -2,
};

struct minimal_msg
{
	uint32_t seq = 0;
	float voltage = 0.0f;
};

struct sensor_reading
{
	uint32_t id = 0;
	int32_t temp_mc = 0;
	int32_t raw_i32 = 0;
	int16_t narrow_i16 = 0;
	bool active = false;
	sensor_mode mode = sensor_mode::IDLE;
	pb::optional<pb::string<15>> label = std::nullopt;
	pb::repeated<float, 4> channels = {};
	pb::repeated<int32_t, 4> samples = {};
	pb::bytes<8> token = {};
	std::array<uint8_t, 6> mac = {};
	pb::oneof<uint32_t, std::string_view> detail = {};
};

struct peer_extended
{
	uint32_t seq = 0;
	uint64_t big = 0;
	double dbl = 0.0;
	std::string_view note = {};
};

struct rec_node
{
	int32_t id = 0;
	const rec_node* next = nullptr;
};

struct span_map_msg
{
	std::span<const pb::kv_pair<uint32_t, int32_t>> entries = {};
};

struct zigzag_narrow
{
	int8_t s8 = 0;
	int16_t s16 = 0;
	int32_t s32 = 0;
};

struct zigzag_with_u64
{
	int32_t s32 = 0;
	uint64_t u64 = 0;
};

struct bytes_view_only
{
	std::span<const uint8_t> payload = {};
};

enum class u32_enum : uint32_t
{
	ZERO = 0,
	HIGH = 0x80000000u,
};

struct map_and_wide
{
	pb::map<uint32_t, int32_t, 4> kv = {};
	pb::repeated<uint16_t, 300> many = {};
	u32_enum flags = u32_enum::ZERO;
	uint32_t far_tag = 0;
};

struct encode_only_fixed
{
	std::array<uint32_t, 3> arr = {};
	std::span<const uint8_t, 4> fixed_bytes;
};

struct span_tree
{
	uint32_t id = 0;
	std::span<const span_tree> children = {};
};

struct empty_msg
{};

struct count16_bytes_msg
{
	uint32_t id = 0;
	bool flag = false;
	sensor_mode mode = sensor_mode::IDLE;
	pb::bytes<256> payload = {};
};

} // namespace

template <>
struct pb::fields_of<minimal_msg>
  : pb::field_list<minimal_msg,
                   pb::field_at<decltype( minimal_msg::seq ), 1, offsetof( minimal_msg, seq )>,
                   pb::field_at<decltype( minimal_msg::voltage ), 2, offsetof( minimal_msg, voltage )>>
{};

template <>
struct pb::fields_of<sensor_reading>
  : pb::field_list<
      sensor_reading,
      pb::field_at<decltype( sensor_reading::id ), 1, offsetof( sensor_reading, id )>,
      pb::field_at<decltype( sensor_reading::temp_mc ), 2, offsetof( sensor_reading, temp_mc ), 0, pb::int_encoding::ZIGZAG>,
      pb::field_at<decltype( sensor_reading::raw_i32 ), 3, offsetof( sensor_reading, raw_i32 )>,
      pb::field_at<decltype( sensor_reading::narrow_i16 ), 4, offsetof( sensor_reading, narrow_i16 )>,
      pb::field_at<decltype( sensor_reading::active ), 5, offsetof( sensor_reading, active )>,
      pb::field_at<decltype( sensor_reading::mode ), 6, offsetof( sensor_reading, mode )>,
      pb::field_at<decltype( sensor_reading::label ), 7, offsetof( sensor_reading, label )>,
      pb::field_at<decltype( sensor_reading::channels ), 8, offsetof( sensor_reading, channels )>,
      pb::field_at<decltype( sensor_reading::samples ), 9, offsetof( sensor_reading, samples )>,
      pb::field_at<decltype( sensor_reading::token ), 10, offsetof( sensor_reading, token )>,
      pb::field_at<decltype( sensor_reading::mac ), 11, offsetof( sensor_reading, mac )>,
      pb::field_at<decltype( sensor_reading::detail ), 12, offsetof( sensor_reading, detail ), 1>,
      pb::field_at<decltype( sensor_reading::detail ), 13, offsetof( sensor_reading, detail ), 2>>
{};

template <>
struct pb::fields_of<peer_extended>
  : pb::field_list<peer_extended,
                   pb::field_at<decltype( peer_extended::seq ), 1, offsetof( peer_extended, seq )>,
                   pb::field_at<decltype( peer_extended::big ), 20, offsetof( peer_extended, big )>,
                   pb::field_at<decltype( peer_extended::dbl ), 21, offsetof( peer_extended, dbl )>,
                   pb::field_at<decltype( peer_extended::note ), 22, offsetof( peer_extended, note )>>
{};

template <>
struct pb::fields_of<rec_node>
  : pb::field_list<rec_node,
                   pb::field_at<decltype( rec_node::id ), 1, offsetof( rec_node, id )>,
                   pb::field_at<decltype( rec_node::next ), 2, offsetof( rec_node, next )>>
{};

template <>
struct pb::fields_of<span_map_msg>
  : pb::field_list<span_map_msg,
                   pb::field_at<decltype( span_map_msg::entries ), 1, offsetof( span_map_msg, entries )>>
{};

template <>
struct pb::fields_of<zigzag_narrow>
  : pb::field_list<
      zigzag_narrow,
      pb::field_at<decltype( zigzag_narrow::s8 ), 1, offsetof( zigzag_narrow, s8 ), 0, pb::int_encoding::ZIGZAG>,
      pb::field_at<decltype( zigzag_narrow::s16 ), 2, offsetof( zigzag_narrow, s16 ), 0, pb::int_encoding::ZIGZAG>,
      pb::field_at<decltype( zigzag_narrow::s32 ), 3, offsetof( zigzag_narrow, s32 ), 0, pb::int_encoding::ZIGZAG>>
{};

template <>
struct pb::fields_of<zigzag_with_u64>
  : pb::field_list<
      zigzag_with_u64,
      pb::field_at<decltype( zigzag_with_u64::s32 ), 1, offsetof( zigzag_with_u64, s32 ), 0, pb::int_encoding::ZIGZAG>,
      pb::field_at<decltype( zigzag_with_u64::u64 ), 2, offsetof( zigzag_with_u64, u64 )>>
{};

template <>
struct pb::fields_of<bytes_view_only>
  : pb::field_list<bytes_view_only,
                   pb::field_at<decltype( bytes_view_only::payload ), 1, offsetof( bytes_view_only, payload )>>
{};

template <>
struct pb::fields_of<map_and_wide>
  : pb::field_list<map_and_wide,
                   pb::field_at<decltype( map_and_wide::kv ), 1, offsetof( map_and_wide, kv )>,
                   pb::field_at<decltype( map_and_wide::many ), 2, offsetof( map_and_wide, many )>,
                   pb::field_at<decltype( map_and_wide::flags ), 3, offsetof( map_and_wide, flags )>,
                   pb::field_at<decltype( map_and_wide::far_tag ), 5000, offsetof( map_and_wide, far_tag )>>
{};

template <>
struct pb::fields_of<encode_only_fixed>
  : pb::field_list<
      encode_only_fixed,
      pb::field_at<decltype( encode_only_fixed::arr ), 1, offsetof( encode_only_fixed, arr )>,
      pb::field_at<decltype( encode_only_fixed::fixed_bytes ), 2, offsetof( encode_only_fixed, fixed_bytes )>>
{};

template <>
struct pb::fields_of<span_tree>
  : pb::field_list<span_tree,
                   pb::field_at<decltype( span_tree::id ), 1, offsetof( span_tree, id )>,
                   pb::field_at<decltype( span_tree::children ), 2, offsetof( span_tree, children )>>
{};

template <>
struct pb::fields_of<empty_msg> : pb::field_list<empty_msg>
{};

template <>
struct pb::fields_of<count16_bytes_msg>
  : pb::field_list<count16_bytes_msg,
                   pb::field_at<decltype( count16_bytes_msg::id ), 1, offsetof( count16_bytes_msg, id )>,
                   pb::field_at<decltype( count16_bytes_msg::flag ), 2, offsetof( count16_bytes_msg, flag )>,
                   pb::field_at<decltype( count16_bytes_msg::mode ), 3, offsetof( count16_bytes_msg, mode )>,
                   pb::field_at<decltype( count16_bytes_msg::payload ), 4, offsetof( count16_bytes_msg, payload )>>
{};

namespace {

using sensor_messages = pb::type_list<minimal_msg, sensor_reading>;

// Compile-time feature derivation and algebra checks.
constexpr pb::feature_set f_minimal = pb::features_of<minimal_msg>();
static_assert( f_minimal.fixed32 && !f_minimal.fixed64 && !f_minimal.int64 && !f_minimal.signed_varint &&
               !f_minimal.zigzag && !f_minimal.narrow_int && !f_minimal.bool_scalar && !f_minimal.optional &&
               !f_minimal.oneof && !f_minimal.submessage && !f_minimal.has_repeated() &&
               !f_minimal.has_string_or_bytes() && f_minimal.table == pb::table_format::SHORT &&
               !f_minimal.multi_byte_tags && f_minimal.max_depth == 0 && !f_minimal.reject_unknown && !f_minimal.fast );

constexpr pb::feature_set f_reading = pb::features_of<sensor_reading>();
static_assert( !f_reading.int64 && !f_reading.fixed64 && !f_reading.pointer && !f_reading.map &&
               !f_reading.span_sequence && !f_reading.array_repeated && f_reading.count_8 && !f_reading.count_16 &&
               !f_reading.copy_view && !f_reading.multi_byte_tags && f_reading.max_depth == 0 &&
               f_reading.optional && f_reading.oneof && f_reading.repeated_scalar && f_reading.owned_string &&
               f_reading.owned_bytes && f_reading.fixed_bytes && f_reading.view_string && !f_reading.view_bytes &&
               f_reading.zigzag && f_reading.signed_varint && f_reading.narrow_int && f_reading.bool_scalar &&
               f_reading.fixed32 && f_reading.table == pb::table_format::COMPACT );

constexpr pb::feature_set f_joined = pb::features_of<sensor_messages>();
static_assert( f_joined == ( f_minimal | f_reading ) );
static_assert( f_joined.covers( f_minimal ) && f_joined.covers( f_reading ) && !f_minimal.covers( f_reading ) );

// `reject_unknown` and `fast` are policy/tuning flags and do not affect `covers`.
static_assert( ( f_minimal | pb::feature_set{ .reject_unknown = true, .fast = true } ).covers( f_minimal ) );

// Recursive message automatically sets `max_depth = 32` and `pointer` + `submessage`.
constexpr pb::feature_set f_rec = pb::features_of<rec_node>();
static_assert( f_rec.pointer && f_rec.submessage && f_rec.max_depth == 32 );

// `std::span<const pb::kv_pair<K, V>>` enables `map` (for `message_always_emit`) and `span_sequence`.
constexpr pb::feature_set f_span_map = pb::features_of<span_map_msg>();
static_assert( f_span_map.map && f_span_map.span_sequence && f_span_map.repeated_compound && f_span_map.submessage );

// Canonicalization: equivalent feature sets map to the exact same `feature_key`.
static_assert( pb::features_of<>() == pb::feature_set{} );
static_assert( pb::features_of<empty_msg>() == pb::feature_set{} );
static_assert( pb::codec<f_minimal | pb::feature_set{ .max_depth = 32 }>::feature_key ==
               pb::codec<f_minimal>::feature_key );
static_assert( pb::codec<f_minimal | pb::feature_set{ .copy_view = true }>::feature_key ==
               pb::codec<f_minimal>::feature_key );
static_assert( pb::codec<pb::feature_set{ .fixed64 = true }>::feature_key ==
               pb::codec<pb::feature_set{ .int64 = true, .fixed64 = true }>::feature_key );
static_assert( pb::codec<pb::feature_set{ .pointer = true }>::feature_key ==
               pb::codec<pb::feature_set{ .submessage = true, .pointer = true }>::feature_key );

// ZigZag-only schemas keep `signed_varint == false`.
constexpr pb::feature_set f_zz = pb::features_of<zigzag_narrow>();
static_assert( f_zz.zigzag && f_zz.narrow_int && !f_zz.signed_varint && !f_zz.int64 );

constexpr pb::feature_set f_zz64 = pb::features_of<zigzag_with_u64>();
static_assert( f_zz64.zigzag && f_zz64.int64 && !f_zz64.signed_varint && !f_zz64.narrow_int );

// `view_bytes` is derived separately from `view_string`.
constexpr pb::feature_set f_bv = pb::features_of<bytes_view_only>();
static_assert( f_bv.view_bytes && !f_bv.view_string && !f_bv.owned_bytes && !f_bv.owned_string );

// Map, 8- and 16-bit counts, unsigned 32-bit enum, multi-byte tags, and wide table derivation.
constexpr pb::feature_set f_mw = pb::features_of<map_and_wide>();
static_assert( f_mw.map && f_mw.submessage && f_mw.count_8 && f_mw.count_16 && f_mw.unsigned_enum32 &&
               f_mw.signed_varint && f_mw.multi_byte_tags && f_mw.table == pb::table_format::WIDE );

// 16-bit-only count derivation (`count_16 && !count_8`) and `bool` without `narrow_int`.
constexpr pb::feature_set f_c16 = pb::features_of<count16_bytes_msg>();
static_assert( f_c16.owned_bytes && f_c16.count_16 && !f_c16.count_8 && f_c16.bool_scalar && f_c16.signed_varint &&
               !f_c16.narrow_int && !f_c16.view_string && !f_c16.view_bytes &&
               f_c16.table == pb::table_format::SHORT );

// `std::array` repeated and fixed-extent byte span derivation.
constexpr pb::feature_set f_eof = pb::features_of<encode_only_fixed>();
static_assert( f_eof.array_repeated && f_eof.repeated_scalar && f_eof.owned_bytes && f_eof.span_sequence );

// Cyclic `std::span<const T>` tree derives `max_depth == 32`.
constexpr pb::feature_set f_tree = pb::features_of<span_tree>();
static_assert( f_tree.span_sequence && f_tree.repeated_compound && f_tree.submessage && f_tree.max_depth == 32 );

/// 32-bit pruned codec (both small and fast modes) matches `default_features` byte-for-byte,
/// including negative `int32` 10-byte wire varints, negative enums, packed negative `int32`, and ZigZag.
template <bool Fast>
bool test_32bit_round_trip()
{
	constexpr auto F = pb::features_of<sensor_messages>() | pb::feature_set{ .fast = Fast };
	using C = pb::codec<F>;

	const sensor_reading tx{
		.id = 0xDEADBEEFu,
		.temp_mc = -250,
		.raw_i32 = std::numeric_limits<int32_t>::min(),
		.narrow_i16 = -32000,
		.active = true,
		.mode = sensor_mode::FAULT,
		.label = "ambient",
		.channels = { { 3.31f, -1.25f } },
		.samples = { { 0, -1, std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max() } },
		.token = { { 0xAA, 0xBB } },
		.mac = { 1, 2, 3, 4, 5, 6 },
		.detail = std::string_view{ "ok" },
	};

	std::array<uint8_t, 160> def_wire{};
	std::array<uint8_t, 160> pruned_wire{};
	const auto n_def = pb::encode( tx, def_wire );
	const auto n_pruned = C::encode( tx, pruned_wire );
	if ( !n_def || !n_pruned || *n_def != *n_pruned || C::encoded_size( tx ) != *n_pruned ||
	     !std::equal( def_wire.begin(), def_wire.begin() + static_cast<ptrdiff_t>( *n_def ), pruned_wire.begin() ) )
		return false;

	// Verify writer overload on `C::writer`.
	std::array<uint8_t, 160> sink_wire{};
	typename C::writer sink( sink_wire );
	const auto n_sink = C::encode( tx, sink );
	if ( !n_sink || *n_sink != *n_pruned ||
	     !std::equal( pruned_wire.begin(), pruned_wire.begin() + static_cast<ptrdiff_t>( *n_pruned ), sink_wire.begin() ) )
		return false;

	sensor_reading rx{};
	if ( !C::decode( std::span<const uint8_t>( pruned_wire ).first( *n_pruned ), rx ) )
		return false;

	const auto* detail = pb::get_if<std::string_view>( &rx.detail );
	return rx.id == tx.id && rx.temp_mc == tx.temp_mc && rx.raw_i32 == tx.raw_i32 && rx.narrow_i16 == tx.narrow_i16 &&
	       rx.active == tx.active && rx.mode == tx.mode && rx.label == tx.label && rx.channels == tx.channels &&
	       rx.samples == tx.samples && rx.token == tx.token && rx.mac == tx.mac && detail != nullptr && *detail == "ok";
}

/// 32-bit reader edge cases: >32-bit varints for `bool` (non-zero & overlong zero), `OUT_OF_RANGE` on signed/unsigned
/// overflow, `INVALID_VARINT`, `TRUNCATED`, and forward-compatible skipping of unknown 64-bit wire fields.
template <bool Fast>
bool test_32bit_edge_cases()
{
	constexpr auto F = pb::features_of<sensor_reading>() | pb::feature_set{ .fast = Fast };
	using C = pb::codec<F>;

	// Field 5 (`bool active`): 2^32 (5-byte varint with byte4 = 0x10) -> true.
	constexpr std::array<uint8_t, 6> bool_hi{ 0x28, 0x80, 0x80, 0x80, 0x80, 0x10 };
	sensor_reading rx{};
	if ( !C::decode( bool_hi, rx ) || !rx.active )
		return false;

	// Field 5 (`bool active`): overlong 6-byte zero varint -> false.
	constexpr std::array<uint8_t, 7> bool_overlong_zero{ 0x28, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00 };
	if ( !C::decode( bool_overlong_zero, rx ) || rx.active )
		return false;

	// Field 5 (`bool active`): 10-byte non-zero varint -> true.
	constexpr std::array<uint8_t, 11> bool_10b{ 0x28, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01 };
	if ( !C::decode( bool_10b, rx ) || !rx.active )
		return false;

	// Field 3 (`int32 raw_i32`): unsigned 2^31 (0x80000000 as 5-byte varint) -> OUT_OF_RANGE.
	constexpr std::array<uint8_t, 6> i32_pos_overflow{ 0x18, 0x80, 0x80, 0x80, 0x80, 0x08 };
	const auto r_pos = C::decode( i32_pos_overflow, rx );
	if ( r_pos || r_pos.error() != pb::error::OUT_OF_RANGE )
		return false;

	// Field 3 (`int32 raw_i32`): negative int64 below INT32_MIN -> OUT_OF_RANGE.
	constexpr std::array<uint8_t, 11> i32_neg_overflow{
		0x18, 0xFF, 0xFF, 0xFF, 0xFF, 0xF7, 0xFF, 0xFF, 0xFF, 0xFF, 0x01
	};
	const auto r_neg = C::decode( i32_neg_overflow, rx );
	if ( r_neg || r_neg.error() != pb::error::OUT_OF_RANGE )
		return false;

	// Field 1 (`uint32 id`): 2^32 (5-byte varint byte4 = 0x10) -> OUT_OF_RANGE.
	constexpr std::array<uint8_t, 6> u32_overflow{ 0x08, 0x80, 0x80, 0x80, 0x80, 0x10 };
	const auto r_u32 = C::decode( u32_overflow, rx );
	if ( r_u32 || r_u32.error() != pb::error::OUT_OF_RANGE )
		return false;

	// Field 1 (`uint32 id`): invalid 10th byte (> 1) -> INVALID_VARINT.
	constexpr std::array<uint8_t, 11> bad_varint{
		0x08, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x02
	};
	const auto r_bad = C::decode( bad_varint, rx );
	if ( r_bad || r_bad.error() != pb::error::INVALID_VARINT )
		return false;

	// Field 1 (`uint32 id`): truncated 6-byte varint -> TRUNCATED.
	constexpr std::array<uint8_t, 7> trunc_varint{ 0x08, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80 };
	const auto r_trunc = C::decode( trunc_varint, rx );
	if ( r_trunc || r_trunc.error() != pb::error::TRUNCATED )
		return false;

	// Unknown 64-bit varint, fixed64, and length-delimited fields skip cleanly in 32-bit SHORT-table mode.
	std::array<uint8_t, 64> ext_wire{};
	const auto ext_n = pb::encode(
	  peer_extended{ .seq = 77, .big = 0x123456789ABCDEF0ull, .dbl = 3.14159, .note = "future" }, ext_wire );
	if ( !ext_n )
		return false;

	using CMin = pb::codec<pb::features_of<minimal_msg>() | pb::feature_set{ .fast = Fast }>;
	minimal_msg min_rx{};
	if ( !CMin::decode( std::span<const uint8_t>( ext_wire ).first( *ext_n ), min_rx ) || min_rx.seq != 77 )
		return false;

	// With `reject_unknown = true`, unknown fields fail with `pb::error::UNKNOWN_FIELD`.
	using CStrict =
	  pb::codec<pb::features_of<minimal_msg>() | pb::feature_set{ .reject_unknown = true, .fast = Fast }>;
	const auto r_strict = CStrict::decode( std::span<const uint8_t>( ext_wire ).first( *ext_n ), min_rx );
	if ( r_strict || r_strict.error() != pb::error::UNKNOWN_FIELD )
		return false;

	// Known fields still encode and decode cleanly when `reject_unknown = true`.
	std::array<uint8_t, 16> min_wire{};
	const auto min_n = CStrict::encode( minimal_msg{ .seq = 123, .voltage = 3.3f }, min_wire );
	if ( !min_n || !CStrict::decode( std::span<const uint8_t>( min_wire ).first( *min_n ), min_rx ) )
		return false;
	return min_rx.seq == 123 && min_rx.voltage == 3.3f;
}

/// Custom `max_depth` in `pb::feature_set` bounds recursion on both encode and decode.
bool test_custom_max_depth()
{
	constexpr auto F = [] {
		auto f = pb::features_of<rec_node>();
		f.max_depth = 2;
		return f;
	}();
	using C = pb::codec<F>;

	rec_node n3{ 3, nullptr };
	rec_node n2{ 2, &n3 };
	rec_node n1{ 1, &n2 };
	std::array<uint8_t, 64> wire{};
	const auto ok_n = C::encode( n1, wire );
	if ( !ok_n )
		return false;

	std::array<uint8_t, 128> storage{};
	rec_node rx{};
	if ( !C::decode( std::span<const uint8_t>( wire ).first( *ok_n ), rx, storage ) || rx.id != 1 ||
	     rx.next == nullptr || rx.next->id != 2 || rx.next->next == nullptr || rx.next->next->id != 3 )
		return false;

	rec_node n0{ 0, &n1 };
	const auto deep_enc = C::encode( n0, wire );
	if ( deep_enc || deep_enc.error() != pb::error::MAX_DEPTH_EXCEEDED )
		return false;

	// Encode depth 3 with default codec, then decode with `max_depth = 2`: must fail.
	const auto wire3 = pb::encode( n0, wire );
	if ( !wire3 )
		return false;
	const auto deep_dec = C::decode( std::span<const uint8_t>( wire ).first( *wire3 ), rx, storage );
	return !deep_dec && deep_dec.error() == pb::error::MAX_DEPTH_EXCEEDED;
}

/// `copy_view` opted into a pruned `feature_set` copies `std::string_view` into scratch memory.
bool test_pruned_copy_view()
{
	constexpr auto F = pb::features_of<sensor_reading>() | pb::feature_set{ .copy_view = true };
	using C = pb::codec<F>;

	sensor_reading tx{ .id = 5, .detail = std::string_view{ "hello" } };
	std::array<uint8_t, 32> wire{};
	const auto n = C::encode( tx, wire );
	if ( !n )
		return false;

	std::array<uint8_t, 64> scratch{};
	sensor_reading rx{};
	if ( !C::decode( std::span<const uint8_t>( wire ).first( *n ), rx, scratch ) )
		return false;
	std::memset( wire.data(), 'X', *n );
	const auto* text = pb::get_if<std::string_view>( &rx.detail );
	return text != nullptr && *text == "hello";
}

/// `std::span<const pb::kv_pair<K, V>>` under its auto-derived `feature_set` preserves zero-valued map entries.
bool test_pruned_span_map()
{
	constexpr auto F = pb::features_of<span_map_msg>();
	using C = pb::codec<F>;

	const std::array<pb::kv_pair<uint32_t, int32_t>, 2> pairs{ { { 0, 0 }, { 7, -3 } } };
	std::array<uint8_t, 64> wire{};
	const auto n = C::encode( span_map_msg{ pairs }, wire );
	if ( !n )
		return false;

	std::array<uint8_t, 128> scratch{};
	span_map_msg rx{};
	if ( !C::decode( std::span<const uint8_t>( wire ).first( *n ), rx, scratch ) )
		return false;
	return rx.entries.size() == 2 && rx.entries[0].key == 0 && rx.entries[0].value == 0 && rx.entries[1].key == 7 &&
	       rx.entries[1].value == -3;
}

/// ZigZag-only codecs (`signed_varint == false`) handle negative narrow and 32-bit ZigZag values and range checks.
bool test_zigzag_only_codecs()
{
	using C32 = pb::codec<pb::features_of<zigzag_narrow>()>;
	const zigzag_narrow tx{
		.s8 = -128,
		.s16 = -32768,
		.s32 = std::numeric_limits<int32_t>::min(),
	};
	std::array<uint8_t, 32> def_wire{};
	std::array<uint8_t, 32> pruned_wire{};
	const auto n_def = pb::encode( tx, def_wire );
	const auto n_pruned = C32::encode( tx, pruned_wire );
	if ( !n_def || !n_pruned || *n_def != *n_pruned ||
	     !std::equal( def_wire.begin(), def_wire.begin() + static_cast<ptrdiff_t>( *n_def ), pruned_wire.begin() ) )
		return false;

	zigzag_narrow rx{};
	if ( !C32::decode( std::span<const uint8_t>( pruned_wire ).first( *n_pruned ), rx ) )
		return false;
	if ( rx.s8 != tx.s8 || rx.s16 != tx.s16 || rx.s32 != tx.s32 )
		return false;

	// Field 1 (`sint8`): ZigZag 256 (+128) -> OUT_OF_RANGE.
	constexpr std::array<uint8_t, 3> s8_over{ 0x08, 0x80, 0x02 };
	const auto r_s8 = C32::decode( s8_over, rx );
	if ( r_s8 || r_s8.error() != pb::error::OUT_OF_RANGE )
		return false;

	// Field 3 (`sint32`): ZigZag 2^32 (5-byte varint with byte4 = 0x10) -> OUT_OF_RANGE.
	constexpr std::array<uint8_t, 6> s32_over{ 0x18, 0x80, 0x80, 0x80, 0x80, 0x10 };
	const auto r_s32 = C32::decode( s32_over, rx );
	if ( r_s32 || r_s32.error() != pb::error::OUT_OF_RANGE )
		return false;

	// 64-bit codec with `zigzag == true` and `signed_varint == false`.
	using C64 = pb::codec<pb::features_of<zigzag_with_u64>()>;
	const zigzag_with_u64 tx64{ .s32 = -1, .u64 = 0x123456789ABCDEF0ull };
	const auto n64 = C64::encode( tx64, pruned_wire );
	if ( !n64 )
		return false;
	zigzag_with_u64 rx64{};
	if ( !C64::decode( std::span<const uint8_t>( pruned_wire ).first( *n64 ), rx64 ) || rx64.s32 != -1 ||
	     rx64.u64 != tx64.u64 )
		return false;
	constexpr std::array<uint8_t, 6> s32_64_over{ 0x08, 0x80, 0x80, 0x80, 0x80, 0x10 };
	const auto r64 = C64::decode( s32_64_over, rx64 );
	return !r64 && r64.error() == pb::error::OUT_OF_RANGE;
}

/// `view_bytes`-only codec (zero-copy and `copy_view`) and `copy_view` on a view-less schema.
bool test_view_bytes_and_viewless_copy()
{
	using CBZero = pb::codec<pb::features_of<bytes_view_only>()>;
	using CBCopy = pb::codec<pb::features_of<bytes_view_only>() | pb::feature_set{ .copy_view = true }>;
	constexpr std::array<uint8_t, 3> raw{ 0x10, 0x20, 0x30 };
	std::array<uint8_t, 16> wire{};
	const auto n = CBZero::encode( bytes_view_only{ raw }, wire );
	if ( !n )
		return false;

	bytes_view_only rx_zc{};
	if ( !CBZero::decode( std::span<const uint8_t>( wire ).first( *n ), rx_zc ) || rx_zc.payload.size() != 3 ||
	     rx_zc.payload[2] != 0x30 )
		return false;

	std::array<uint8_t, 32> scratch{};
	bytes_view_only rx_cp{};
	if ( !CBCopy::decode( std::span<const uint8_t>( wire ).first( *n ), rx_cp, scratch ) )
		return false;
	std::memset( wire.data(), 0xFF, *n );
	if ( rx_cp.payload.size() != 3 || rx_cp.payload[0] != 0x10 || rx_cp.payload[2] != 0x30 )
		return false;

	// `copy_view = true` on a schema without views still permits 2-arg `decode` with zero Flash overhead.
	using CMinCopy = pb::codec<pb::features_of<minimal_msg>() | pb::feature_set{ .copy_view = true }>;
	const auto mn = CMinCopy::encode( minimal_msg{ .seq = 42, .voltage = 1.5f }, wire );
	if ( !mn )
		return false;
	minimal_msg mrx{};
	return CMinCopy::decode( std::span<const uint8_t>( wire ).first( *mn ), mrx ) && mrx.seq == 42 &&
	       mrx.voltage == 1.5f;
}

/// Pruned wide-table codec with `pb::map`, 16-bit sequence count, `unsigned_enum32`, `std::array`, and empty messages.
bool test_map_wide_and_misc()
{
	using CW = pb::codec<pb::features_of<map_and_wide>()>;
	map_and_wide tx{};
	static_cast<void>( tx.kv.insert_or_assign( 1, -7 ) );
	static_cast<void>( tx.kv.insert_or_assign( 0, 0 ) );
	for ( uint16_t i = 0; i < 260; ++i )
		static_cast<void>( tx.many.push_back( i ) );
	tx.flags = u32_enum::HIGH;
	tx.far_tag = 99;

	std::array<uint8_t, 1024> def_wire{};
	std::array<uint8_t, 1024> pruned_wire{};
	const auto n_def = pb::codec<pb::all_features>::encode( tx, def_wire );
	const auto n_pruned = CW::encode( tx, pruned_wire );
	if ( !n_def || !n_pruned || *n_def != *n_pruned ||
	     !std::equal( def_wire.begin(), def_wire.begin() + static_cast<ptrdiff_t>( *n_def ), pruned_wire.begin() ) )
		return false;

	map_and_wide rx{};
	if ( !CW::decode( std::span<const uint8_t>( pruned_wire ).first( *n_pruned ), rx ) )
		return false;
	if ( rx.kv != tx.kv || rx.many != tx.many || rx.flags != u32_enum::HIGH || rx.far_tag != 99 )
		return false;

	// Encode-only `std::array` + fixed byte span under derived feature set.
	using CE = pb::codec<pb::features_of<encode_only_fixed>()>;
	constexpr std::array<uint8_t, 4> fb{ 1, 2, 3, 4 };
	const encode_only_fixed etx{ .arr = { 10, 20, 30 }, .fixed_bytes = std::span<const uint8_t, 4>( fb ) };
	const auto ne_def = pb::encode( etx, def_wire );
	const auto ne_pruned = CE::encode( etx, pruned_wire );
	if ( !ne_def || !ne_pruned || *ne_def != *ne_pruned ||
	     !std::equal( def_wire.begin(), def_wire.begin() + static_cast<ptrdiff_t>( *ne_def ), pruned_wire.begin() ) )
		return false;

	// Empty message with `feature_set{}` skips or rejects unknown fields cleanly.
	using CEmpty = pb::codec<pb::features_of<empty_msg>()>;
	using CEmptyStrict = pb::codec<pb::features_of<empty_msg>() | pb::feature_set{ .reject_unknown = true }>;
	empty_msg erx{};
	constexpr std::array<uint8_t, 2> unknown_varint{ 0x08, 0x01 };
	const auto n_empty = CEmpty::encode( erx, pruned_wire );
	const auto r_skip = CEmpty::decode( unknown_varint, erx );
	const auto r_rej = CEmptyStrict::decode( unknown_varint, erx );
	return n_empty && *n_empty == 0 && r_skip && !r_rej && r_rej.error() == pb::error::UNKNOWN_FIELD;
}

/// 16-bit-only bounded bytes (`count_16 && !count_8`) + `bool` without `narrow_int` round-trips
/// identically to `default_features` and enforces capacity limits.
template <bool Fast>
bool test_count16_only_bytes()
{
	using C = pb::codec<pb::features_of<count16_bytes_msg>() | pb::feature_set{ .fast = Fast }>;
	using CStrict =
	  pb::codec<pb::features_of<count16_bytes_msg>() | pb::feature_set{ .reject_unknown = true, .fast = Fast }>;

	count16_bytes_msg tx{ .id = 0x12345678u, .flag = true, .mode = sensor_mode::FAULT };
	for ( size_t i = 0; i < 256; ++i )
		static_cast<void>( tx.payload.push_back( static_cast<uint8_t>( i ) ) );

	std::array<uint8_t, 320> def_wire{};
	std::array<uint8_t, 320> pruned_wire{};
	const auto n_def = pb::encode( tx, def_wire );
	const auto n_pruned = C::encode( tx, pruned_wire );
	if ( !n_def || !n_pruned || *n_def != *n_pruned ||
	     !std::equal( def_wire.begin(), def_wire.begin() + static_cast<ptrdiff_t>( *n_def ), pruned_wire.begin() ) )
		return false;

	count16_bytes_msg rx{};
	if ( !CStrict::decode( std::span<const uint8_t>( pruned_wire ).first( *n_pruned ), rx ) )
		return false;
	if ( rx.id != tx.id || rx.flag != tx.flag || rx.mode != tx.mode || rx.payload != tx.payload )
		return false;

	// Oversized 257-byte field 4 must fail with `CAPACITY_EXCEEDED`.
	std::array<uint8_t, 260> oversized{};
	oversized[0] = ( 4u << 3 ) | 2u;
	oversized[1] = 0x81u;
	oversized[2] = 0x02u;
	const auto r_over = C::decode( oversized, rx );
	return !r_over && r_over.error() == pb::error::CAPACITY_EXCEEDED;
}

} // namespace

int main()
{
	const bool ok = test_32bit_round_trip<false>() && test_32bit_round_trip<true>() && test_32bit_edge_cases<false>() &&
	                test_32bit_edge_cases<true>() && test_custom_max_depth() && test_pruned_copy_view() &&
	                test_pruned_span_map() && test_zigzag_only_codecs() && test_view_bytes_and_viewless_copy() &&
	                test_map_wide_and_misc() && test_count16_only_bytes<false>() && test_count16_only_bytes<true>();
	return ok ? 0 : 1;
}
