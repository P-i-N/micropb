#pragma once

#include <stdint.h>

#include "./base.hpp"

namespace pb {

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
	bool count_8 = false;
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
		       ( !req.array_repeated || array_repeated ) && ( !req.map || map ) && ( !req.count_8 || count_8 ) &&
		       ( !req.count_16 || count_16 ) && ( !req.view_string || view_string ) && ( !req.view_bytes || view_bytes ) &&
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
			.count_8 = a.count_8 || b.count_8,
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
	.count_8 = true,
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

////////////////////////////////////////////////////////////////////////////////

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
	{
		f.count_8 = false;
		f.count_16 = false;
	}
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
	key |= uint64_t{ f.count_8 } << 29;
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
		.count_8 = ( ( key >> 29 ) & 1u ) != 0,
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
