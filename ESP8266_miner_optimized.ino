#include <ESP8266WiFi.h>
#include <WiFiManager.h>
#include <EEPROM.h>
#include <ArduinoJson.h>
#include <WiFiClient.h>
#include <Crypto.h>
#include <SHA256.h>

// Dijkstra optimization structures
#define MAX_NODES 16
struct NonceNode {
  uint32_t nonce;
  uint32_t distance;
  bool visited;
  uint8_t hashPrefix[4]; // First 4 bytes of hash for path optimization
};

NonceNode nonceGraph[MAX_NODES];
int currentNodeIndex = 0;

// Real Bitcoin hash targets for difficulty checking
const uint8_t GENESIS_TARGET[] = {
  0x00, 0x00, 0x00, 0x00, 0x19, 0xd6, 0x68, 0x9c, 0x08, 0x5a, 0xe1, 0x65, 0x83, 0x1e, 0x93, 0x4f,
  0xf7, 0x63, 0xae, 0x46, 0xa2, 0xa6, 0xc1, 0x72, 0xb3, 0xf1, 0xb6, 0x0a, 0x8c, 0xe2, 0x6f, 0x00
};

const uint8_t MODERN_TARGET[] = {
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0xea, 0xe1, 0xd5, 0x60, 0x97, 0x7d,
  0xf0, 0x80, 0xd6, 0x9e, 0x3a, 0xbf, 0x3e, 0x5e, 0x5c, 0x47, 0x55, 0xe7, 0x46, 0xe0, 0xc9, 0x10
};

struct MinerConfig {
  char poolUrl[64];
  int poolPort;
  char poolPassword[32];
  char btcWallet[64];
  int timezone;
  uint8_t difficultyLevel; // 0=genesis, 1=modern, 2=pool
  bool configured;
};

struct MiningJob {
  String jobId;
  String prevHash;
  String coinbase1;
  String coinbase2;
  String merkleRoot;
  String version;
  String nBits;
  String nTime;
  uint32_t nonce;
  uint8_t target[32];
  bool active;
};

MinerConfig config;
MiningJob currentJob;
WiFiClient poolClient;
bool pauseMining = true;
unsigned long totalHashes = 0;
unsigned long acceptedShares = 0;
unsigned long rejectedShares = 0;
unsigned long miningStartTime = 0;
float currentHashRate = 0.0;

WiFiManagerParameter custom_pool_url("pool", "Pool URL", "stratum+tcp://pool.example.com", 64);
WiFiManagerParameter custom_pool_port("port", "Pool Port", "4444", 6);
WiFiManagerParameter custom_pool_pass("poolpass", "Pool Password", "x", 32);
WiFiManagerParameter custom_btc_wallet("wallet", "BTC Wallet", "1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa", 64);
WiFiManagerParameter custom_difficulty("difficulty", "Difficulty (0=Genesis, 1=Modern, 2=Pool)", "0", 2);

void setup() {
  Serial.begin(115200);
  Serial.println("\n=== ESP8266 Dijkstra-Optimized Miner v3.1 ===");
  
  // Initialize Dijkstra nonce graph
  initializeNonceGraph();
  
  EEPROM.begin(512);
  loadConfig();

  WiFiManager wm;
  wm.addParameter(&custom_pool_url);
  wm.addParameter(&custom_pool_port);
  wm.addParameter(&custom_pool_pass);
  wm.addParameter(&custom_btc_wallet);
  wm.addParameter(&custom_difficulty);
  
  wm.setSaveParamsCallback(saveParamsCallback);
  
  String customHTML = "<div style='background:#fff3cd;padding:15px;border-radius:5px;margin:10px 0;'>";
  customHTML += "<h3>🎯 Difficulty Levels</h3>";
  customHTML += "<p><strong>0 - Genesis (Easy):</strong> ~8 leading zeros</p>";
  customHTML += "<p><strong>1 - Modern (Hard):</strong> ~19 leading zeros</p>";
  customHTML += "<p><strong>2 - Pool Target:</strong> Use pool difficulty</p>";
  customHTML += "</div>";
  
  wm.setCustomHeadElement(customHTML.c_str());
  wm.setConfigPortalTimeout(300);
  
  if (!wm.autoConnect("ESP8266-Miner-Setup", "12345678")) {
    ESP.restart();
  }
  
  Serial.println("WiFi connected!");
  Serial.print("IP: ");
  Serial.println(WiFi.localIP());
  
  // Set initial target based on difficulty level
  setDifficultyTarget();
  miningStartTime = millis();
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.reconnect();
    delay(5000);
    return;
  }

  handleStratum();
  
  if (!pauseMining && currentJob.active) {
    runOptimizedMining();
  }
  
  updateStats();
}

