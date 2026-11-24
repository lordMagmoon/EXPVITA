#pragma once

// SHA-1, for the checksums in a package's head.bin (vpk::makeHeadBin). Not
// for anything that needs to resist attack.

#include <cstddef>
#include <cstdint>

namespace sha1 {

struct Context {
    uint32_t state[5];
    uint64_t length = 0; // bytes hashed so far
    uint8_t block[64];
    size_t used = 0; // bytes waiting in block
};

void init(Context &context);
void update(Context &context, const void *data, size_t size);
void finish(Context &context, uint8_t digest[20]);
void hash(const void *data, size_t size, uint8_t digest[20]);

} // namespace sha1
