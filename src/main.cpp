#include <WiFi.h>
#include <ESPmDNS.h>
#include <ESPAsyncWebServer.h>
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include <atomic>
#include "secrets.h"  // WIFI_SSID, WIFI_PASS (copy secrets.example.h)

extern const char INDEX_HTML[] asm("_binary_src_index_html_start");

const char* BLE_NAME = "WiFi Mouse";
const char* HOSTNAME = "esp32-mouse";  // http://esp32-mouse.local

// Standard mouse: 3 buttons, X, Y, wheel (report id 1).
const uint8_t REPORT_MAP[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x01, 0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03,
    0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x05, 0x81, 0x03,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7F,
    0x75, 0x08, 0x95, 0x03, 0x81, 0x06, 0xC0, 0xC0};

AsyncWebServer server(80);
AsyncWebSocket ws("/ws");
NimBLEServer* ble;
NimBLECharacteristic* report;

// Written by the web task, drained by loop(): bursts of small moves become few BLE reports.
std::atomic<int> dx{0}, dy{0}, wheel{0};
// shortcut: a bitmask, so two clicks of the same button within ~10 ms count as one.
std::atomic<uint8_t> clicks{0};

uint8_t button(char b) { return b == 'r' ? 2 : b == 'm' ? 4 : 1; }

// Commands: "m <dx> <dy>", "s <n>", "c <l|r|m>".
void handle(const char* s) {
  int a, b;
  char c;
  if (sscanf(s, "m %d %d", &a, &b) == 2) dx += a, dy += b;
  else if (sscanf(s, "s %d", &a) == 1) wheel += a;
  else if (sscanf(s, "c %c", &c) == 1) clicks |= button(c);
}

void onWs(AsyncWebSocket*, AsyncWebSocketClient*, AwsEventType type, void* arg, uint8_t* data, size_t len) {
  if (type != WS_EVT_DATA) return;
  auto* info = (AwsFrameInfo*)arg;
  // Only complete, single-frame, short text messages.
  if (!info->final || info->index != 0 || info->len != len || info->opcode != WS_TEXT || len > 31) return;
  char buf[32];
  memcpy(buf, data, len);
  buf[len] = 0;
  handle(buf);
}

int param(AsyncWebServerRequest* r, const char* name, int def = 0) {
  return r->hasParam(name) ? r->getParam(name)->value().toInt() : def;
}

void send(uint8_t buttons, int8_t x, int8_t y, int8_t w) {
  uint8_t r[] = {buttons, (uint8_t)x, (uint8_t)y, (uint8_t)w};
  report->setValue(r, sizeof r);
  report->notify();
}

// Takes at most one report's worth (-127..127) and leaves the rest for the next one.
int8_t take(std::atomic<int>& v) {
  int t = constrain(v.load(), -127, 127);
  v -= t;
  return t;
}

void setupBle() {
  NimBLEDevice::init(BLE_NAME);
  NimBLEDevice::setSecurityAuth(true, false, true);  // bond, no PIN
  ble = NimBLEDevice::createServer();
  ble->advertiseOnDisconnect(true);
  auto* hid = new NimBLEHIDDevice(ble);
  report = hid->getInputReport(1);
  hid->setManufacturer("esp32-wifi-mouse");
  hid->setPnp(0x02, 0xe502, 0xa111, 0x0210);
  hid->setHidInfo(0x00, 0x01);
  hid->setReportMap((uint8_t*)REPORT_MAP, sizeof REPORT_MAP);
  hid->setBatteryLevel(100);
  ble->start();
  auto* adv = NimBLEDevice::getAdvertising();
  adv->setName(BLE_NAME);
  adv->setAppearance(HID_MOUSE);
  adv->addServiceUUID(hid->getHidService()->getUUID());
  adv->start();
}

void setupWeb() {
  // Keep WiFi modem sleep on (the default): the radio is shared with BLE and coexistence needs it.
  WiFi.setHostname(HOSTNAME);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.printf("WiFi: connecting to %s", WIFI_SSID);
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
    Serial.print('.');
  }
  Serial.printf("\nhttp://%s  http://%s.local\n", WiFi.localIP().toString().c_str(), HOSTNAME);
  MDNS.begin(HOSTNAME);
  MDNS.addService("http", "tcp", 80);

  ws.onEvent(onWs);
  server.addHandler(&ws);
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* r) { r->send(200, "text/html", INDEX_HTML); });
  server.on("/move", HTTP_ANY, [](AsyncWebServerRequest* r) {
    dx += param(r, "dx"), dy += param(r, "dy");
    r->send(204);
  });
  server.on("/scroll", HTTP_ANY, [](AsyncWebServerRequest* r) {
    wheel += param(r, "n");
    r->send(204);
  });
  server.on("/click", HTTP_ANY, [](AsyncWebServerRequest* r) {
    clicks |= button(r->hasParam("b") ? r->getParam("b")->value()[0] : 'l');
    r->send(204);
  });
  server.on("/status", HTTP_GET, [](AsyncWebServerRequest* r) {
    r->send(200, "application/json", ble->getConnectedCount() ? "{\"ble\":true}" : "{\"ble\":false}");
  });
  server.begin();
}

void setup() {
  Serial.begin(115200);
  setupBle();
  setupWeb();
}

void loop() {
  ws.cleanupClients();
  if (!ble->getConnectedCount()) {
    dx = dy = wheel = 0;  // don't replay moves queued while nobody was listening
    clicks = 0;
    delay(100);
    return;
  }
  if (uint8_t c = clicks.exchange(0)) {
    send(c, 0, 0, 0);
    delay(10);
    send(0, 0, 0, 0);
  }
  int8_t x = take(dx), y = take(dy), w = take(wheel);
  if (x || y || w) send(0, x, y, w);
  delay(10);
}
