#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <DHT.h>
#include <esp_task_wdt.h>
#include "secrets.h"

// ===== PIN =====
const int PIN_UDARA = 34;   // MQ-135 (lewat pembagi tegangan)
const int PIN_DHT = 4;
const int BUZZER = 26;      // HIGH = bunyi
const int PIN_TOMBOL = 0;   // tombol BOOT = bisukan buzzer

// ===== PENGATURAN =====
const unsigned long PEMANASAN_MS = 60000;  // pemanasan MQ-135
const unsigned long BASELINE_MS = 10000;   // rata-rata 10 dtk terakhir pemanasan jadi acuan
const unsigned long BISU_MS = 60000;
const int WDT_DETIK = 20;
const float ALPHA = 0.3f;                  // filter EMA
const float UDARA_MAKS = 75.0f;            // batas mutlak -> langsung BAHAYA
const int TURUN_SIAP = 5;                  // 5 siklus (10 dtk) stabil sebelum status turun

DHT dht(PIN_DHT, DHT22);
WiFiClient net;
PubSubClient mqtt(net);
String topikStatus;
const char* NAMA[] = { "AMAN", "WASPADA", "BAHAYA" };

float udaraF = -1, basis = 0, basisJumlah = 0, suhu = 30, lembap = 0;
float riwayat[5]; int idx = 0, terisi = 0, basisN = 0;
int level = 0, hitungTurun = 0;
bool pemanasan = true;
unsigned long tBaca = 0, tKonek = 0, tWifi = 0, bisuSampai = 0;

// ===== FUNGSI KEANGGOTAAN =====
float naik(float x, float a, float b) { return constrain((x - a) / (b - a), 0.0f, 1.0f); }
float turun(float x, float a, float b) { return 1.0f - naik(x, a, b); }
float segitiga(float x, float a, float b, float c) { return min(naik(x, a, b), turun(x, b, c)); }

// ===== FUZZY SUGENO: delta udara x suhu x laju kenaikan =====
float hitungRisiko(float delta, float t, float laju) {
  float u[3] = { turun(delta, 5, 15), segitiga(delta, 5, 15, 30), naik(delta, 15, 30) };
  float s[3] = { turun(t, 32, 36), segitiga(t, 32, 36, 40), naik(t, 36, 40) };
  float l[3] = { turun(laju, 1, 3), segitiga(laju, 1, 3, 6), naik(laju, 3, 6) };
  const float NILAI[3] = { 10, 55, 95 };  // AMAN, WASPADA, BAHAYA
  // R[laju][udara][suhu] -> 0 AMAN, 1 WASPADA, 2 BAHAYA
  const uint8_t R[3][3][3] = {
    { {0,0,1}, {1,1,2}, {2,2,2} },   // laju lambat
    { {0,1,1}, {1,2,2}, {2,2,2} },   // laju sedang
    { {1,1,2}, {2,2,2}, {2,2,2} }    // laju cepat
  };
  float atas = 0, bawah = 0;
  for (int a = 0; a < 3; a++)
    for (int b = 0; b < 3; b++)
      for (int c = 0; c < 3; c++) {
        float alpha = min(min(l[a], u[b]), s[c]);
        atas += alpha * NILAI[R[a][b][c]];
        bawah += alpha;
      }
  return bawah > 0 ? atas / bawah : 0;
}

float bacaPersen(int pin) {
  long total = 0;
  for (int i = 0; i < 10; i++) { total += analogRead(pin); delay(2); }
  return (total / 10) * 100.0f / 4095.0f;
}

// ===== KONEKSI (tanpa blocking lama, alarm lokal tetap jalan) =====
void jagaWifi() {
  if (WiFi.status() == WL_CONNECTED || millis() - tWifi < 10000) return;
  tWifi = millis();
  Serial.println("WiFi putus, menyambung ulang...");
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_PASS);
}

void jagaMqtt() {
  if (mqtt.connected() || WiFi.status() != WL_CONNECTED || millis() - tKonek < 5000) return;
  tKonek = millis();
  String id = "esp32-" + String((uint32_t)ESP.getEfuseMac(), HEX);
  // Last Will: broker otomatis menandai "offline" jika ESP32 mati/putus
  if (mqtt.connect(id.c_str(), nullptr, nullptr, topikStatus.c_str(), 0, true, "offline")) {
    mqtt.publish(topikStatus.c_str(), "online", true);
    Serial.println("MQTT terhubung");
  } else {
    Serial.println("MQTT gagal");
  }
}

