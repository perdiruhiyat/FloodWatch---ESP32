#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>

// ─── WiFi Credentials ───────────────────────────────────────
const char* WIFI_SSID     = "NAMA_WIFI";
const char* WIFI_PASSWORD = "*************";

// ─── MQTT (shiftr.io) ───────────────────────────────────────
const char* MQTT_HOST     = "public.cloud.shiftr.io";
const int   MQTT_PORT     = 1883;
const char* MQTT_USER     = "public";
const char* MQTT_PASS     = "public";
const char* MQTT_CLIENT   = "floodwatch-esp32";
const char* MQTT_TOPIC_PUB = "/floodwatch/status";
const char* MQTT_TOPIC_SUB = "/floodwatch/command";

// ─── MockAPI (HTTP) ─────────────────────────────────────────
const char* MOCKAPI_URL = "https://CODE.mockapi.io/api/v1/log";

// ─── Pin Definitions ────────────────────────────────────────
#define PIN_TRIG      5
#define PIN_ECHO      18
#define PIN_LED_AMAN  25
#define PIN_LED_WASPADA 26
#define PIN_LED_SIAGA 27
#define PIN_LED_BAHAYA 14
#define PIN_BUZZER    12
#define PIN_BUTTON    13

// ─── Threshold Jarak (cm) ───────────────────────────────────
#define THRESHOLD_AMAN    80
#define THRESHOLD_WASPADA 60
#define THRESHOLD_SIAGA   30

// ─── Interval Pengiriman (ms) ───────────────────────────────
#define SEND_INTERVAL 1000

// ─── Global State ────────────────────────────────────────────
enum FloodLevel { AMAN, WASPADA, SIAGA, BAHAYA };

FloodLevel currentLevel    = AMAN;
FloodLevel lastLevel       = AMAN;
bool       buzzerMuted     = false;
bool       lastButtonState = HIGH;
float      waterDistance   = 0.0;
float      waterHeight     = 0.0;
unsigned long lastSendTime = 0;
unsigned long buzzerTimer  = 0;
bool       buzzerState     = false;

WiFiClient   wifiClient;
PubSubClient mqttClient(wifiClient);

// ────────────────────────────────────────────────────────────
//  SETUP
// ────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  delay(500);

  printBanner();

  // Pin setup
  pinMode(PIN_TRIG,        OUTPUT);
  pinMode(PIN_ECHO,        INPUT);
  pinMode(PIN_LED_AMAN,    OUTPUT);
  pinMode(PIN_LED_WASPADA, OUTPUT);
  pinMode(PIN_LED_SIAGA,   OUTPUT);
  pinMode(PIN_LED_BAHAYA,  OUTPUT);
  pinMode(PIN_BUZZER,      OUTPUT);
  pinMode(PIN_BUTTON,      INPUT_PULLUP);

  // LED test sequence
  ledTestSequence();

  // Connect WiFi
  connectWiFi();

  // Setup MQTT
  mqttClient.setServer(MQTT_HOST, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  connectMQTT();

  Serial.println("[FloodWatch] Sistem siap. Monitoring dimulai...\n");
}

// ────────────────────────────────────────────────────────────
//  LOOP
// ────────────────────────────────────────────────────────────
void loop() {
  // Reconnect jika terputus
  if (WiFi.status() != WL_CONNECTED) connectWiFi();
  if (!mqttClient.connected())        connectMQTT();
  mqttClient.loop();

  handleButton();

  unsigned long now = millis();
  if (now - lastSendTime >= SEND_INTERVAL) {
    lastSendTime = now;

    waterDistance = readUltrasonic();
    waterHeight   = max(0.0f, 120.0f - waterDistance); // konversi ke tinggi air
    currentLevel  = calculateLevel(waterDistance);

    handleLEDs();
    handleBuzzer();
    printSerialData();
    sendMQTT();
    sendHTTP();

    lastLevel = currentLevel;
  }
}

