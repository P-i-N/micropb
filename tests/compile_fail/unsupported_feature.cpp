#include <array>
#include <stdint.h>

#include <micropb/micropb.hpp>

struct has_optional
{
	pb::optional<uint32_t> x;
};

template <>
struct pb::fields_of<has_optional>
  : pb::field_list<has_optional, pb::field_at<decltype( has_optional::x ), 1, offsetof( has_optional, x )>>
{};

std::expected<size_t, pb::error> trigger( const has_optional& m, std::span<uint8_t> out )
{
	return pb::codec<pb::feature_set{}>::encode( m, out );
}
