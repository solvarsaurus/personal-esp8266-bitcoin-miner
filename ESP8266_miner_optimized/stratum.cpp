#include "stratum.h"
#include <string.h>

#ifdef ARDUINO
#include <SHA256.h>
void sha256d(const uint8_t* data, size_t len, uint8_t out[32]) {
  SHA256 h;
  uint8_t t[32];
  h.reset(); h.update(data, len); h.finalize(t, 32);
  h.reset(); h.update(t, 32);     h.finalize(out, 32);
}
#else
#include <openssl/sha.h>
void sha256d(const uint8_t* data, size_t len, uint8_t out[32]) {
  uint8_t t[32];
  SHA256(data, len, t);
  SHA256(t, 32, out);
}
#endif

static int nibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

int hexToBytes(const char* hex, uint8_t* out, size_t maxLen) {
  size_t n = strlen(hex);
  if (n % 2 || n / 2 > maxLen) return -1;
  for (size_t i = 0; i < n / 2; i++) {
    int hi = nibble(hex[2 * i]), lo = nibble(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return -1;
    out[i] = (uint8_t)(hi << 4 | lo);
  }
  return (int)(n / 2);
}

// Static, not on the stack: the ESP8266 stack is about 4 KB.
static uint8_t coinbase[MAX_COINBASE_BYTES];

bool buildMerkleRoot(const char* coinb1, const char* extranonce1, const char* extranonce2,
                     const char* coinb2, const char* const* branch, size_t branchCount,
                     uint8_t root[32]) {
  const char* parts[4] = { coinb1, extranonce1, extranonce2, coinb2 };
  size_t len = 0;
  for (int i = 0; i < 4; i++) {
    int n = hexToBytes(parts[i], coinbase + len, MAX_COINBASE_BYTES - len);
    if (n < 0) return false;
    len += n;
  }
  sha256d(coinbase, len, root);
  return foldMerkleBranch(root, branch, branchCount);
}

bool foldMerkleBranch(uint8_t root[32], const char* const* branch, size_t branchCount) {
  uint8_t buf[64];
  for (size_t i = 0; i < branchCount; i++) {
    memcpy(buf, root, 32);
    if (hexToBytes(branch[i], buf + 32, 32) != 32) return false;
    sha256d(buf, 64, root);
  }
  return true;
}

// Pool sends version, ntime, nbits as big-endian hex; the header holds them little-endian.
static bool putLE32(const char* hex, uint8_t* dst) {
  uint8_t b[4];
  if (hexToBytes(hex, b, 4) != 4) return false;
  for (int i = 0; i < 4; i++) dst[i] = b[3 - i];
  return true;
}

bool buildHeader(const char* version, const char* prevhash, const uint8_t merkleRoot[32],
                 const char* ntime, const char* nbits, uint8_t header[80]) {
  memset(header, 0, 80);
  // Stratum prevhash is the internal byte order with each 4-byte word byte-swapped.
  uint8_t p[32];
  if (hexToBytes(prevhash, p, 32) != 32) return false;
  for (int i = 0; i < 32; i++) header[4 + i] = p[(i & ~3) + 3 - (i & 3)];
  memcpy(header + 36, merkleRoot, 32);
  return putLE32(version, header) && putLE32(ntime, header + 68) && putLE32(nbits, header + 72);
}

void setNonce(uint8_t header[80], uint32_t nonce) {
  for (int i = 0; i < 4; i++) header[76 + i] = (uint8_t)(nonce >> (8 * i));
}

// Same method as cpuminer's diff_to_target: put 0xFFFF0000 / diff in 32-bit word k,
// where k starts at 6 (diff-1 = 0xFFFF0000 << 192) and drops one word per 2^32 of diff.
bool targetFromDifficulty(double difficulty, uint8_t target[32]) {
  if (!(difficulty > 0)) return false;
  int k = 6;
  for (; k > 0 && difficulty > 1.0; k--) difficulty /= 4294967296.0;
  double m = 4294901760.0 / difficulty;
  if (m >= 18446744073709551615.0) {  // easier than the largest target: allow every hash
    memset(target, 0xff, 32);
    return true;
  }
  uint64_t v = (uint64_t)m;
  memset(target, 0, 32);
  for (int i = 0; i < 8 && 4 * k + i < 32; i++) target[4 * k + i] = (uint8_t)(v >> (8 * i));
  return true;
}

bool hashMeetsTarget(const uint8_t hash[32], const uint8_t target[32]) {
  for (int i = 31; i >= 0; i--) {
    if (hash[i] != target[i]) return hash[i] < target[i];
  }
  return true;
}

const char* stripScheme(const char* url) {
  const char* p = strstr(url, "://");
  return p ? p + 3 : url;
}
