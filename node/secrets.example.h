// Copy to secrets.h and fill in. secrets.h is in .gitignore.
#pragma once
#define NODE_ID "trap-01"
// Gateway MAC (gateway prints it on Serial at boot)
static const uint8_t GATEWAY_MAC[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
// Wi-Fi channel of the router the gateway is connected to (gateway prints it at boot)
#define ESPNOW_CHANNEL 1
