#include <WiFi.h>
#include <WiFiMulti.h>
#include <WiFiManager.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <Preferences.h>

/* ================= HARDWARE ================= */
#define MODE_BTN   15
#define STATUS_LED 16

/* ================= WIFI ================= */
#define WIFI_COUNT 6

const char* ssids[WIFI_COUNT] = {
  "COFE_D","COFE_8451F","COFE_E","COFE_A","COFE_B","COFE_C"
};

const char* passwords[WIFI_COUNT] = {
  "COFE12345D","12345678","COFE12345E",
  "COFE_12345A","COFE12345B","COFE12345C"
};

WiFiMulti wifiMulti;
WiFiClientSecure client;
Preferences prefs;

//VERSION

#define FW_VERSION "1.0.0"

const char* versionUrl = "https://raw.githubusercontent.com/cofesolution/esp32-ot/main/version.txt";

const char* firmwareUrl = "https://raw.githubusercontent.com/cofesolution/esp32-ot/main/firmware.bin";

//OTA RETRY 

#define MAX_OTA_RETRY 3
#define OTA_RETRY_INTERVAL 30000UL

int otaRetryCount = 0;
unsigned long lastOtaAttempt = 0;
bool otaInProgress = false;

// LED BLINK

#define BLINK_SYSTEM_ALIVE   10000UL
#define BLINK_WIFI_CONNECTED  5000UL
#define BLINK_WIFI_LOST      20000UL
#define BLINK_CONFIG           250UL

unsigned long ledPrev = 0;
bool ledState = false;

// SYSTEM 

int mode = 1;
bool lastBtn = HIGH;
bool btnPressed = false;
unsigned long btnPressTime = 0;
bool hotspotStarted = false;
bool inConfigMode = false;

// RESET REASON 

void printResetReason() {
  esp_reset_reason_t reason = esp_reset_reason();
  Serial.print("Reset Reason: ");
  if (reason == ESP_RST_BROWNOUT) Serial.println("⚠ Brownout");
  else if (reason == ESP_RST_POWERON) Serial.println("Power ON");
  else Serial.println("Other");
}

//WIFI EVENT 

void WiFiEvent(WiFiEvent_t event) {
  if (event == WIFI_EVENT_STA_CONNECTED)
    Serial.println("WiFi Connected");
  else if (event == WIFI_EVENT_STA_DISCONNECTED)
    Serial.println("WiFi Disconnected");
  else if (event == IP_EVENT_STA_GOT_IP) {
    Serial.print("IP: ");
    Serial.println(WiFi.localIP());
  }
}

//LED TASK 

void statusLedTask() {
  unsigned long interval;

  if (inConfigMode) interval = BLINK_CONFIG;
  else if (mode == 1 && WiFi.status() != WL_CONNECTED) interval = BLINK_WIFI_LOST;
  else if (mode == 1 && WiFi.status() == WL_CONNECTED) interval = BLINK_WIFI_CONNECTED;
  else interval = BLINK_SYSTEM_ALIVE;

  if (millis() - ledPrev >= interval) {
    ledPrev = millis();
    ledState = !ledState;
    digitalWrite(STATUS_LED, ledState);
  }
}

// WIFI 

void startWiFi() {
  Serial.println("Starting WiFi...");
  WiFi.disconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);

  for (int i = 0; i < WIFI_COUNT; i++) {
    wifiMulti.addAP(ssids[i], passwords[i]);
  }
}

void wifiTask() {
  if (wifiMulti.run() != WL_CONNECTED) return;

  static unsigned long logT = 0;
  if (millis() - logT > 5000) {
    Serial.print("Connected → ");
    Serial.print(WiFi.SSID());
    Serial.print(" RSSI ");
    Serial.println(WiFi.RSSI());
    logT = millis();
  }
}

// VERSION CHECK

String getRemoteVersion() {
  HTTPClient http;
  client.setInsecure();
  http.begin(client, versionUrl);
  int code = http.GET();
  if (code != 200) {
    Serial.println("Version check failed");
    http.end();
    return "";
  }
  String v = http.getString();
  v.trim();
  http.end();
  Serial.print("Remote FW: ");
  Serial.println(v);
  return v;
}

// OTA 
bool doOTA() {

  String remoteVer = getRemoteVersion();
  if (remoteVer == "" || remoteVer == FW_VERSION) {
    Serial.println("Firmware already latest");
    return true;
  }

  Serial.println("New firmware found, starting OTA...");
  client.setInsecure();

  HTTPClient http;
  http.begin(client, firmwareUrl);
  if (http.GET() != 200) {
    Serial.println("Firmware download failed");
    http.end();
    return false;
  }

  int size = http.getSize();
  if (!Update.begin(size)) {
    Serial.println("OTA begin failed");
    return false;
  }

  WiFiClient* stream = http.getStreamPtr();
  Update.writeStream(*stream);

  if (Update.end() && Update.isFinished()) {
    Serial.println("OTA SUCCESS → Rebooting");
    delay(1000);
    ESP.restart();
    return true;
  }

  Serial.println("OTA failed");
  return false;
}

// OTA TASK 

void otaTask() {

  if (otaInProgress) return;
  if (otaRetryCount >= MAX_OTA_RETRY) return;
  if (millis() - lastOtaAttempt < OTA_RETRY_INTERVAL) return;
  if (WiFi.status() != WL_CONNECTED) return;

  otaInProgress = true;
  lastOtaAttempt = millis();

  Serial.print("OTA Attempt #");
  Serial.println(otaRetryCount + 1);

  if (!doOTA()) {
    otaRetryCount++;
    Serial.println("OTA retry scheduled");
  }

  otaInProgress = false;
}

// CONFIG PORTAL 

void startWiFiManagerAP() {
  Serial.println("CONFIG PORTAL");
  inConfigMode = true;
  WiFiManager wm;
  wm.setConfigPortalTimeout(120);
  wm.autoConnect("COFE-SETUP", "12345678");
  inConfigMode = false;
  startWiFi();
}

// SETUP 

void setup() {
  Serial.begin(115200);
  WiFi.onEvent(WiFiEvent);
  pinMode(MODE_BTN, INPUT_PULLUP);
  pinMode(STATUS_LED, OUTPUT);

  Serial.println("\nESP32 BOOT");
  printResetReason();

  startWiFi();
}

// LOOP 

void loop() {

  statusLedTask();
  otaTask();

  bool btn = digitalRead(MODE_BTN);

  if (lastBtn == HIGH && btn == LOW) {
    btnPressTime = millis();
    btnPressed = true;
  }

  if (lastBtn == LOW && btn == HIGH && btnPressed) {
    btnPressed = false;
    if (millis() - btnPressTime >= 1000) hotspotStarted = true;
    else {
      mode++;
      if (mode > 4) mode = 1;
      Serial.print("MODE = ");
      Serial.println(mode);
      if (mode == 1) startWiFi();
      else if (mode == 2) WiFi.mode(WIFI_OFF);
      else if (mode == 4) esp_deep_sleep(30 * 1000000LL);
    }
  }

  lastBtn = btn;

  if (hotspotStarted && !inConfigMode) startWiFiManagerAP();
  if (mode == 1 && !inConfigMode) wifiTask();
}