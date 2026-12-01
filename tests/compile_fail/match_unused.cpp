#include <stdint.h>
#include <variant>

#include <micropb/types.hpp>

// Out-of-range `pb::oneof_tag<3>` matches no alternative of a 2-alternative `pb::oneof`.
pb::oneof<int32_t, int32_t> value;
const int result = pb::match(
  value,
  []( pb::oneof_tag<1>, int32_t ) { return 1; },
  []( pb::oneof_tag<2>, int32_t ) { return 2; },
  []( pb::oneof_tag<3>, int32_t ) { return 3; },
  []( std::monostate ) { return 0; } );