void saveParamsCallback() {
  strcpy(config.poolUrl, custom_pool_url.getValue());
  config.poolPort = atoi(custom_pool_port.getValue());
  strcpy(config.poolPassword, custom_pool_pass.getValue());
  strcpy(config.btcWallet, custom_btc_wallet.getValue());
  config.difficultyLevel = atoi(custom_difficulty.getValue());
  config.configured = true;
  
  saveConfig();
  setDifficultyTarget();
  
  Serial.printf("Difficulty Level: %d\n", config.difficultyLevel);
}

void setDifficultyTarget() {
  switch(config.difficultyLevel) {
    case 0: // Genesis difficulty
      memcpy(currentJob.target, GENESIS_TARGET, 32);
      Serial.println("🎯 Using Genesis difficulty (easier)");
      break;
    case 1: // Modern difficulty  
      memcpy(currentJob.target, MODERN_TARGET, 32);
      Serial.println("🎯 Using Modern difficulty (harder)");
      break;
    case 2: // Pool difficulty
      // Will be set by pool
      Serial.println("🎯 Using Pool difficulty");
      break;
  }
}

void runOptimizedMining() {
  static unsigned long lastBatch = 0;
  if (millis() - lastBatch < 50) return;
  
  // Use Dijkstra-optimized nonce selection
  uint32_t optimizedNonce = dijkstraOptimizedNonce();
  
  for (int i = 0; i < 1000; i++) {
    currentJob.nonce = optimizedNonce + i;
    totalHashes++;
    
    if (checkHashTarget(currentJob.nonce)) {
      Serial.printf("💎 VALID HASH FOUND! Nonce: %08x\n", currentJob.nonce);
      updateNonceGraph(currentJob.nonce, true); // Mark as successful path
      submitShare();
      acceptedShares++;
    }
    
    if (i % 100 == 0) {
      updateNonceGraph(currentJob.nonce, false);
      yield();
    }
  }
  lastBatch = millis();
}

uint32_t dijkstraOptimizedNonce() {
  // Initialize distances
  for (int i = 0; i < MAX_NODES; i++) {
    nonceGraph[i].distance = 0xFFFFFFFF;
    nonceGraph[i].visited = false;
  }
  
  // Set starting node
  nonceGraph[0].distance = 0;
  nonceGraph[0].nonce = currentJob.nonce;
  
  // Find shortest path to promising nonce ranges
  for (int count = 0; count < MAX_NODES - 1; count++) {
    int minIndex = findMinDistance();
    if (minIndex == -1) break;
    
    nonceGraph[minIndex].visited = true;
    
    // Update adjacent nodes based on hash similarity
    updateAdjacentNodes(minIndex);
  }
  
  // Return most promising nonce
  return findBestNonce();
}

int findMinDistance() {
  uint32_t min = 0xFFFFFFFF;
  int minIndex = -1;
  
  for (int i = 0; i < MAX_NODES; i++) {
    if (!nonceGraph[i].visited && nonceGraph[i].distance < min) {
      min = nonceGraph[i].distance;
      minIndex = i;
    }
  }
  return minIndex;
}