// ===== ALARM + TOMBOL =====
void cekTombol() {
  static bool lalu = HIGH;
  bool kini = digitalRead(PIN_TOMBOL);
  if (lalu == HIGH && kini == LOW && level > 0) bisuSampai = millis() + BISU_MS;
  lalu = kini;
}

void aturAlarm() {
  bool bunyi = false;
  if (millis() >= bisuSampai) {
    if (level == 2) bunyi = (millis() / 300) % 2;          // BAHAYA: beep cepat
    else if (level == 1) bunyi = millis() % 3000 < 100;    // WASPADA: beep pendek
  }
  digitalWrite(BUZZER, bunyi);
}

void aktifkanWdt() {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  esp_task_wdt_config_t cfg = { .timeout_ms = WDT_DETIK * 1000, .idle_core_mask = 0, .trigger_panic = true };
  esp_task_wdt_reconfigure(&cfg);
#else
  esp_task_wdt_init(WDT_DETIK, true);
#endif
  esp_task_wdt_add(NULL);
}

void setup() {
  Serial.begin(115200);
  pinMode(BUZZER, OUTPUT);
  pinMode(PIN_TOMBOL, INPUT_PULLUP);
  dht.begin();
  topikStatus = String(TOPIK) + "/status";
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  tWifi = millis();
  mqtt.setServer(MQTT_HOST, 1883);
  mqtt.setSocketTimeout(3);
  aktifkanWdt();
}

void loop() {
  esp_task_wdt_reset();
  jagaWifi();
  jagaMqtt();
  mqtt.loop();
  cekTombol();

  if (millis() - tBaca >= 2000) {
    tBaca = millis();

    // 1. Baca + filter
    float mentah = bacaPersen(PIN_UDARA);
    udaraF = (udaraF < 0) ? mentah : ALPHA * mentah + (1 - ALPHA) * udaraF;
    float t = dht.readTemperature(), h = dht.readHumidity();
    if (isnan(t) || isnan(h)) Serial.println("DHT gagal dibaca, pakai nilai terakhir");
    else { suhu = t; lembap = h; }

    // 2. Laju kenaikan (selisih 10 detik)
    float lama = riwayat[idx];
    bool penuh = terisi >= 5;
    riwayat[idx] = udaraF; idx = (idx + 1) % 5; if (terisi < 5) terisi++;
    float laju = penuh ? max(0.0f, udaraF - lama) : 0;

    // 3. Pemanasan + baseline otomatis
    if (pemanasan) {
      if (millis() >= PEMANASAN_MS - BASELINE_MS) { basisJumlah += udaraF; basisN++; }
      if (millis() >= PEMANASAN_MS) {
        basis = basisN ? basisJumlah / basisN : udaraF;
        pemanasan = false;
      }
    }

    // 4. Fuzzy + histeresis
    float delta = max(0.0f, udaraF - basis);
    float risiko = pemanasan ? 0 : hitungRisiko(delta, suhu, laju);
    if (!pemanasan) {
      int baru = risiko < 40 ? 0 : (risiko < 70 ? 1 : 2);
      if (udaraF >= UDARA_MAKS) baru = 2;
      if (baru > level) { level = baru; hitungTurun = 0; bisuSampai = 0; }  // naik: langsung
      else if (baru < level) { if (++hitungTurun >= TURUN_SIAP) { level = baru; hitungTurun = 0; } }
      else hitungTurun = 0;
    }

    // 5. Kirim
    char json[256];
    snprintf(json, sizeof(json),
             "{\"udara\":%.1f,\"suhu\":%.1f,\"lembap\":%.1f,\"risiko\":%.1f,\"laju\":%.1f,\"basis\":%.1f,\"mute\":%s,\"status\":\"%s\"}",
             udaraF, suhu, lembap, risiko, laju, basis, millis() < bisuSampai ? "true" : "false",
             pemanasan ? "PEMANASAN" : NAMA[level]);
    Serial.println(json);
    if (mqtt.connected()) mqtt.publish(TOPIK, json);
  }
  aturAlarm();
}