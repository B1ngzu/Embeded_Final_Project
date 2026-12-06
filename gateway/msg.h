// Shared ESP-NOW message format (keep identical in node/ and gateway/)
#pragma once
#include <stdint.h>

enum MsgType : uint8_t { MSG_DATA = 1, MSG_ACK = 2 };
enum MsgEvent : uint8_t { EV_TELEMETRY = 0, EV_DETECT = 1 };

typedef struct __attribute__((packed)) {
  uint8_t  type;        // MsgType
  uint8_t  event;       // MsgEvent
  uint32_t seq;         // increases by 1 per new message; retries reuse it
  char     node_id[12]; // e.g. "trap-01"
  float    temp_c;      // DS18B20 (NaN if probe missing)
  float    confidence;  // AI confidence for EV_DETECT (0 for telemetry)
  float    sound_dbfs;  // INMP441 RMS level in dBFS (0 = full scale, quiet room ~ -60; NaN if mic missing)
  uint8_t  presence;    // LD2410C OUT on the node: 1 = person in range, 0 = nobody (added 6 Dec)
} Msg;
