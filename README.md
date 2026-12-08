<h1 align="center">ESP8266 Bitcoin Miner (learning project)</h1>

<p align="center">
  <b>A Bitcoin Stratum client on a small WiFi microcontroller, built to learn how pool mining works.</b>
</p>

<p align="center">
  <img alt="ESP8266" src="https://img.shields.io/badge/board-ESP8266-E7352C?logo=espressif&logoColor=white">
  <img alt="Arduino" src="https://img.shields.io/badge/framework-Arduino-00878F?logo=arduino&logoColor=white">
  <img alt="License: MIT" src="https://img.shields.io/badge/license-MIT-green">
  <img alt="Status: experiment" src="https://img.shields.io/badge/status-experiment-orange">
</p>

> **This will not earn bitcoin.** It is a learning project. An ESP8266 computes a few hundred double SHA-256 hashes per second. One share at the lowest pool difficulty (difficulty 1) takes about 2<sup>32</sup> hashes, which is about **99 days at 500 H/s**, and real pools set much higher minimum difficulties. Run it to see the protocol work, not for income.

## What this is

Firmware for an ESP8266 that:

1. Opens a setup page (WiFiManager) where you enter your WiFi, a pool address, a port, a worker password and a wallet address. The settings are saved to EEPROM.
2. Connects to the pool over TCP and speaks Stratum v1 (`mining.subscribe`, `mining.authorize`, `mining.notify`, `mining.set_difficulty`, `mining.submit`).
3. Builds an 80-byte block header from the job, runs double SHA-256 on it for each nonce, and compares the result with a target.
4. Prints hash rate, hash count and share counts to the serial port every 10 seconds.

## The "Dijkstra" experiment

The code picks where to start each batch of nonces with a small graph search named after Dijkstra's algorithm. The idea was to try "promising" nonce ranges first.

**It cannot work, and this repo keeps it as a lesson.** SHA-256 output behaves like a uniform random value. Whether one nonce wins tells you nothing about any other nonce, so the order in which you try nonces cannot change the expected number of hashes per share. A plain counter is as good as any clever order, and it never tests the same nonce twice. The notes in [ESP8266_Bitcoin_DIJKSTRA.md](ESP8266_Bitcoin_DIJKSTRA.md) describe the original idea.

## Hardware and software

- An ESP8266 board (NodeMCU, Wemos D1 mini or similar) and a USB cable
- Arduino IDE or arduino-cli with the ESP8266 core
- Libraries: [WiFiManager](https://github.com/tzapu/WiFiManager), [ArduinoJson](https://arduinojson.org/) v6, [Crypto](https://github.com/rweather/arduinolibs) by Rhys Weatherley (for `SHA256.h`)

## Set it up

1. Open `ESP8266_miner_optimized.ino`, select your ESP8266 board and upload.
2. Join the setup network `ESP8266-Miner-Setup` and fill in the WiFi, pool and wallet fields.
3. Open the serial monitor at 115200 baud to watch it connect and hash.

The difficulty setting chooses the target: `0` and `1` use built-in values, `2` uses the difficulty the pool sends.

## Known issues

These were found in a code review and are being fixed:

- The pool will reject every share. The merkle root ignores the extranonce and the merkle branch, the subscribe reply is never read, the submitted extranonce2 is a fixed value, and the target is compared in the wrong byte order.
- The built-in targets for difficulty `0` and `1` are copies of block hashes, not real targets.
- A share is counted as accepted before the pool replies, and again when it replies.
- The setup page password is fixed in the source (`12345678`), and the default wallet is a well-known address that does not belong to you. Enter your own.

## Layout

```
ESP8266_miner_optimized.ino     the firmware
ESP8266_Bitcoin_DIJKSTRA.md     notes on the nonce-ordering idea
LICENSE                         MIT
```

## License

MIT. See [LICENSE](LICENSE).
