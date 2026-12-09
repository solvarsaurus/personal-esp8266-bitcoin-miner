// Host test for stratum.cpp. Run: ./test.sh
// Vectors: Bitcoin blocks 0 and 1 (public chain data). Each block vector
// checks itself: a wrong field cannot give the known block hash or merkle root.
#include "../ESP8266_miner_optimized/stratum.h"
#include <openssl/sha.h>
#include <stdio.h>
#include <string.h>

static int fails = 0, passes = 0;
#define CHECK(cond) do { if (cond) passes++; else { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

// Display hex (as block explorers show it) -> internal byte order (reversed).
static void displayToInternal(const char* hex, uint8_t out[32]) {
  uint8_t b[32];
  hexToBytes(hex, b, 32);
  for (int i = 0; i < 32; i++) out[i] = b[31 - i];
}

// Genesis coinbase transaction, raw.
static const char* GENESIS_CB =
  "01000000010000000000000000000000000000000000000000000000000000000000000000ffffffff"
  "4d04ffff001d0104455468652054696d65732030332f4a616e2f32303039204368616e63656c6c6f72"
  "206f6e206272696e6b206f66207365636f6e64206261696c6f757420666f722062616e6b73ffffffff"
  "0100f2052a01000000434104678afdb0fe5548271967f1a67130b7105cd6a828e03909a67962e0ea1f"
  "61deb649f6bc3f4cef38c4f35504e51ec112de5c384df7ba0b8d578a4c702b6bf11d5fac00000000";
static const char* GENESIS_MERKLE = "4a5e1e4baab89f3a32518a88c31bc87f618f76673e2cc77ab2127b7afdeda33b";
static const char* GENESIS_HASH   = "000000000019d6689c085ae165831e934ff763ae46a2a6c172b3f1b60a8ce26f";

static void test_hex() {
  uint8_t b[4];
  CHECK(hexToBytes("00ff10Ab", b, 4) == 4 && b[0] == 0x00 && b[1] == 0xff && b[2] == 0x10 && b[3] == 0xab);
  CHECK(hexToBytes("abc", b, 4) == -1);       // odd length
  CHECK(hexToBytes("zz", b, 4) == -1);        // not hex
  CHECK(hexToBytes("0011223344", b, 4) == -1); // too long for buffer
}

static void test_coinbase_and_merkle() {
  // Split the genesis coinbase into coinb1 | extranonce1 | extranonce2 | coinb2,
  // the way a pool would. Empty branch = coinbase is the only transaction.
  char cb1[400], en1[9], en2[5];
  const char* cb2;
  size_t at = 84;                     // just after the scriptSig length byte (0x4d)
  memcpy(cb1, GENESIS_CB, at); cb1[at] = 0;
  memcpy(en1, GENESIS_CB + at, 8); en1[8] = 0;
  memcpy(en2, GENESIS_CB + at + 8, 4); en2[4] = 0;
  cb2 = GENESIS_CB + at + 12;
  uint8_t root[32], want[32];
  displayToInternal(GENESIS_MERKLE, want);
  CHECK(buildMerkleRoot(cb1, en1, en2, cb2, NULL, 0, root));
  CHECK(memcmp(root, want, 32) == 0);

  // Same coinbase with a one-hash branch. No block vector here that I can
  // reproduce with certainty, so the expected value is built from first
  // principles: root = sha256d(coinbase txid || branch[0]).
  {
    uint8_t buf[64], t[32], expect[32];
    memcpy(buf, want, 32); memset(buf + 32, 0x44, 32);
    SHA256(buf, 64, t); SHA256(t, 32, expect);
    const char* br1[] = { "4444444444444444444444444444444444444444444444444444444444444444" };
    CHECK(buildMerkleRoot(cb1, en1, en2, cb2, br1, 1, root));
    CHECK(memcmp(root, expect, 32) == 0);
  }

  // Two-level branch, built from first principles with OpenSSL here:
  // root = H(H(cb || b0) || b1), H = double SHA-256.
  uint8_t r[32], b0[32], b1[32], buf[64], t[32], expect[32];
  memset(r, 0x11, 32); memset(b0, 0x22, 32); memset(b1, 0x33, 32);
  memcpy(buf, r, 32); memcpy(buf + 32, b0, 32); SHA256(buf, 64, t); SHA256(t, 32, expect);
  memcpy(buf, expect, 32); memcpy(buf + 32, b1, 32); SHA256(buf, 64, t); SHA256(t, 32, expect);
  const char* br2[] = {
    "2222222222222222222222222222222222222222222222222222222222222222",
    "3333333333333333333333333333333333333333333333333333333333333333" };
  CHECK(foldMerkleBranch(r, br2, 2));
  CHECK(memcmp(r, expect, 32) == 0);

  // Oversize coinbase is refused, not written past a buffer.
  static char huge[5000];
  memset(huge, 'a', sizeof(huge) - 1);
  CHECK(!buildMerkleRoot(huge, "", "", "", NULL, 0, root));
}

