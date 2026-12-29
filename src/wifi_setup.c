#include "globals.h"

#ifdef WIFI_SETUP

#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

#include "display.h"
#include "wifi_setup.h"

// Keys that aren't characters
#define KEY_NONE 0
#define KEY_UP 1
#define KEY_DOWN 2
#define KEY_BACKSPACE 8
#define KEY_TAB 9
#define KEY_ENTER 13
#define KEY_ESCAPE 27

#define MAX_NETWORKS 8

static wifi_config_t current;
// Whether the current details were typed in and should be stored once they work
static uint8_t is_new = false;

static wifi_ap_record_t networks[MAX_NETWORKS];
static int network_count = 0;

/**
 * Keyboard input
 *
 * A CH9350 module reports the state of a USB keyboard over UART. In the mode
 * it starts in (with all switches off), messages look like this:
 *   57 AB 88 [length] [type] [8 byte USB keyboard report] [counter] [checksum]
 * The other modes use a simpler message for keyboards:
 *   57 AB 01 [8 byte USB keyboard report]
 */
#define KEYBOARD_UART UART_NUM_2

static uint8_t queue[16];
static uint8_t queue_start = 0, queue_end = 0;

static void pushKey (uint8_t key) {
  uint8_t next = (queue_end + 1) % sizeof(queue);
  if (key == KEY_NONE || next == queue_start) return;
  queue[queue_end] = key;
  queue_end = next;
}

// Converts a USB key code to a character, assuming a US layout
static uint8_t translateKey (uint8_t code, uint8_t shift, uint8_t caps) {
  if (code >= 0x04 && code <= 0x1D) return (shift != caps ? 'A' : 'a') + code - 0x04;
  if (code >= 0x1E && code <= 0x27) return (shift ? "!@#$%^&*()" : "1234567890")[code - 0x1E];
  if (code >= 0x2D && code <= 0x38) return (shift ? "_+{}|~:\"~<>?" : "-=[]\\#;'`,./")[code - 0x2D];
  if (code >= 0x59 && code <= 0x62) return "1234567890"[code - 0x59]; // Number pad
  switch (code) {
    case 0x28: case 0x58: return KEY_ENTER;
    case 0x29: return KEY_ESCAPE;
    case 0x2A: return KEY_BACKSPACE;
    case 0x2B: return KEY_TAB;
    case 0x2C: return ' ';
    case 0x51: return KEY_DOWN;
    case 0x52: return KEY_UP;
    default: return KEY_NONE;
  }
}

static void handleReport (const uint8_t *report) {
  static uint8_t held[6] = {0};
  static uint8_t caps = false;
  uint8_t shift = (report[0] & 0x22) != 0;
  for (int i = 2; i < 8; i ++) {
    if (report[i] < 0x04 || memchr(held, report[i], 6)) continue;
    if (report[i] == 0x39) caps = !caps;
    else pushKey(translateKey(report[i], shift, caps));
  }
  memcpy(held, report + 2, 6);
}

static void handleKeyboardByte (uint8_t byte) {
  static uint8_t message[80];
  static int length = 0;

  message[length ++] = byte;
  if (length == 1 && byte != 0x57) length = 0;
  if (length == 2 && byte != 0xAB) {
    length = byte == 0x57;
    return;
  }
  if (length < 4) return;

  if (message[2] == 0x01) {
    if (length < 11) return;
    handleReport(message + 3);
  } else if (message[2] == 0x88 || message[2] == 0x83) {
    int size = message[3];
    if (size >= 3 && size <= (int)sizeof(message) - 4) {
      if (length < 4 + size) return;
      uint8_t sum = 0;
      for (int i = 5; i < length - 1; i ++) sum += message[i];
      uint8_t is_keyboard = (message[4] >> 4 & 3) == 1;
      // Some keyboards put a report ID in front of the report
      if (is_keyboard && sum == byte && size >= 11) handleReport(message + 5 + (size == 12));
    }
  }
  length = 0;
}

// Reads plain characters from the serial monitor
static void handleSerialByte (int byte) {
  static uint8_t escape = 0;
  if (escape == 1 && byte == '[') {
    escape = 2;
    return;
  }
  if (escape == 2) {
    pushKey(byte == 'A' ? KEY_UP : byte == 'B' ? KEY_DOWN : KEY_NONE);
    escape = 0;
    return;
  }
  if (escape == 1) pushKey(KEY_ESCAPE);
  escape = byte == KEY_ESCAPE;
  if (escape || byte == EOF) return;
  if (byte == '\n') byte = KEY_ENTER;
  if (byte == 127) byte = KEY_BACKSPACE;
  if (byte >= KEY_BACKSPACE && byte < 127) pushKey(byte);
}