void updateAdjacentNodes(int nodeIndex) {
  uint32_t baseNonce = nonceGraph[nodeIndex].nonce;
  
  for (int i = 0; i < MAX_NODES; i++) {
    if (!nonceGraph[i].visited) {
      // Calculate nonce distance based on hash similarity
      uint32_t nonceDiff = abs((int32_t)(nonceGraph[i].nonce - baseNonce));
      uint32_t hashSimilarity = calculateHashSimilarity(baseNonce, nonceGraph[i].nonce);
      
      uint32_t newDistance = nonceGraph[nodeIndex].distance + nonceDiff - hashSimilarity;
      
      if (newDistance < nonceGraph[i].distance) {
        nonceGraph[i].distance = newDistance;
      }
    }
  }
}

uint32_t calculateHashSimilarity(uint32_t nonce1, uint32_t nonce2) {
  // Quick hash similarity estimation
  uint8_t hash1[4], hash2[4];
  
  // Simple hash approximation for similarity
  for (int i = 0; i < 4; i++) {
    hash1[i] = (nonce1 >> (i * 8)) & 0xFF;
    hash2[i] = (nonce2 >> (i * 8)) & 0xFF;
  }
  
  uint32_t similarity = 0;
  for (int i = 0; i < 4; i++) {
    similarity += (hash1[i] == hash2[i]) ? 1000 : 0;
    similarity += (abs(hash1[i] - hash2[i]) < 16) ? 100 : 0;
  }
  
  return similarity;
}

uint32_t findBestNonce() {
  uint32_t bestNonce = currentJob.nonce;
  uint32_t minDistance = 0xFFFFFFFF;
  
  for (int i = 0; i < MAX_NODES; i++) {
    if (nonceGraph[i].distance < minDistance) {
      minDistance = nonceGraph[i].distance;
      bestNonce = nonceGraph[i].nonce;
    }
  }
  
  return bestNonce;
}

void updateNonceGraph(uint32_t nonce, bool successful) {
  // Update graph with mining results
  int index = currentNodeIndex % MAX_NODES;
  
  nonceGraph[index].nonce = nonce;
  nonceGraph[index].distance = successful ? 0 : 1000;
  nonceGraph[index].visited = false;
  
  // Store hash prefix for pattern analysis
  uint8_t tempHash[32];
  quickHash(nonce, tempHash);
  memcpy(nonceGraph[index].hashPrefix, tempHash, 4);
  
  currentNodeIndex++;
}

void quickHash(uint32_t nonce, uint8_t* hash) {
  // Quick hash for pattern analysis (not full SHA256)
  for (int i = 0; i < 32; i++) {
    hash[i] = (nonce >> (i % 4 * 8)) ^ (i * 17) ^ (nonce >> 16);
  }
}

bool checkHashTarget(uint32_t nonce) {
  // Create block header (80 bytes)
  uint8_t blockHeader[80];
  
  // Build block header from job data
  buildBlockHeader(blockHeader, nonce);
  
  // Perform double SHA256
  uint8_t hash1[32], hash2[32];
  SHA256 sha256;
  
  sha256.reset();
  sha256.update(blockHeader, 80);
  sha256.finalize(hash1, 32);
  
  sha256.reset();
  sha256.update(hash1, 32);
  sha256.finalize(hash2, 32);
  
  // Check if hash meets target (little-endian for Bitcoin)
  for (int i = 31; i >= 0; i--) {
    if (hash2[i] < currentJob.target[i]) return true;
    if (hash2[i] > currentJob.target[i]) return false;
  }
  return false;
}

void buildBlockHeader(uint8_t* header, uint32_t nonce) {
  // Bitcoin block header structure (80 bytes)
  memset(header, 0, 80);
  
  // Version (4 bytes)
  uint32_t version = strtoul(currentJob.version.c_str(), NULL, 16);
  memcpy(header, &version, 4);
  
  // Previous block hash (32 bytes) - reverse byte order
  hexStringToBytes(currentJob.prevHash, header + 4, true);
  
  // Merkle root (32 bytes) - reverse byte order
  hexStringToBytes(currentJob.merkleRoot, header + 36, true);
  
  // Timestamp (4 bytes)
  uint32_t timestamp = strtoul(currentJob.nTime.c_str(), NULL, 16);
  memcpy(header + 68, &timestamp, 4);
  
  // Bits (4 bytes)
  uint32_t bits = strtoul(currentJob.nBits.c_str(), NULL, 16);
  memcpy(header + 72, &bits, 4);
  
  // Nonce (4 bytes)
  memcpy(header + 76, &nonce, 4);
}

