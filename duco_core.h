/* duco_core.h - hardware-independent DUCO-S1A logic.
 * Shared by main.c (firmware) and test/host_test.c (CI smoke test).
 * Define DUCO_TIMEOUT_START()/DUCO_TIMEOUT_EXPIRED() before including to
 * enable a job timeout; by default there is none. */
#pragma once
#include <stdint.h>

#ifndef DUCO_TIMEOUT_START
#define DUCO_TIMEOUT_START()   ((void)0)
#define DUCO_TIMEOUT_EXPIRED() (0)
#endif

#define SHA1_HASH_LEN   20
#define ROTL32(b, w)    (((w) << (b)) | ((w) >> (32 - (b))))

// HEX LUT
static const uint8_t hex_lut[256] = {
    ['0']=0, ['1']=1, ['2']=2, ['3']=3, ['4']=4,
    ['5']=5, ['6']=6, ['7']=7, ['8']=8, ['9']=9,
    ['a']=10,['b']=11,['c']=12,['d']=13,['e']=14,['f']=15,
    ['A']=10,['B']=11,['C']=12,['D']=13,['E']=14,['F']=15,
};

// Hex parse with LUT
static void hex_to_words(const char *hex, uint32_t words[5]) {
    for (int w=0; w<5; w++) {
        const uint8_t *s = (const uint8_t *)(hex + w*8);
        words[w] = ((uint32_t)(hex_lut[s[0]]<<4 | hex_lut[s[1]]) << 24) |
                   ((uint32_t)(hex_lut[s[2]]<<4 | hex_lut[s[3]]) << 16) |
                   ((uint32_t)(hex_lut[s[4]]<<4 | hex_lut[s[5]]) << 8)  |
                    (uint32_t)(hex_lut[s[6]]<<4 | hex_lut[s[7]]);
    }
}

// Fast decimal conversion (no division) - sửa buffer 11 byte
static uint8_t uint32_to_dec_fast(uint32_t num, char *buf) {
    static const uint32_t pow10[] = {
        1000000000, 100000000, 10000000, 1000000,
        100000, 10000, 1000, 100, 10, 1
    };
    uint8_t len = 0;
    uint8_t started = 0;
    for (int i = 0; i < 10; i++) {
        uint32_t p = pow10[i];
        uint8_t digit = 0;
        while (num >= p) {
            num -= p;
            digit++;
        }
        if (digit > 0 || started || i == 9) {
            buf[len++] = '0' + digit;
            started = 1;
        }
    }
    return len;
}

// SHA1 transform (16-word buffer)
static void sha1_transform(uint32_t state[5], const uint8_t block[64]) {
    uint32_t w[16];
    for (int i=0; i<16; i++) {
        w[i] = ((uint32_t)block[i*4]<<24) | ((uint32_t)block[i*4+1]<<16) |
               ((uint32_t)block[i*4+2]<<8)  | ((uint32_t)block[i*4+3]);
    }
    uint32_t a=state[0], b=state[1], c=state[2], d=state[3], e=state[4], t;
    for (int i=0; i<80; i++) {
        uint32_t wval;
        if (i < 16) wval = w[i];
        else {
            wval = ROTL32(1, w[(i-3)&0xF] ^ w[(i-8)&0xF] ^ w[(i-14)&0xF] ^ w[(i-16)&0xF]);
            w[i & 0xF] = wval;
        }
        if (i < 20)
            t = ROTL32(5,a) + ((b&c)|((~b)&d)) + e + wval + 0x5A827999u;
        else if (i < 40)
            t = ROTL32(5,a) + (b^c^d) + e + wval + 0x6ED9EBA1u;
        else if (i < 60)
            t = ROTL32(5,a) + ((b&c)|(b&d)|(c&d)) + e + wval + 0x8F1BBCDCu;
        else
            t = ROTL32(5,a) + (b^c^d) + e + wval + 0xCA62C1D6u;
        e=d; d=c; c=ROTL32(30,b); b=a; a=t;
    }
    state[0]+=a; state[1]+=b; state[2]+=c; state[3]+=d; state[4]+=e;
}

// DUCO-S1A hash (single block) - buffer 11 byte an toàn
static void ducos1a_hash(const char *prevHash, uint32_t nonce, uint32_t output[5]) {
    uint8_t block[64];
    uint32_t state[5] = {0x67452301u,0xEFCDAB89u,0x98BADCFEu,0x10325476u,0xC3D2E1F0u};

    for (int i=0; i<40; i++) block[i] = (uint8_t)prevHash[i];
    char nonce_str[11];   // <<< TĂNG LÊN 11
    uint8_t nonce_len = uint32_to_dec_fast(nonce, nonce_str);
    for (int i=0; i<nonce_len; i++) block[40+i] = nonce_str[i];
    uint8_t total = 40 + nonce_len;

    block[total] = 0x80;
    for (int i=total+1; i<56; i++) block[i] = 0x00;
    uint32_t bitLen = (uint32_t)total * 8;
    block[56]=0; block[57]=0; block[58]=0; block[59]=0;
    block[60]=(uint8_t)(bitLen>>24); block[61]=(uint8_t)(bitLen>>16);
    block[62]=(uint8_t)(bitLen>>8);  block[63]=(uint8_t)(bitLen);

    sha1_transform(state, block);
    for (int i=0; i<5; i++) output[i] = state[i];
}

// Mine loop with timeout
static int ducos1a_mine(const char *prevHash, const uint32_t target[5],
                         uint32_t maxNonce, uint32_t *foundNonce) {
    DUCO_TIMEOUT_START();
    for (uint32_t n=0; n<maxNonce; n++) {
        if ((n & 0x3FF) == 0) {
            if (DUCO_TIMEOUT_EXPIRED()) return 0;
        }
        uint32_t hash[5];
        ducos1a_hash(prevHash, n, hash);
        if (hash[0]==target[0] && hash[1]==target[1] && hash[2]==target[2] &&
            hash[3]==target[3] && hash[4]==target[4]) {
            *foundNonce = n;
            return 1;
        }
    }
    return 0;
}

// Writes val as a base-2 string (no leading zeros, "0" for 0); returns length.
// Duino-Coin AVR protocol sends nonce and time in binary.
static uint8_t duco_binary_str(uint32_t val, char *buf) {
    uint8_t len = 0;
    if (val == 0) { buf[0] = '0'; return 1; }
    uint32_t mask = 1u << 31;
    while (mask && !(val & mask)) mask >>= 1;
    while (mask) { buf[len++] = (val & mask) ? '1' : '0'; mask >>= 1; }
    return len;
}
