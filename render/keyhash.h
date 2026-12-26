/* render/keyhash.h -- the hash of a description looked up at every draw (a vertex layout, a pipeline,
   a set of textures), a word at a time. A key is whole words with no gaps left unset. */
#ifndef KEYHASH_H
#define KEYHASH_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline uint32_t key_hash(const void *key, size_t bytes)
{
    const unsigned char *p = (const unsigned char *)key;
    uint32_t h = (uint32_t)bytes, w;
    for (; bytes >= 4; bytes -= 4, p += 4) {
        memcpy(&w, p, 4);
        w *= 0xCC9E2D51u;                      /* MurmurHash3's mixing (public domain) */
        w = w << 15 | w >> 17;
        h ^= w * 0x1B873593u;
        h = h << 13 | h >> 19;
        h = h * 5 + 0xE6546B64u;
    }
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    return h ^ h >> 16;
}
#endif