static uint8_t readKey () {
  uint8_t buffer[64];
  int count = uart_read_bytes(KEYBOARD_UART, buffer, sizeof(buffer), 0);
  for (int i = 0; i < count; i ++) handleKeyboardByte(buffer[i]);
  int byte;
  do handleSerialByte(byte = fgetc(stdin)); while (byte != EOF);
  clearerr(stdin);

  if (queue_start == queue_end) return KEY_NONE;
  uint8_t key = queue[queue_start];
  queue_start = (queue_start + 1) % sizeof(queue);
  return key;
}

static uint8_t waitKey () {
  uint8_t key;
  while ((key = readKey()) == KEY_NONE) vTaskDelay(pdMS_TO_TICKS(20));
  return key;
}

/**
 * Storage
 */

// Fills in the network to use, returns whether there is one
int loadWifiConfig (wifi_config_t *config) {
  nvs_handle_t storage;
  if (nvs_open("bareiron", NVS_READONLY, &storage) == ESP_OK) {
    char ssid[33] = {0}, password[65] = {0};
    size_t ssid_size = sizeof(ssid), password_size = sizeof(password);
    if (
      nvs_get_str(storage, "ssid", ssid, &ssid_size) == ESP_OK &&
      nvs_get_str(storage, "password", password, &password_size) == ESP_OK
    ) {
      memcpy(config->sta.ssid, ssid, sizeof(config->sta.ssid));
      memcpy(config->sta.password, password, sizeof(config->sta.password));
      config->sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    }
    nvs_close(storage);
  }
  current = *config;
  return strcmp((char *)config->sta.ssid, "your-ssid") != 0;
}

static void storeWifiConfig () {
  char ssid[33] = {0}, password[65] = {0};
  memcpy(ssid, current.sta.ssid, sizeof(current.sta.ssid));
  memcpy(password, current.sta.password, sizeof(current.sta.password));
  nvs_handle_t storage;
  if (nvs_open("bareiron", NVS_READWRITE, &storage) != ESP_OK) return;
  if (
    nvs_set_str(storage, "ssid", ssid) != ESP_OK ||
    nvs_set_str(storage, "password", password) != ESP_OK ||
    nvs_commit(storage) != ESP_OK
  ) printf("Failed to remember the WiFi network\n");
  nvs_close(storage);
}

/**
 * Screens
 */

static void findNetworks () {
  clearLines();
  addLine(8, 3, COLOR_TEXT, "WiFi setup");
  addLine(48, 2, COLOR_DIM, "Looking for networks...");
  showLines();

  network_count = 0;
  if (esp_wifi_scan_start(NULL, true) != ESP_OK) return;
  // Results are sorted by signal strength
  wifi_ap_record_t record;
  while (esp_wifi_scan_get_ap_record(&record) == ESP_OK) {
    uint8_t skip = record.ssid[0] == '\0' || network_count == MAX_NETWORKS;
    for (int i = 0; i < network_count; i ++) {
      if (strcmp((char *)networks[i].ssid, (char *)record.ssid) == 0) skip = true;
    }
    if (!skip) networks[network_count ++] = record;
  }
  printf("Found %d WiFi networks\n", network_count);
}

// Returns the index of the chosen network, or -1 to search again
static int chooseNetwork () {
  int selected = 0;
  while (true) {
    clearLines();
    addLine(8, 3, COLOR_TEXT, "WiFi setup");
    if (network_count == 0) addLine(48, 2, COLOR_BAD, "No networks found");
    for (int i = 0; i < network_count; i ++) {
      char text[27];
      snprintf(text, sizeof(text), "%c %.24s", i == selected ? '>' : ' ', networks[i].ssid);
      addLine(44 + i * 20, 2, i == selected ? COLOR_GOOD : COLOR_TEXT, text);
    }
    addLine(214, 1, COLOR_DIM, "Up/Down: choose");
    addLine(226, 1, COLOR_DIM, "Enter: connect  Esc: rescan");
    showLines();

    uint8_t key = waitKey();
    if (key == KEY_ESCAPE || network_count == 0) return -1;
    if (key == KEY_ENTER) return selected;
    if (key == KEY_UP) selected = (selected + network_count - 1) % network_count;
    if (key == KEY_DOWN) selected = (selected + 1) % network_count;
  }
}

