#include <stdint.h>
#include <variant>

#include <micropb/types.hpp>

// Callables return different types (`int` vs `bool`).
pb::oneof<int32_t, bool> value;
const auto result = pb::match(
  value,
  []( int32_t x ) { return x; },
  []( bool b ) { return b; },
  []( std::monostate ) { return 0; } );
