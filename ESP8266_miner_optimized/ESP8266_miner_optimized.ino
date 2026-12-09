// ESP8266 Stratum v1 learning miner. It will not earn: see README.md.
// Protocol logic lives in stratum.h / stratum.cpp and is tested on the host (./test.sh).
#include <ESP8266WiFi.h>
#include <WiFiManager.h>
#include <EEPROM.h>
#include <ArduinoJson.h>
#include <WiFiClient.h>
#include "stratum.h"

#define CONFIG_MAGIC 0x4D494E32UL   // change it when MinerConfig changes
#define AP_NAME "ESP8266-Miner-Setup"

struct MinerConfig {
  uint32_t magic;
  char poolUrl[64];
  uint16_t poolPort;
  char poolPassword[32];
  char btcWallet[64];
};

struct MiningJob {
  char id[64];
  char ntime[9];
  uint8_t header[80];   // built once per job; only the nonce changes
  uint32_t nonce;
  bool active;
};

MinerConfig config;
MiningJob job;
WiFiClient poolClient;
char portalPassword[16];
char extranonce1[33];   // hex, from the mining.subscribe reply
char extranonce2[17];   // hex, extranonce2_size bytes of zero
uint8_t target[32];     // share target, little-endian (see stratum.h)
double poolDifficulty = 1.0;
unsigned long totalHashes = 0;
unsigned long acceptedShares = 0;
unsigned long rejectedShares = 0;
unsigned long miningStartTime = 0;

char line[4096];        // one pool message; a long merkle branch makes notify lines big
size_t lineLen = 0;
bool lineTooLong = false;
StaticJsonDocument<2048> doc;   // zero-copy parse: strings stay in line[]

WiFiManagerParameter custom_pool_url("pool", "Pool host", "stratum+tcp://pool.example.com", 63);
WiFiManagerParameter custom_pool_port("port", "Pool port", "3333", 5);
WiFiManagerParameter custom_pool_pass("poolpass", "Pool password", "x", 31);
WiFiManagerParameter custom_btc_wallet("wallet", "Your BTC address (required)", "", 63);

bool configReady() {
  return config.poolUrl[0] && config.poolPort && config.btcWallet[0];
}

void setup() {
  Serial.begin(115200);
  Serial.println("\n=== ESP8266 Stratum learning miner ===");

  EEPROM.begin(512);
  loadConfig();

  // Per-device portal password. Chip ID = last 3 bytes of the MAC.
  snprintf(portalPassword, sizeof(portalPassword), "miner-%06x", (unsigned)ESP.getChipId());
  Serial.printf("Setup network: %s  password: %s\n", AP_NAME, portalPassword);

  WiFiManager wm;
  wm.addParameter(&custom_pool_url);
  wm.addParameter(&custom_pool_port);
  wm.addParameter(&custom_pool_pass);
  wm.addParameter(&custom_btc_wallet);
  wm.setSaveParamsCallback(saveParamsCallback);
  wm.setConfigPortalTimeout(300);

  // No wallet yet: always open the setup page, never mine.
  bool ok = configReady() ? wm.autoConnect(AP_NAME, portalPassword)
                          : wm.startConfigPortal(AP_NAME, portalPassword);
  if (!ok || !configReady()) {
    Serial.println("Pool host, port and wallet must be set. Restarting into setup.");
    delay(1000);
    ESP.restart();
  }

  Serial.print("WiFi connected, IP: ");
  Serial.println(WiFi.localIP());
  miningStartTime = millis();
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.reconnect();
    delay(5000);
    return;
  }
  handleStratum();
  if (job.active) mine();
  printStats();
}

void saveParamsCallback() {
  strlcpy(config.poolUrl, custom_pool_url.getValue(), sizeof(config.poolUrl));
  long port = atol(custom_pool_port.getValue());
  config.poolPort = (port > 0 && port < 65536) ? port : 0;
  strlcpy(config.poolPassword, custom_pool_pass.getValue(), sizeof(config.poolPassword));
  strlcpy(config.btcWallet, custom_btc_wallet.getValue(), sizeof(config.btcWallet));
  config.magic = CONFIG_MAGIC;
  EEPROM.put(0, config);
  EEPROM.commit();
}

void loadConfig() {
  EEPROM.get(0, config);
  bool ok = config.magic == CONFIG_MAGIC &&
            memchr(config.poolUrl, 0, sizeof(config.poolUrl)) &&
            memchr(config.poolPassword, 0, sizeof(config.poolPassword)) &&
            memchr(config.btcWallet, 0, sizeof(config.btcWallet));
  if (!ok) {
    memset(&config, 0, sizeof(config));   // empty wallet: setup page opens
    strlcpy(config.poolPassword, "x", sizeof(config.poolPassword));
  }
}

void sendRequest(int id, const char* method, const char* const* params, int count) {
  StaticJsonDocument<512> req;
  req["id"] = id;
  req["method"] = method;
  JsonArray p = req.createNestedArray("params");
  for (int i = 0; i < count; i++) p.add(params[i]);
  serializeJson(req, poolClient);
  poolClient.print('\n');
}

