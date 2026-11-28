#pragma once
// Self-contained SHA-1 for ESP32 Arduino. No external includes needed.
// Pure C++ implementation, RFC 3174 compliant.
#include <stdint.h>
#include <string.h>

class SHA1Class {
public:
    void begin() {
        h[0] = 0x67452301u;
        h[1] = 0xEFCDAB89u;
        h[2] = 0x98BADCFEu;
        h[3] = 0x10325476u;
        h[4] = 0xC3D2E1F0u;
        byteCount = 0;
        bufUsed   = 0;
    }

    void write(const uint8_t *data, size_t len) {
        for (size_t i = 0; i < len; i++) {
            buf[bufUsed++] = data[i];
            byteCount++;
            if (bufUsed == 64) {
                processBlock();
                bufUsed = 0;
            }
        }
    }

    void result(uint8_t out[20]) {
        // Padding
        uint64_t bitLen = (uint64_t)byteCount * 8;
        buf[bufUsed++] = 0x80;
        if (bufUsed > 56) {
            while (bufUsed < 64) buf[bufUsed++] = 0;
            processBlock();
            bufUsed = 0;
        }
        while (bufUsed < 56) buf[bufUsed++] = 0;
        // Append bit length as big-endian 64-bit
        for (int i = 7; i >= 0; i--) {
            buf[56 + (7 - i)] = (uint8_t)(bitLen >> (i * 8));
        }
        processBlock();
        // Output
        for (int i = 0; i < 5; i++) {
            out[i*4+0] = (h[i] >> 24) & 0xFF;
            out[i*4+1] = (h[i] >> 16) & 0xFF;
            out[i*4+2] = (h[i] >>  8) & 0xFF;
            out[i*4+3] = (h[i]      ) & 0xFF;
        }
    }

private:
    uint32_t h[5];
    uint8_t  buf[64];
    size_t   bufUsed;
    uint64_t byteCount;

    static inline uint32_t rotl(uint32_t x, int n) {
        return (x << n) | (x >> (32 - n));
    }

    void processBlock() {
        uint32_t W[80];
        for (int i = 0; i < 16; i++) {
            W[i] = ((uint32_t)buf[i*4]   << 24) |
                   ((uint32_t)buf[i*4+1] << 16) |
                   ((uint32_t)buf[i*4+2] <<  8) |
                   ((uint32_t)buf[i*4+3]);
        }
        for (int i = 16; i < 80; i++) {
            W[i] = rotl(W[i-3] ^ W[i-8] ^ W[i-14] ^ W[i-16], 1);
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if      (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d;           k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b&c)|(b&d)|(c&d);  k = 0x8F1BBCDCu; }
            else             { f = b ^ c ^ d;           k = 0xCA62C1D6u; }
            uint32_t t = rotl(a, 5) + f + e + k + W[i];
            e = d; d = c; c = rotl(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
};

static SHA1Class SHA1;
