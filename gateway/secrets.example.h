// Copy to secrets.h and fill in. secrets.h is in .gitignore.
#pragma once
#define WIFI_SSID      "your-wifi"
#define WIFI_PASSWORD  "your-password"
#define MQTT_HOST      "xxxxxxxx.ala.asia-southeast1.emqxsl.com"
#define MQTT_PORT      8883
#define MQTT_USER      "gateway"
#define MQTT_PASSWORD  "your-password"
// Optional: root CA of your broker (EMQX Serverless: download the CA cert from the deployment Overview page,
// usually DigiCert Global Root G2, and paste the PEM here).
// Without it the connection is still encrypted, but the server certificate is not checked.
// #define MQTT_CA_CERT R"PEM(
// -----BEGIN CERTIFICATE-----
// ...
// -----END CERTIFICATE-----
// )PEM"