void handleStratum() {
  static unsigned long lastConnect = 0;

  if (!poolClient.connected()) {
    job.active = false;
    extranonce1[0] = 0;
    if (millis() - lastConnect < 5000) return;
    lastConnect = millis();
    const char* host = stripScheme(config.poolUrl);
    Serial.printf("Connecting to %s:%u\n", host, config.poolPort);
    if (!poolClient.connect(host, config.poolPort)) return;
    Serial.println("Connected to pool");
    lineLen = 0;
    lineTooLong = false;
    poolDifficulty = 1.0;               // Stratum default until mining.set_difficulty
    targetFromDifficulty(poolDifficulty, target);
    const char* p[] = { "ESP8266Miner/4.0" };
    sendRequest(1, "mining.subscribe", p, 1);
    return;
  }

  while (poolClient.available()) {
    char c = poolClient.read();
    if (c != '\n') {
      if (lineLen < sizeof(line) - 1) line[lineLen++] = c;
      else lineTooLong = true;
      continue;
    }
    line[lineLen] = 0;
    if (lineTooLong) Serial.println("Pool message too long, dropped");
    else handleMessage(line);
    lineLen = 0;
    lineTooLong = false;
  }
}

void handleMessage(char* msg) {
  DeserializationError err = deserializeJson(doc, msg);
  if (err) {
    Serial.printf("Bad JSON from pool: %s\n", err.c_str());
    return;
  }
  const char* method = doc["method"] | "";
  int id = doc["id"] | 0;

  if (!strcmp(method, "mining.notify")) {
    onNotify(doc["params"]);
  } else if (!strcmp(method, "mining.set_difficulty")) {
    double d = doc["params"][0] | 0.0;
    if (targetFromDifficulty(d, target)) {
      poolDifficulty = d;
      Serial.printf("Pool difficulty: %g\n", d);
    }
  } else if (id == 1) {
    onSubscribeReply(doc["result"]);
  } else if (id == 2) {
    Serial.println(doc["result"] == true ? "Authorized" : "Authorization failed");
  } else if (id == 4) {
    if (doc["result"] == true) {
      acceptedShares++;
      Serial.println("Share accepted");
    } else {
      rejectedShares++;
      Serial.println("Share rejected");
    }
  }
}

// result = [subscriptions, extranonce1, extranonce2_size]
void onSubscribeReply(JsonArray result) {
  const char* en1 = result[1] | "";
  int en2Size = result[2] | 0;
  if (!en1[0] || strlen(en1) >= sizeof(extranonce1) || en2Size < 1 || en2Size > 8) {
    Serial.println("Bad subscribe reply, disconnecting");
    poolClient.stop();
    return;
  }
  strlcpy(extranonce1, en1, sizeof(extranonce1));
  // One fixed extranonce2 is enough: each job has its own job id, and a job
  // is dropped when its nonce space runs out (about 99 days at 500 H/s).
  memset(extranonce2, '0', 2 * en2Size);
  extranonce2[2 * en2Size] = 0;
  const char* p[] = { config.btcWallet, config.poolPassword };
  sendRequest(2, "mining.authorize", p, 2);
}

// params = [job_id, prevhash, coinb1, coinb2, merkle_branch, version, nbits, ntime, clean_jobs]
void onNotify(JsonArray params) {
  if (!extranonce1[0]) return;   // no subscribe reply yet
  const char* f[8];
  for (int i = 0; i < 8; i++) f[i] = (i == 4) ? "" : params[i].as<const char*>();
  JsonArray branchJson = params[4];
  bool ok = params.size() >= 8 && !branchJson.isNull() && branchJson.size() <= MAX_MERKLE_BRANCH;
  for (int i = 0; i < 8 && ok; i++) ok = f[i] != NULL;
  ok = ok && strlen(f[0]) < sizeof(job.id) && strlen(f[7]) == 8;

  const char* branch[MAX_MERKLE_BRANCH];
  size_t n = 0;
  if (ok) {
    for (JsonVariant v : branchJson) {
      branch[n] = v.as<const char*>();
      if (!branch[n++]) ok = false;
    }
  }
  uint8_t root[32];
  ok = ok && buildMerkleRoot(f[2], extranonce1, extranonce2, f[3], branch, n, root)
          && buildHeader(f[5], f[1], root, f[7], f[6], job.header);
  if (!ok) {
    job.active = false;
    Serial.println("Bad mining.notify, job ignored");
    return;
  }
  strlcpy(job.id, f[0], sizeof(job.id));
  strlcpy(job.ntime, f[7], sizeof(job.ntime));
  job.nonce = 0;
  job.active = true;
  Serial.printf("New job %s\n", job.id);
}

void mine() {
  uint8_t hash[32];
  for (int i = 0; i < 256 && job.active; i++) {
    setNonce(job.header, job.nonce);
    sha256d(job.header, 80, hash);
    totalHashes++;
    if (hashMeetsTarget(hash, target)) submitShare(job.nonce);
    if (++job.nonce == 0) {
      job.active = false;
      Serial.println("Nonce space done, waiting for the next job");
    }
    if (i % 64 == 0) yield();
  }
}

void submitShare(uint32_t nonce) {
  char nonceHex[9];
  snprintf(nonceHex, sizeof(nonceHex), "%08x", (unsigned)nonce);  // big-endian hex of the value
  const char* p[] = { config.btcWallet, job.id, extranonce2, job.ntime, nonceHex };
  sendRequest(4, "mining.submit", p, 5);
  Serial.printf("Share found, nonce %s, submitted\n", nonceHex);
}

void printStats() {
  static unsigned long lastUpdate = 0;
  if (millis() - lastUpdate < 10000) return;
  lastUpdate = millis();
  float elapsed = (millis() - miningStartTime) / 1000.0;
  Serial.printf("Stats: %.0f H/s | hashes: %lu | accepted/rejected: %lu/%lu | pool difficulty: %g\n",
                elapsed > 0 ? totalHashes / elapsed : 0.0, totalHashes,
                acceptedShares, rejectedShares, poolDifficulty);
}
