#include <stdint.h>

#include <micropb/types.hpp>

// Missing the `std::monostate` handler.
pb::oneof<int32_t, bool> value;
const int result = pb::match(
  value,
  []( int32_t ) { return 1; },
  []( bool ) { return 2; } );