// Returns whether a password was entered
static int typePassword (const char *ssid, char *password) {
  int length = 0;
  uint8_t visible = false;
  while (true) {
    clearLines();
    addLine(8, 3, COLOR_TEXT, "Password for");
    addLine(44, 2, COLOR_GOOD, ssid);
    // Only the end is shown if it's too long to fit
    char text[27];
    int start = length > 24 ? length - 24 : 0;
    int shown = length - start;
    memcpy(text, password + start, shown);
    if (!visible) memset(text, '*', shown);
    text[shown] = '_';
    text[shown + 1] = '\0';
    addLine(84, 2, COLOR_TEXT, text);
    if (length < 8) addLine(112, 1, COLOR_DIM, "At least 8 characters");
    addLine(214, 1, COLOR_DIM, visible ? "Tab: hide password" : "Tab: show password");
    addLine(226, 1, COLOR_DIM, "Enter: connect  Esc: back");
    showLines();

    uint8_t key = waitKey();
    if (key == KEY_ESCAPE) return false;
    if (key == KEY_TAB) visible = !visible;
    if (key == KEY_ENTER && length >= 8) return true;
    if (key == KEY_BACKSPACE && length > 0) password[-- length] = '\0';
    if (key >= ' ' && length < 63) {
      password[length ++] = key;
      password[length] = '\0';
    }
  }
}

static void chooseWifi () {
  wifi_connect_enabled = false;
  esp_wifi_disconnect();
  vTaskDelay(pdMS_TO_TICKS(200));

  while (true) {
    findNetworks();
    int selected = chooseNetwork();
    if (selected == -1) continue;

    char password[65] = {0};
    char ssid[33] = {0};
    memcpy(ssid, networks[selected].ssid, 32);
    uint8_t is_open = networks[selected].authmode == WIFI_AUTH_OPEN;
    if (!is_open && !typePassword(ssid, password)) continue;

    memset(&current, 0, sizeof(current));
    memcpy(current.sta.ssid, ssid, sizeof(current.sta.ssid));
    memcpy(current.sta.password, password, sizeof(current.sta.password));
    current.sta.threshold.authmode = is_open ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
    current.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    break;
  }

  is_new = true;
  wifi_fail_reason = 0;
  esp_wifi_set_config(WIFI_IF_STA, &current);
  wifi_connect_enabled = true;
  esp_wifi_connect();
}

// Returns once there's a connection
void runWifiSetup () {

  uart_config_t config = {
    .baud_rate = 115200,
    .data_bits = UART_DATA_8_BITS,
    .parity = UART_PARITY_DISABLE,
    .stop_bits = UART_STOP_BITS_1,
    .source_clk = UART_SCLK_DEFAULT
  };
  uart_driver_install(KEYBOARD_UART, 512, 0, 0, NULL, 0);
  uart_param_config(KEYBOARD_UART, &config);
  uart_set_pin(KEYBOARD_UART, UART_PIN_NO_CHANGE, KEYBOARD_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

  if (!wifi_connect_enabled) chooseWifi();

  while (!wifi_connected) {
    char ssid[33] = {0};
    memcpy(ssid, current.sta.ssid, sizeof(current.sta.ssid));
    clearLines();
    addLine(8, 3, COLOR_TEXT, "Connecting to");
    addLine(44, 2, COLOR_GOOD, ssid);
    switch (wifi_fail_reason) {
      case 0: break;
      case WIFI_REASON_NO_AP_FOUND:
        addLine(84, 2, COLOR_BAD, "Network not found");
        break;
      case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
      case WIFI_REASON_HANDSHAKE_TIMEOUT:
      case WIFI_REASON_AUTH_FAIL:
      case WIFI_REASON_MIC_FAILURE:
        addLine(84, 2, COLOR_BAD, "Wrong password?");
        break;
      default:
        addLine(84, 2, COLOR_BAD, "Didn't work, retrying");
    }
    addLine(226, 1, COLOR_DIM, "Esc: choose another network");
    showLines();

    if (readKey() == KEY_ESCAPE) chooseWifi();
    vTaskDelay(pdMS_TO_TICKS(20));
  }

  if (is_new) storeWifiConfig();
  uart_driver_delete(KEYBOARD_UART);

}

#endif
