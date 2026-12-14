#include <WiFi.h>
#include <PubSubClient.h>
#include <DHT.h>

// ===== SESUAIKAN =====
const char* WIFI_SSID = "NAMA_WIFI";
const char* WIFI_PASS = "PASSWORD_WIFI";
const char* MQTT_HOST = "broker.hivemq.com";
const char* TOPIK     = "peringatan-dini/kelompok1/data"; // ganti agar unik

const int PIN_UDARA = 34;  // MQ-135 (AO lewat pembagi tegangan)
const int PIN_DHT = 4;     // DATA DHT22
const int BUZZER = 14;     // lewat transistor
const int LED_HIJAU = 25, LED_KUNING = 26, LED_MERAH = 27; // opsional
DHT dht(PIN_DHT, DHT22);
const unsigned long PEMANASAN_MS = 30000;

WiFiClient net;
PubSubClient mqtt(net);
String status = "PEMANASAN";
unsigned long tBaca = 0, tKonek = 0;

// ===== FUNGSI KEANGGOTAAN =====
float naik(float x, float a, float b) { return constrain((x - a) / (b - a), 0.0f, 1.0f); }
float turun(float x, float a, float b) { return 1.0f - naik(x, a, b); }
float segitiga(float x, float a, float b, float c) { return min(naik(x, a, b), turun(x, b, c)); }

// ===== FUZZY SUGENO ORDE NOL =====
float hitungRisiko(float udara, float suhu) {
  float u[3] = { turun(udara, 25, 45), segitiga(udara, 25, 45, 65), naik(udara, 45, 65) };
  float t[3] = { turun(suhu, 32, 36), segitiga(suhu, 32, 36, 40), naik(suhu, 36, 40) };
  const float AMAN = 10, WASPADA = 55, BAHAYA = 95;
  const float aturan[3][3] = {   // baris: udara, kolom: suhu
    { AMAN,    AMAN,    WASPADA },
    { WASPADA, WASPADA, BAHAYA  },
    { BAHAYA,  BAHAYA,  BAHAYA  }
  };
  float atas = 0, bawah = 0;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) {
      float alpha = min(u[i], t[j]);
      atas += alpha * aturan[i][j];
      bawah += alpha;
    }
  return bawah > 0 ? atas / bawah : 0;
}

float bacaPersen(int pin) {
  long total = 0;
  for (int i = 0; i < 10; i++) { total += analogRead(pin); delay(2); }
  return (total / 10) * 100.0f / 4095.0f;
}

// Non-blocking: alarm tetap jalan walau WiFi/MQTT putus
void jagaKoneksi() {
  if (mqtt.connected() || millis() - tKonek < 5000) return;
  tKonek = millis();
  if (WiFi.status() != WL_CONNECTED) return;
  String id = "esp32-" + String((uint32_t)ESP.getEfuseMac(), HEX);
  Serial.println(mqtt.connect(id.c_str()) ? "MQTT terhubung" : "MQTT gagal");
}

void aturAlarm() {
  digitalWrite(LED_HIJAU, status == "AMAN");
  digitalWrite(LED_KUNING, status == "WASPADA" || status == "PEMANASAN");
  digitalWrite(LED_MERAH, status == "BAHAYA");
  digitalWrite(BUZZER, status == "BAHAYA" && (millis() / 300) % 2);
}

void setup() {
  Serial.begin(115200);
  dht.begin();
  pinMode(LED_HIJAU, OUTPUT); pinMode(LED_KUNING, OUTPUT);
  pinMode(LED_MERAH, OUTPUT); pinMode(BUZZER, OUTPUT);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  mqtt.setServer(MQTT_HOST, 1883);
}

void loop() {
  jagaKoneksi();
  mqtt.loop();

  if (millis() - tBaca >= 2000) {
    tBaca = millis();
    float udara = bacaPersen(PIN_UDARA);
    float suhu = dht.readTemperature();
    float lembap = dht.readHumidity();
    if (isnan(suhu) || isnan(lembap)) {  // DHT gagal: MQ-135 tetap dipantau
      Serial.println("DHT22 gagal dibaca");
      suhu = 0; lembap = 0;
    }
    float risiko = hitungRisiko(udara, suhu);

    if (millis() < PEMANASAN_MS) status = "PEMANASAN";
    else if (risiko < 35) status = "AMAN";
    else if (risiko < 70) status = "WASPADA";
    else status = "BAHAYA";

    char json[160];
    snprintf(json, sizeof(json),
             "{\"udara\":%.1f,\"suhu\":%.1f,\"lembap\":%.1f,\"risiko\":%.1f,\"status\":\"%s\"}",
             udara, suhu, lembap, risiko, status.c_str());
    Serial.println(json);
    if (mqtt.connected()) mqtt.publish(TOPIK, json);
  }
  aturAlarm();
}
