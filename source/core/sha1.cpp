#include "sha1.hpp"

#include <cstring>

namespace sha1 {

namespace {

uint32_t rotate(uint32_t value, int bits)
{
    return (value << bits) | (value >> (32 - bits));
}

void transform(uint32_t state[5], const uint8_t block[64])
{
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) {
        w[i] = (uint32_t(block[i * 4]) << 24) | (uint32_t(block[i * 4 + 1]) << 16) |
               (uint32_t(block[i * 4 + 2]) << 8) | uint32_t(block[i * 4 + 3]);
    }
    for (int i = 16; i < 80; ++i) {
        w[i] = rotate(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
    for (int i = 0; i < 80; ++i) {
        uint32_t f, k;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }
        const uint32_t t = rotate(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotate(b, 30);
        b = a;
        a = t;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

} // namespace

void init(Context &context)
{
    context.state[0] = 0x67452301;
    context.state[1] = 0xEFCDAB89;
    context.state[2] = 0x98BADCFE;
    context.state[3] = 0x10325476;
    context.state[4] = 0xC3D2E1F0;
    context.length = 0;
    context.used = 0;
}

void update(Context &context, const void *data, size_t size)
{
    const uint8_t *bytes = static_cast<const uint8_t *>(data);
    context.length += size;
    while (size > 0) {
        const size_t take = size < 64 - context.used ? size : 64 - context.used;
        std::memcpy(context.block + context.used, bytes, take);
        context.used += take;
        bytes += take;
        size -= take;
        if (context.used == 64) {
            transform(context.state, context.block);
            context.used = 0;
        }
    }
}

void finish(Context &context, uint8_t digest[20])
{
    const uint64_t bits = context.length * 8;
    const uint8_t one = 0x80;
    update(context, &one, 1);
    const uint8_t zero = 0;
    while (context.used != 56) {
        update(context, &zero, 1);
    }
    uint8_t length[8];
    for (int i = 0; i < 8; ++i) {
        length[i] = static_cast<uint8_t>(bits >> (56 - i * 8));
    }
    update(context, length, 8);
    for (int i = 0; i < 5; ++i) {
        digest[i * 4] = static_cast<uint8_t>(context.state[i] >> 24);
        digest[i * 4 + 1] = static_cast<uint8_t>(context.state[i] >> 16);
        digest[i * 4 + 2] = static_cast<uint8_t>(context.state[i] >> 8);
        digest[i * 4 + 3] = static_cast<uint8_t>(context.state[i]);
    }
}

void hash(const void *data, size_t size, uint8_t digest[20])
{
    Context context;
    init(context);
    update(context, data, size);
    finish(context, digest);
}

} // namespace sha1