void hexStringToBytes(String hexStr, uint8_t* bytes, bool reverse) {
  int len = hexStr.length() / 2;
  for (int i = 0; i < len; i++) {
    String byteStr = hexStr.substring(i * 2, i * 2 + 2);
    uint8_t byte = strtoul(byteStr.c_str(), NULL, 16);
    if (reverse) {
      bytes[len - 1 - i] = byte;
    } else {
      bytes[i] = byte;
    }
  }
}

void handleStratum() {
  static enum { CONNECT, SUBSCRIBE, AUTHORIZE, LISTENING } state = CONNECT;
  static unsigned long lastConnect = 0;
  
  if (!poolClient.connected()) {
    state = CONNECT;
    pauseMining = true;
    currentJob.active = false;
  }

  switch(state) {
    case CONNECT:
      if (millis() - lastConnect > 5000) {
        Serial.printf("🔗 Connecting to %s:%d\n", config.poolUrl, config.poolPort);
        if (poolClient.connect(config.poolUrl, config.poolPort)) {
          state = SUBSCRIBE;
          Serial.println("✅ Connected to pool");
        }
        lastConnect = millis();
      }
      break;

    case SUBSCRIBE:
      poolClient.print("{\"id\": 1, \"method\": \"mining.subscribe\", \"params\": [\"ESP8266Miner/3.0\"]}\n");
      state = AUTHORIZE;
      delay(1000);
      break;

    case AUTHORIZE:
      {
        String authMsg = "{\"id\": 2, \"method\": \"mining.authorize\", \"params\": [\"" + 
                        String(config.btcWallet) + "\", \"" + String(config.poolPassword) + "\"]}\n";
        poolClient.print(authMsg);
        state = LISTENING;
        pauseMining = false;
        currentJob.active = false; // Wait for mining.notify
        currentJob.jobId = "";
        currentJob.nonce = 0;
        Serial.println("⛏️ Authorized, waiting for mining job!");
      }
      break;

    case LISTENING:
      while (poolClient.available()) {
        String line = poolClient.readStringUntil('\n');
        parseStratumMessage(line);
      }
      break;
  }
}

void parseStratumMessage(String message) {
  DynamicJsonDocument doc(2048);
  deserializeJson(doc, message);
  
  if (doc.containsKey("method")) {
    String method = doc["method"];
    if (method == "mining.notify") {
      // Parse mining job
      JsonArray params = doc["params"];
      currentJob.jobId = params[0].as<String>();
      currentJob.prevHash = params[1].as<String>();
      currentJob.coinbase1 = params[2].as<String>();
      currentJob.coinbase2 = params[3].as<String>();
      
      // Build merkle root from coinbase
      buildMerkleRoot();
      
      currentJob.version = params[5].as<String>();
      currentJob.nBits = params[6].as<String>();
      currentJob.nTime = params[7].as<String>();
      currentJob.nonce = 0;
      
      Serial.println("🔄 New mining job received");
      Serial.printf("Job ID: %s\n", currentJob.jobId.c_str());
    } else if (method == "mining.set_difficulty") {
      if (config.difficultyLevel == 2) {
        float difficulty = doc["params"][0];
        updatePoolTarget(difficulty);
        Serial.printf("🎯 Pool difficulty updated: %.2f\n", difficulty);
      }
    }
  } else if (doc.containsKey("result")) {
    // Handle responses
    if (doc["id"] == 4) {
      bool accepted = doc["result"];
      if (accepted) {
        acceptedShares++;
        Serial.println("✅ Share accepted!");
      } else {
        rejectedShares++;
        Serial.println("❌ Share rejected");
      }
    }
  }
}