// ────────────────────────────────────────────────────────────
//  SENSOR ULTRASONIK
// ────────────────────────────────────────────────────────────
float readUltrasonic() {
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  long duration = pulseIn(PIN_ECHO, HIGH, 30000); // timeout 30ms
  if (duration == 0) return 999.0; // tidak ada objek / error

  float distance = (duration * 0.0343) / 2.0;
  return constrain(distance, 0.0, 400.0);
}

// ────────────────────────────────────────────────────────────
//  KALKULASI LEVEL BANJIR
// ────────────────────────────────────────────────────────────
FloodLevel calculateLevel(float dist) {
  if (dist > THRESHOLD_AMAN)    return AMAN;
  if (dist > THRESHOLD_WASPADA) return WASPADA;
  if (dist > THRESHOLD_SIAGA)   return SIAGA;
  return BAHAYA;
}

String levelToString(FloodLevel lvl) {
  switch (lvl) {
    case AMAN:    return "AMAN";
    case WASPADA: return "WASPADA";
    case SIAGA:   return "SIAGA";
    case BAHAYA:  return "BAHAYA";
    default:      return "UNKNOWN";
  }
}

int levelToCode(FloodLevel lvl) {
  return (int)lvl; // 0=AMAN, 1=WASPADA, 2=SIAGA, 3=BAHAYA
}

// ────────────────────────────────────────────────────────────
//  LED CONTROL
// ────────────────────────────────────────────────────────────
void handleLEDs() {
  // Matikan semua dulu
  digitalWrite(PIN_LED_AMAN,    LOW);
  digitalWrite(PIN_LED_WASPADA, LOW);
  digitalWrite(PIN_LED_SIAGA,   LOW);
  digitalWrite(PIN_LED_BAHAYA,  LOW);

  switch (currentLevel) {
    case AMAN:
      digitalWrite(PIN_LED_AMAN, HIGH);
      break;
    case WASPADA:
      digitalWrite(PIN_LED_AMAN,    HIGH);
      digitalWrite(PIN_LED_WASPADA, HIGH);
      break;
    case SIAGA:
      digitalWrite(PIN_LED_AMAN,    HIGH);
      digitalWrite(PIN_LED_WASPADA, HIGH);
      digitalWrite(PIN_LED_SIAGA,   HIGH);
      break;
    case BAHAYA:
      // Semua LED menyala + BAHAYA blinking ditangani buzzer timer
      digitalWrite(PIN_LED_AMAN,    HIGH);
      digitalWrite(PIN_LED_WASPADA, HIGH);
      digitalWrite(PIN_LED_SIAGA,   HIGH);
      digitalWrite(PIN_LED_BAHAYA,  HIGH);
      break;
  }
}

void ledTestSequence() {
  Serial.println("[LED] Menjalankan LED test sequence...");
  int leds[] = {PIN_LED_AMAN, PIN_LED_WASPADA, PIN_LED_SIAGA, PIN_LED_BAHAYA};
  for (int i = 0; i < 4; i++) {
    digitalWrite(leds[i], HIGH);
    delay(200);
    digitalWrite(leds[i], LOW);
  }
  // Semua ON sebentar
  for (int i = 0; i < 4; i++) digitalWrite(leds[i], HIGH);
  delay(300);
  for (int i = 0; i < 4; i++) digitalWrite(leds[i], LOW);
  Serial.println("[LED] Test selesai.");
}

// ────────────────────────────────────────────────────────────
//  BUZZER CONTROL
// ────────────────────────────────────────────────────────────
void handleBuzzer() {
  if (currentLevel == BAHAYA && !buzzerMuted) {
    // Buzzer beep pattern: 100ms ON, 200ms OFF
    unsigned long now = millis();
    if (now - buzzerTimer >= 300) {
      buzzerTimer = now;
      buzzerState = !buzzerState;
      digitalWrite(PIN_BUZZER, buzzerState ? HIGH : LOW);
    }
  } else {
    // Buzzer mati
    digitalWrite(PIN_BUZZER, LOW);
    buzzerState = false;
    // Reset mute jika level sudah aman
    if (currentLevel != BAHAYA) buzzerMuted = false;
  }
}

