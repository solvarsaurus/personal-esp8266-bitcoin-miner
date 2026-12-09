// Pure Stratum v1 / Bitcoin header logic. No Arduino types, so the same code
// builds on the host for test/test_stratum.cpp.
//
// Byte order used everywhere here: "internal" order, the bytes as SHA-256
// writes them. A hash or target is a 256-bit little-endian number, so
// byte [31] is the most significant byte.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define MAX_COINBASE_BYTES 1024
#define MAX_MERKLE_BRANCH  16

// Double SHA-256. rweather Crypto on the ESP8266, OpenSSL on the host.
void sha256d(const uint8_t* data, size_t len, uint8_t out[32]);

// Hex to bytes. Returns the byte count, or -1 for odd length, a non-hex
// character, or more than maxLen bytes.
int hexToBytes(const char* hex, uint8_t* out, size_t maxLen);

// root = sha256d(coinb1 + extranonce1 + extranonce2 + coinb2), then folded
// with each branch hash. All inputs are hex as the pool sends them.
// Returns false on bad hex or a coinbase over MAX_COINBASE_BYTES.
bool buildMerkleRoot(const char* coinb1, const char* extranonce1, const char* extranonce2,
                     const char* coinb2, const char* const* branch, size_t branchCount,
                     uint8_t root[32]);

// root = sha256d(root || branch[i]) for each i.
bool foldMerkleBranch(uint8_t root[32], const char* const* branch, size_t branchCount);

// 80-byte header from mining.notify fields. Nonce is left 0; use setNonce.
bool buildHeader(const char* version, const char* prevhash, const uint8_t merkleRoot[32],
                 const char* ntime, const char* nbits, uint8_t header[80]);

// Write the nonce into header bytes 76..79, little-endian. Submit it as "%08x".
void setNonce(uint8_t header[80], uint32_t nonce);

// target = diff-1 target (0x00000000FFFF0000...0000) / difficulty.
// Returns false for difficulty <= 0.
bool targetFromDifficulty(double difficulty, uint8_t target[32]);

// True if hash <= target (both little-endian 256-bit numbers).
bool hashMeetsTarget(const uint8_t hash[32], const uint8_t target[32]);

// "stratum+tcp://host" -> "host". Anything without "://" is returned as is.
const char* stripScheme(const char* url);