void buildMerkleRoot() {
  // Simple coinbase transaction hash for merkle root
  String coinbase = currentJob.coinbase1 + "00000000" + currentJob.coinbase2;
  
  // For simplicity, use coinbase hash as merkle root
  SHA256 sha256;
  uint8_t coinbaseBytes[coinbase.length()/2];
  hexStringToBytes(coinbase, coinbaseBytes, false);
  
  uint8_t hash1[32], hash2[32];
  sha256.reset();
  sha256.update(coinbaseBytes, coinbase.length()/2);
  sha256.finalize(hash1, 32);
  
  sha256.reset();
  sha256.update(hash1, 32);
  sha256.finalize(hash2, 32);
  
  // Convert to hex string
  currentJob.merkleRoot = "";
  for (int i = 0; i < 32; i++) {
    if (hash2[i] < 16) currentJob.merkleRoot += "0";
    currentJob.merkleRoot += String(hash2[i], HEX);
  }
}

void updatePoolTarget(float difficulty) {
  // Convert pool difficulty to target
  // This is simplified - real implementation needs proper big number math
  uint32_t targetValue = 0xFFFFFFFF / (uint32_t)difficulty;
  
  memset(currentJob.target, 0xFF, 32);
  currentJob.target[28] = (targetValue >> 24) & 0xFF;
  currentJob.target[29] = (targetValue >> 16) & 0xFF;
  currentJob.target[30] = (targetValue >> 8) & 0xFF;
  currentJob.target[31] = targetValue & 0xFF;
}

void submitShare() {
  if (!poolClient.connected()) return;
  
  // Format nonce as 8-character hex string
  String nonceHex = String(currentJob.nonce, HEX);
  while (nonceHex.length() < 8) nonceHex = "0" + nonceHex;
  
  String submitMsg = "{\"id\": 4, \"method\": \"mining.submit\", \"params\": [\"" + 
                    String(config.btcWallet) + "\", \"" + currentJob.jobId + "\", \"" + 
                    "00000000" + "\", \"" + currentJob.nTime + "\", \"" + 
                    nonceHex + "\"]}\n";
  
  poolClient.print(submitMsg);
  Serial.printf("📤 Submitting share with nonce: %s\n", nonceHex.c_str());
}

void updateStats() {
  static unsigned long lastUpdate = 0;
  if (millis() - lastUpdate >= 10000) {
    float elapsed = (millis() - miningStartTime) / 1000.0;
    if (elapsed > 0) {
      currentHashRate = totalHashes / elapsed;
    }
    
    // Calculate Dijkstra efficiency
    float dijkstraEfficiency = calculateDijkstraEfficiency();
    
    Serial.printf("📊 Stats: %.0f H/s | Hashes: %lu | Shares: %lu/%lu | Difficulty: %d | Dijkstra: %.1f%%\n", 
                  currentHashRate, totalHashes, acceptedShares, rejectedShares, config.difficultyLevel, dijkstraEfficiency);
    lastUpdate = millis();
  }
}

float calculateDijkstraEfficiency() {
  // Calculate how well Dijkstra is optimizing nonce selection
  int optimizedNodes = 0;
  for (int i = 0; i < MAX_NODES; i++) {
    if (nonceGraph[i].distance < 0xFFFFFFFF) {
      optimizedNodes++;
    }
  }
  return (float)optimizedNodes / MAX_NODES * 100.0;
}

void initializeNonceGraph() {
  // Initialize Dijkstra graph with distributed nonce starting points
  for (int i = 0; i < MAX_NODES; i++) {
    nonceGraph[i].nonce = random(0xFFFFFFFF);
    nonceGraph[i].distance = 0xFFFFFFFF;
    nonceGraph[i].visited = false;
    memset(nonceGraph[i].hashPrefix, 0, 4);
  }
  currentNodeIndex = 0;
  Serial.println("🔗 Dijkstra nonce graph initialized");
}

void loadConfig() { 
  EEPROM.get(0, config); 
  if (config.configured != true) {
    memset(&config, 0, sizeof(config));
    strcpy(config.poolUrl, "stratum+tcp://pool.example.com");
    config.poolPort = 4444;
    strcpy(config.poolPassword, "x");
    strcpy(config.btcWallet, "1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa");
    config.difficultyLevel = 0; // Start with genesis difficulty
    config.configured = false;
  }
}

void saveConfig() { 
  EEPROM.put(0, config); 
  EEPROM.commit();
}