// ────────────────────────────────────────────────────────────
//  BUTTON HANDLER
// ────────────────────────────────────────────────────────────
void publishButtonEvent() {
  if (!mqttClient.connected()) return;

  StaticJsonDocument<200> doc;
  doc["event"]        = "button_press";
  doc["buzzer_muted"] = buzzerMuted;
  doc["level"]        = levelToString(currentLevel);
  doc["source"]       = "physical_button";

  char payload[200];
  serializeJson(doc, payload);

  bool ok = mqttClient.publish(MQTT_TOPIC_PUB, payload);
  Serial.printf("[BUTTON→MQTT] Publish event button %s\n", ok ? "OK" : "GAGAL");
}

void handleButton() {
  bool currentButtonState = digitalRead(PIN_BUTTON);

  // Deteksi falling edge (tombol ditekan)
  if (lastButtonState == HIGH && currentButtonState == LOW) {
    delay(50); // debounce
    if (digitalRead(PIN_BUTTON) == LOW) {
      if (currentLevel == BAHAYA || currentLevel == SIAGA) {
        buzzerMuted = !buzzerMuted;
        Serial.printf("[BUTTON] Buzzer %s\n", buzzerMuted ? "DIMATIKAN (mute)" : "DIAKTIFKAN kembali");

        // Langsung publish ke MQTT supaya dashboard tahu kondisi terbaru
        publishButtonEvent();
      } else {
        Serial.println("[BUTTON] Tidak ada kondisi bahaya aktif.");
      }
    }
  }
  lastButtonState = currentButtonState;
}

// ────────────────────────────────────────────────────────────
//  SERIAL PRINT (ArduinoJson)
// ────────────────────────────────────────────────────────────
void printSerialData() {
  StaticJsonDocument<256> doc;
  doc["device_id"]      = MQTT_CLIENT;
  doc["timestamp"]      = millis();
  doc["distance_cm"]    = round(waterDistance * 10) / 10.0;
  doc["water_height_cm"]= round(waterHeight * 10) / 10.0;
  doc["level"]          = levelToString(currentLevel);
  doc["level_code"]     = levelToCode(currentLevel);
  doc["buzzer_muted"]   = buzzerMuted;
  doc["buzzer_active"]  = (currentLevel == BAHAYA && !buzzerMuted);

  Serial.print("[DATA] ");
  serializeJson(doc, Serial);
  Serial.println();
}

// ────────────────────────────────────────────────────────────
//  MQTT PUBLISH
// ────────────────────────────────────────────────────────────
void sendMQTT() {
  if (!mqttClient.connected()) return;

  StaticJsonDocument<256> doc;
  doc["device_id"]      = MQTT_CLIENT;
  doc["timestamp"]      = millis();
  doc["distance_cm"]    = round(waterDistance * 10) / 10.0;
  doc["water_height_cm"]= round(waterHeight * 10) / 10.0;
  doc["level"]          = levelToString(currentLevel);
  doc["level_code"]     = levelToCode(currentLevel);
  doc["buzzer_muted"]   = buzzerMuted;

  char payload[256];
  serializeJson(doc, payload);

  bool ok = mqttClient.publish(MQTT_TOPIC_PUB, payload);
  Serial.printf("[MQTT] Publish %s → %s\n", ok ? "OK" : "GAGAL", MQTT_TOPIC_PUB);
}

