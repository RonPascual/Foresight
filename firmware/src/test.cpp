#include <Arduino.h>

// ============================================================
//  RADAR BRING-UP TEST
//  Goal: confirm the ESP32 can hear the HLK-LD2417 radar and see what it sends.
//
//  What it prints (open the serial monitor at 115200):
//    - every byte the radar sends, as hex, one frame per line
//    - under each good frame, the decoded targets in readable form
//
//  Frame layout: AA AA | N | N x (10-byte target) | 55 55
//
//  Wiring:  radar TX -> ESP32 GPIO 16   (the only data wire needed for this test)
//           radar RX -> ESP32 GPIO 17   (only needed later for config commands)
//           radar GND -> ESP32 GND      (must share ground)
//           radar power -> whatever your radar datasheet says (check the voltage!)
// ============================================================

static const int  RX_PIN     = 16;       // radar TX wire goes here
static const int  TX_PIN     = 17;
static const long RADAR_BAUD = 115200;   // radar default, from the manual

static const bool DECODE_FRAMES = true;  // false = raw hex only

// Everything below is 'static' so it can't clash with names in other files.
static uint8_t       buf[256];           // frame being collected
static size_t        pos = 0;            // bytes collected so far
static size_t        expectedLen = 0;    // full frame length, once the count byte arrives
static int           column = 0;         // keeps raw lines from getting too long
static unsigned long lastByteMs = 0;     // when the last byte arrived
static unsigned long lastWarnMs = 0;
static unsigned long totalBytes = 0;
static unsigned long goodFrames = 0;
static unsigned long badFrames = 0;

// Glue two bytes into one number (low byte comes first): 6A 02 -> 618
static uint16_t combine(const uint8_t* p) {
  return p[0] | (p[1] << 8);
}

// Decode and print every target in a complete, valid frame
static void printDecoded(const uint8_t* frame) {
  int n = frame[2];
  Serial.printf("  -> %d target(s)\n", n);
  for (int i = 0; i < n; i++) {
    const uint8_t* r = frame + 3 + 10 * i;       // start of this target's 10 bytes
    int   id        = r[0];
    int   dir       = r[1];                      // 1 = left, 2 = right
    float distance  = combine(&r[2]) / 100.0f;   // metres
    float speed     = combine(&r[4]) / 100.0f;   // km/h
    bool  highSpeed = r[6] & 0x01;
    int   frames    = r[7];
    int   angle     = (int16_t)combine(&r[8]);   // signed: can be negative
    Serial.printf("  -> Target %d: %s  %.2f m  %.2f km/h  angle %d  frames %d%s\n",
                  id, dir == 1 ? "LEFT" : (dir == 2 ? "RIGHT" : "?"),
                  distance, speed, angle, frames,
                  highSpeed ? "  HIGH SPEED" : "");
  }
}

void setup() {
  Serial.begin(115200);                                   // USB to laptop
  delay(1500);                                            // time to open the monitor
  Serial.println("Radar test starting. Waiting for data...");
  Serial1.begin(RADAR_BAUD, SERIAL_8N1, RX_PIN, TX_PIN);  // UART to radar
  lastByteMs = millis();
}

void loop() {
  while (Serial1.available()) {
    uint8_t b = Serial1.read();
    totalBytes++;
    lastByteMs = millis();

    // 1. Raw output: every byte as two hex digits
    Serial.printf("%02X ", b);
    if (++column >= 64) { Serial.println(); column = 0; }   // wrap if we never find a frame end

    if (!DECODE_FRAMES) continue;

    // 2. Frame assembly (same idea as the parser skeleton)
    if (pos == 0) { if (b == 0xAA) buf[pos++] = b; continue; }     // hunt for first AA
    if (pos == 1) { if (b == 0xAA) buf[pos++] = b; else pos = 0; continue; }  // need second AA

    buf[pos++] = b;

    if (pos == 3) {                                  // count byte just arrived
      expectedLen = 5 + 10 * buf[2];
      if (expectedLen > sizeof(buf)) { pos = 0; continue; }       // nonsense count
    }

    if (pos >= 3 && pos == expectedLen) {            // full frame collected
      Serial.println();
      column = 0;
      if (buf[pos - 2] == 0x55 && buf[pos - 1] == 0x55) {
        goodFrames++;
        printDecoded(buf);
      } else {
        badFrames++;
        Serial.println("  -> BAD END MARKER (frame discarded)");
      }
      pos = 0;                                       // look for the next frame
    }
  }

  // 3. If nothing arrives for a while, say so (every 3 seconds)
  if (millis() - lastByteMs > 3000 && millis() - lastWarnMs > 3000) {
    lastWarnMs = millis();
    Serial.printf("\n[No bytes for 3 s. Normal if the radar only sends when it sees something; "
                  "otherwise check wiring, power, baud.] total bytes: %lu, good frames: %lu, bad: %lu\n",
                  totalBytes, goodFrames, badFrames);
  }
}