// prevhash in Stratum form: the display hash with its 8-hex-char words in reverse order.
static void test_header_genesis() {
  uint8_t merkle[32], header[80], hash[32], want[32];
  displayToInternal(GENESIS_MERKLE, merkle);
  CHECK(buildHeader("00000001",
        "0000000000000000000000000000000000000000000000000000000000000000",
        merkle, "495fab29", "1d00ffff", header));
  setNonce(header, 2083236893);
  sha256d(header, 80, hash);
  displayToInternal(GENESIS_HASH, want);
  CHECK(memcmp(hash, want, 32) == 0);
}

static void test_header_block1() {
  // Block 1: prev = genesis hash (non-zero, so the word order is tested).
  uint8_t merkle[32], header[80], hash[32], want[32];
  displayToInternal("0e3e2357e806b6cdb1f70b54c3a3a17b6714ee1f0e68bebb44a74b1efd512098", merkle);
  CHECK(buildHeader("00000001",
        "0a8ce26f72b3f1b646a2a6c14ff763ae65831e939c085ae10019d66800000000",
        merkle, "4966bc61", "1d00ffff", header));
  setNonce(header, 2573394689u);
  sha256d(header, 80, hash);
  displayToInternal("00000000839a8e6886ab5951d76f411475428afc90947ee320161bbf18eb6048", want);
  CHECK(memcmp(hash, want, 32) == 0);
}

static void test_targets() {
  uint8_t t[32], hash[32];
  // Difficulty 1 target = 0x00000000FFFF0000...0000, stored little-endian:
  // bytes 26 and 27 are 0xFF, all others 0.
  CHECK(targetFromDifficulty(1.0, t));
  uint8_t d1[32] = {0}; d1[26] = 0xff; d1[27] = 0xff;
  CHECK(memcmp(t, d1, 32) == 0);
  // Difficulty 2 = diff-1 target / 2 = 0x7FFF8000 << 192.
  CHECK(targetFromDifficulty(2.0, t));
  uint8_t d2[32] = {0}; d2[24] = 0x00; d2[25] = 0x80; d2[26] = 0xff; d2[27] = 0x7f;
  CHECK(memcmp(t, d2, 32) == 0);
  CHECK(!targetFromDifficulty(0.0, t));
  CHECK(!targetFromDifficulty(-1.0, t));

  // Genesis hash = 0x000000000019d668..., diff-1 = 0x00000000ffff0000...
  // 0xffff0000 / 0x0019d668 is about 2536, so it meets diff 2000, not diff 3000.
  displayToInternal(GENESIS_HASH, hash);
  targetFromDifficulty(1.0, t);    CHECK(hashMeetsTarget(hash, t));
  targetFromDifficulty(2000.0, t); CHECK(hashMeetsTarget(hash, t));
  targetFromDifficulty(3000.0, t); CHECK(!hashMeetsTarget(hash, t));

  // Edges: equal meets, one above does not. Most significant byte is [31].
  memcpy(hash, d1, 32);
  CHECK(hashMeetsTarget(hash, d1));
  hash[0] = 1;
  CHECK(!hashMeetsTarget(hash, d1));
  memset(hash, 0, 32); hash[28] = 1;   // above diff-1 in a high byte, below in low bytes
  CHECK(!hashMeetsTarget(hash, d1));
}

static void test_strip_scheme() {
  CHECK(strcmp(stripScheme("stratum+tcp://pool.example.com"), "pool.example.com") == 0);
  CHECK(strcmp(stripScheme("pool.example.com"), "pool.example.com") == 0);
}

int main() {
  test_hex();
  test_coinbase_and_merkle();
  test_header_genesis();
  test_header_block1();
  test_targets();
  test_strip_scheme();
  printf("%d passed, %d failed\n", passes, fails);
  return fails ? 1 : 0;
}