// ────────────────────────────────────────────────────────────
//  HTTP POST ke MockAPI
// ────────────────────────────────────────────────────────────
void sendHTTP() {
  if (WiFi.status() != WL_CONNECTED) return;

  StaticJsonDocument<256> doc;
  doc["device_id"]      = MQTT_CLIENT;
  doc["distance_cm"]    = round(waterDistance * 10) / 10.0;
  doc["water_height_cm"]= round(waterHeight * 10) / 10.0;
  doc["level"]          = levelToString(currentLevel);
  doc["level_code"]     = levelToCode(currentLevel);
  doc["buzzer_muted"]   = buzzerMuted;

  char payload[256];
  serializeJson(doc, payload);

  HTTPClient http;
  http.begin(MOCKAPI_URL);
  http.addHeader("Content-Type", "application/json");

  int httpCode = http.POST(payload);
  if (httpCode > 0) {
    Serial.printf("[HTTP] POST → %d | Response: %s\n", httpCode, http.getString().c_str());
  } else {
    Serial.printf("[HTTP] POST GAGAL → Error: %s\n", http.errorToString(httpCode).c_str());
  }
  http.end();
}

// ────────────────────────────────────────────────────────────
//  MQTT CALLBACK (subscribe command)
// ────────────────────────────────────────────────────────────
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String msg = "";
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];

  Serial.printf("[MQTT] Pesan diterima → Topic: %s | Payload: %s\n", topic, msg.c_str());

  StaticJsonDocument<128> doc;
  DeserializationError err = deserializeJson(doc, msg);
  if (err) {
    Serial.println("[MQTT] JSON parsing gagal!");
    return;
  }

  if (doc.containsKey("command")) {
    String cmd = doc["command"].as<String>();
    if (cmd == "mute_buzzer") {
      buzzerMuted = true;
      Serial.println("[MQTT CMD] Buzzer dimute via remote.");
    } else if (cmd == "unmute_buzzer") {
      buzzerMuted = false;
      Serial.println("[MQTT CMD] Buzzer diaktifkan via remote.");
    }
  }
}

// ────────────────────────────────────────────────────────────
//  WiFi Connect
// ────────────────────────────────────────────────────────────
void connectWiFi() {
  Serial.printf("[WiFi] Menghubungkan ke %s", WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\n[WiFi] Terhubung! IP: %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\n[WiFi] Gagal terhubung. Coba lagi nanti...");
  }
}

// ────────────────────────────────────────────────────────────
//  MQTT Connect
// ────────────────────────────────────────────────────────────
void connectMQTT() {
  Serial.printf("[MQTT] Menghubungkan ke %s...", MQTT_HOST);
  int attempts = 0;
  while (!mqttClient.connected() && attempts < 5) {
    if (mqttClient.connect(MQTT_CLIENT, MQTT_USER, MQTT_PASS)) {
      Serial.println(" Terhubung!");
      mqttClient.subscribe(MQTT_TOPIC_SUB);
      Serial.printf("[MQTT] Subscribe ke: %s\n", MQTT_TOPIC_SUB);
    } else {
      Serial.printf(" Gagal (state=%d). Retry...\n", mqttClient.state());
      delay(2000);
      attempts++;
    }
  }
}

// ────────────────────────────────────────────────────────────
//  BANNER
// ────────────────────────────────────────────────────────────
void printBanner() {
  Serial.println();
  Serial.println("╔══════════════════════════════════════╗");
  Serial.println("║       FLOODWATCH - ESP32 D1R32       ║");
  Serial.println("║    Sistem Pendeteksi Banjir v1.0     ║");
  Serial.println("║  MQTT: shiftr.io | HTTP: MockAPI     ║");
  Serial.println("╚══════════════════════════════════════╝");
  Serial.println();
  Serial.println("[INFO] Threshold Level:");
  Serial.printf ("       > %d cm → AMAN\n",    THRESHOLD_AMAN);
  Serial.printf ("  %d - %d cm → WASPADA\n",   THRESHOLD_WASPADA, THRESHOLD_AMAN);
  Serial.printf ("  %d - %d cm → SIAGA\n",     THRESHOLD_SIAGA, THRESHOLD_WASPADA);
  Serial.printf ("       < %d cm → BAHAYA\n",  THRESHOLD_SIAGA);
  Serial.println();
}
