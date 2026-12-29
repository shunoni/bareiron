#ifndef WIFI_SETUP_H
#define WIFI_SETUP_H

#include "globals.h"

#ifdef WIFI_SETUP
  #include "esp_wifi.h"

  // Defined in main.c, along with the WiFi event handler
  extern volatile uint8_t wifi_connect_enabled;
  extern volatile uint8_t wifi_connected;
  extern volatile uint8_t wifi_fail_reason;

  int loadWifiConfig (wifi_config_t *config);
  void runWifiSetup ();
#endif

#endif
