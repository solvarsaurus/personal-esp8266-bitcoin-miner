<p align="center">
  <img src="docs/assets/logo.jpg" alt="Logo: the letter S with an ESP32 board, wires and an SSD" width="180">
</p>

<h1 align="center">ESP8266 Bitcoin Miner (learning project)</h1>
<p align="center"><b>A Bitcoin Stratum client on a small WiFi microcontroller, built to learn how pool mining works.</b></p>

<p align="center">
  <img alt="ESP8266" src="https://img.shields.io/badge/board-ESP8266-E7352C?logo=espressif&logoColor=white">
  <img alt="Arduino" src="https://img.shields.io/badge/framework-Arduino-00878F?logo=arduino&logoColor=white">
  <img alt="License: MIT" src="https://img.shields.io/badge/license-MIT-green">
  <img alt="Status: experiment" src="https://img.shields.io/badge/status-experiment-orange">
</p>

> **This will not earn bitcoin.** It is a learning project. An ESP8266 computes a few hundred double SHA-256 hashes per second. One share at the lowest pool difficulty (difficulty 1) takes about 2<sup>32</sup> hashes, which is about **99 days at 500 H/s**, and real pools set much higher minimum difficulties. Run it to see the protocol work, not for income.

## What this is

Firmware for an ESP8266 that:

1. Opens a setup page (WiFiManager) where you enter your WiFi, a pool host, a port, a worker password and your wallet address. The settings are saved to EEPROM with a magic number, so a blank chip starts with empty settings.
2. Connects to the pool over TCP and speaks Stratum v1: `mining.subscribe` (reads extranonce1 and the extranonce2 size from the reply), `mining.authorize`, `mining.set_difficulty`, `mining.notify` and `mining.submit`.
3. For each job, builds the coinbase (coinb1 + extranonce1 + extranonce2 + coinb2), hashes it, folds in the merkle branch, and builds the 80-byte block header.
4. Counts the nonce up from 0, runs double SHA-256 on the header for each nonce, and compares the hash with the share target from the pool difficulty (difficulty 1 = `0x00000000FFFF0000...0000`).
5. Submits a hash that meets the target with the same extranonce2 that went into the coinbase. A share counts as accepted only when the pool says so.
6. Prints hash rate, hash count, accepted/rejected shares and pool difficulty to the serial port every 10 seconds.

## How it works

```mermaid
flowchart TD
  subgraph Setup["Setup (once per boot)"]
    A[Boot] --> B[(EEPROM config)]
    B --> C{"Pool, port, wallet set?"}
    C -- yes --> E[Join saved WiFi]
    C -- no --> D[Setup page in a browser]
    D -. save .-> B
    D --> F{"WiFi up and config set?"}
    E --> F
    F -- no --> R[Restart] --> A
  end
  subgraph Conn["Pool connection (every loop)"]
    L{Pool connected?}
    L -- no --> K["Connect (stratum+tcp:// removed), send mining.subscribe"]
  end
  P[["Pool (Stratum v1)"]]
  F -- yes --> L
  K --> P
  L -- "yes: read messages" --> P
  P -- "subscribe reply: extranonce1, extranonce2 size" --> S[Send mining.authorize] --> P
  P -- mining.set_difficulty --> T[Target from difficulty]
  P -- mining.notify --> N[Build coinbase, merkle root, header]
  N --> V{Job valid?}
  V -- no --> X[Ignore job]
  subgraph Mine["Hash loop (256 nonces per loop)"]
    H[Double SHA-256 of header with nonce] --> Q{Hash at or below target?}
    Q -- yes --> U["mining.submit (same extranonce2)"]
    Q -- no --> I[Next nonce]
    U --> I --> H
  end
  V -- yes --> H
  T -.-> Q
  U --> P
  P -- submit reply --> W[Count accepted or rejected]
```

## The "Dijkstra" experiment (removed)

An early version picked where to start each batch of nonces with a small graph search named after Dijkstra's algorithm. It could not work: SHA-256 output behaves like a uniform random value, so the order in which you try nonces cannot change the expected number of hashes per share. It also hashed some nonces twice. The code is gone; each job now uses a plain counter. [ESP8266_Bitcoin_DIJKSTRA.md](ESP8266_Bitcoin_DIJKSTRA.md) explains why.

## Hardware and software

- An ESP8266 board (NodeMCU, Wemos D1 mini or similar) and a USB cable
- Arduino IDE or arduino-cli with the ESP8266 core
- Libraries: [WiFiManager](https://github.com/tzapu/WiFiManager), [ArduinoJson](https://arduinojson.org/) v6, [Crypto](https://github.com/rweather/arduinolibs) by Rhys Weatherley (for `SHA256.h`)

## Set it up

1. Open `ESP8266_miner_optimized/ESP8266_miner_optimized.ino`, select your ESP8266 board and upload.
2. Open the serial monitor at 115200 baud. It prints the setup network name (`ESP8266-Miner-Setup`) and its password (`miner-` plus the chip ID).
3. Join the setup network and fill in the WiFi, pool host, port and **your own** wallet address. A `stratum+tcp://` prefix on the host is removed before connecting.
4. Without a wallet address the miner does not mine: it opens the setup page again on every boot.

## Test

The protocol code (`ESP8266_miner_optimized/stratum.h` and `stratum.cpp`) has no Arduino types, so it builds on a PC. The test needs `g++` and OpenSSL (`libssl-dev`):

```
./test.sh
```

It checks hex decoding, coinbase assembly, the merkle root, the block header, the difficulty target and the target compare. The header test hashes the real Bitcoin genesis block and block 1 and must get their known block hashes. The genesis test also rebuilds the genesis merkle root from its coinbase. The merkle branch tests use values computed in the test from first principles, not a real multi-transaction block.

## Known issues

- The setup page password comes from the chip ID. The chip ID is the last 3 bytes of the MAC address, which the setup network broadcasts, so someone nearby who knows this scheme can work it out. Keep the setup page closed when you do not use it.
- The setup page fields show the built-in defaults, not your saved values. If you open it again, enter the wallet again.
- The firmware compiles with no warnings in the sketch (arduino-cli 1.6.0, ESP8266 core 3.1.2, NodeMCU board, WiFiManager 2.0.17, ArduinoJson 6.21.5, Crypto 0.4.0), but it has not been run on a board. `test.sh` does not compile it; only the protocol code is tested, on a PC.

## Layout

```
ESP8266_miner_optimized/         the Arduino sketch folder
  ESP8266_miner_optimized.ino   the firmware (WiFi, setup page, pool connection, hash loop)
  stratum.h, stratum.cpp        protocol logic: coinbase, merkle root, header, target
test/test_stratum.cpp           host test with real Bitcoin block vectors
test.sh                         builds and runs the host test
ESP8266_Bitcoin_DIJKSTRA.md     why the nonce-ordering idea was removed
LICENSE                         MIT
```

## License

MIT. See [LICENSE](LICENSE).
