#pragma once

#include <span>
#include <stddef.h>
#include <stdint.h>

namespace pb {

/// Memory for `std::span<const T>` repeated fields, `const T*` message pointers,
/// and copied view fields that `decode` makes. The caller owns the storage.
/// The arena gives out aligned blocks from the start of the storage and never
/// frees one block: `clear()` frees all. Does not allocate.
struct arena
{
	constexpr explicit arena( std::span<uint8_t> storage ) : _storage( storage ) {}

	/// Bytes that the blocks use, with the padding for alignment.
	[[nodiscard]] constexpr size_t used() const { return _used; }
	[[nodiscard]] constexpr size_t capacity() const { return _storage.size(); }

	/// Prefix of the storage that the arena has allocated, including alignment padding.
	[[nodiscard]] constexpr std::span<uint8_t> used_span() const { return _storage.first( _used ); }

	/// Unallocated suffix of the storage.
	[[nodiscard]] constexpr std::span<uint8_t> remaining_span() const { return _storage.subspan( _used ); }

	/// Frees all blocks. Each message that `decode` wrote with this arena is then not valid.
	constexpr void clear() { _used = 0; }

	/// A block of `size` bytes at a multiple of `alignment`, or null when the
	/// storage is too small. `alignment` is a power of 2.
	[[nodiscard]] void* allocate( size_t size, size_t alignment )
	{
		const auto address = reinterpret_cast<uintptr_t>( _storage.data() ) + _used;
		const size_t padding = ( ( address + alignment - 1 ) & ~( alignment - 1 ) ) - address;
		const size_t remaining = _storage.size() - _used;
		if ( padding > remaining || size > remaining - padding )
			return nullptr;

		uint8_t* block = _storage.data() + _used + padding;
		_used += padding + size;
		return block;
	}

private:
	std::span<uint8_t> _storage;
	size_t _used = 0;
};

static_assert( sizeof( arena ) == sizeof( std::span<uint8_t> ) + sizeof( size_t ) );

} // namespace pb
