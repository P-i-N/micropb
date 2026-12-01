#include <stdint.h>
#include <variant>

#include <micropb/types.hpp>

// Generic lambda accepts multiple states (`int32_t` and `bool`).
pb::oneof<int32_t, bool> value;
const int result = pb::match(
  value,
  []( auto ) { return 1; },
  []( std::monostate ) { return 0; } );
