#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClient.h>
#include <Wire.h>
#include <RTClib.h>
#include <Servo.h>
#include <ArduinoJson.h>
#include <EEPROM.h>

// USER CONFIG
const char* WIFI_SSID = "NAMA_WIFI";
const char* WIFI_PASSWORD = "PW_WIFI";
const char* SERVER_BASE = "http://10.130.136.14:3000"; // IP komputer yang menjalankan backend
const char* DEVICE_ID = "smart-feeder-01";
const char* DEVICE_API_KEY = "API_KEY";

// PINS
#define IR_PIN D7
#define TRIG_PIN D0
#define ECHO_PIN D6
#define SERVO_PIN D5

// DEFAULTS
int openAngle = 5;
int closedAngle = 90;
unsigned long feedDurationMs = 1000;
float foodThresholdCm = 15.0;
unsigned long waitPetMs = 30UL * 60UL * 1000UL;
String schedule1 = "08:00";
String schedule2 = "17:00";

RTC_DS3231 rtc;
Servo feederServo;
WiFiClient wifiClient;

bool rtcReady = false;
bool feeding = false;
bool schedulePending = false;
bool servoAttached = false;
bool currentFeedAutomatic = false;
bool foodAlertSentThisSession = false;

// Deteksi IR langsung dan pencegahan trigger berulang
bool previousPetDetected = false;
bool irCooldownActive = false;

unsigned long lastIrFeedMs = 0;
const unsigned long IR_COOLDOWN_MS = 5000UL;

int pendingSlot = 0;
unsigned long pendingStart = 0;
unsigned long feedingStart = 0;
unsigned long lastTelemetry = 0;
unsigned long lastConfig = 0;
unsigned long lastPoll = 0;
unsigned long lastScheduleCheck = 0;
unsigned long lastPetPrint = 0;
int lastFeedDate1 = -1;
int lastFeedDate2 = -1;
int activeCommandId = -1;

const int EEPROM_SIZE = 32;
const uint32_t EEPROM_MAGIC = 0x53465031;

struct Persisted {
  uint32_t magic;
  int lastDate1;
  int lastDate2;
};

String url(const String& path) { return String(SERVER_BASE) + path; }

void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Menghubungkan WiFi");
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(500); Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi terhubung. IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi belum terhubung. Akan mencoba ulang.");
  }
}

bool httpRequest(const String& path, const String& method, const String& body, String& response) {
  if (WiFi.status() != WL_CONNECTED) return false;
  HTTPClient http;
  http.setTimeout(3500);
  if (!http.begin(wifiClient, url(path))) return false;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-Device-ID", DEVICE_ID);
  http.addHeader("X-Device-Key", DEVICE_API_KEY);
  int code = method == "POST" ? http.POST(body) : http.GET();
  if (code > 0) response = http.getString();
  http.end();
  return code >= 200 && code < 300;
}

void postEvent(const String& type, const String& note) {
  StaticJsonDocument<256> doc;
  doc["type"] = type; doc["note"] = note;
  String body; serializeJson(doc, body); String response;
  httpRequest("/api/device/event", "POST", body, response);
}

void loadPersisted() {
  EEPROM.begin(EEPROM_SIZE);
  Persisted p; EEPROM.get(0, p);
  if (p.magic == EEPROM_MAGIC) {
    lastFeedDate1 = p.lastDate1;
    lastFeedDate2 = p.lastDate2;
  } else {
    lastFeedDate1 = -1; lastFeedDate2 = -1;
  }
}
void savePersisted() {
  Persisted p = { EEPROM_MAGIC, lastFeedDate1, lastFeedDate2 };
  EEPROM.put(0, p); EEPROM.commit();
}

float readDistanceCm() {
  digitalWrite(TRIG_PIN, LOW); delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH); delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  unsigned long duration = pulseIn(ECHO_PIN, HIGH, 30000);
  if (duration == 0) return -1;
  return duration * 0.0343f / 2.0f;
}

bool foodAvailable(float distance) {
  return distance >= 0 && distance < foodThresholdCm;
}

bool petDetected() { return digitalRead(IR_PIN) == LOW; }

int dateKey(const DateTime& now) {
  return now.year() * 10000 + now.month() * 100 + now.day();
}

void loadServerConfig() {
  String response;
  if (!httpRequest("/api/device/config", "GET", "", response)) return;
  StaticJsonDocument<512> doc;
  if (deserializeJson(doc, response)) return;
  schedule1 = doc["schedule1"] | "08:00";
  schedule2 = doc["schedule2"] | "17:00";
  // Sudut servo dikunci dari firmware agar tidak ditimpa konfigurasi lama
  // yang mungkin masih tersimpan di backend/dashboard.
  feedDurationMs = constrain((unsigned long)(doc["feedDurationMs"] | 1000), 200UL, 10000UL);
  foodThresholdCm = 7.0;
  waitPetMs = (unsigned long)(doc["waitPetMinutes"] | 30) * 60000UL;
  Serial.println("Konfigurasi dari backend diperbarui.");
}

void startFeeding(const String& source, int commandId = -1) {
  if (!servoAttached) {
    feederServo.attach(SERVO_PIN);
    servoAttached = true;
    feederServo.write(closedAngle);
    delay(150);
  }

  feeding = true;
  activeCommandId = commandId;
  currentFeedAutomatic = (source == "automatic");
  foodAlertSentThisSession = false;

  // Kirim event sebelum membuka pintu.
  Serial.println("Pemberian pakan dimulai: " + source);
  if (source == "automatic") {
    postEvent("feeding_started", "Pemberian pakan otomatis dimulai.");
  }

  feederServo.write(openAngle);
  feedingStart = millis();
}

void finishFeeding() {
  feederServo.write(closedAngle);
  delay(700);
  feederServo.detach();
  servoAttached = false;
  feeding = false;
  Serial.println("Pintu ditutup. Pemberian pakan selesai.");

  
  if (currentFeedAutomatic) {
    if (pendingSlot == 1) lastFeedDate1 = dateKey(rtc.now());
    if (pendingSlot == 2) lastFeedDate2 = dateKey(rtc.now());
    if (pendingSlot != 0) savePersisted();
    pendingSlot = 0;
    schedulePending = false;
    postEvent("feeding_completed", "Pemberian pakan otomatis selesai.");
  }

  if (activeCommandId >= 0) {
    StaticJsonDocument<256> doc;
    doc["id"] = activeCommandId; doc["status"] = "completed"; doc["note"] = "Pemberian pakan manual selesai.";
    String body, response; serializeJson(doc, body);
    httpRequest("/api/device/command-result", "POST", body, response);
    activeCommandId = -1;
  }
}

void rejectManual(int id, const String& note) {
  StaticJsonDocument<256> doc;
  doc["id"] = id; doc["status"] = "rejected"; doc["note"] = note;
  String body, response; serializeJson(doc, body);
  httpRequest("/api/device/command-result", "POST", body, response);
}



void checkSchedule(const DateTime& now) {
  int today = dateKey(now);
  char current[6];
  snprintf(current, sizeof(current), "%02d:%02d", now.hour(), now.minute());

  Serial.print("RTC: "); Serial.print(current);
  Serial.print(" | Jadwal 1: "); Serial.print(schedule1);
  Serial.print(" | Jadwal 2: "); Serial.print(schedule2);
  Serial.print(" | Pending: "); Serial.print(schedulePending);
  Serial.print(" | Feeding: "); Serial.print(feeding);
  Serial.print(" | LastDate2: "); Serial.print(lastFeedDate2);
  Serial.print(" | Today: "); Serial.println(today);

  if (schedulePending || feeding) return;

  if (String(current) == schedule1 && lastFeedDate1 != today) {
    schedulePending = true;
    pendingSlot = 1;
    pendingStart = millis();
    Serial.println("JADWAL 1 TERDETEKSI!");
  } else if (String(current) == schedule2 && lastFeedDate2 != today) {
    schedulePending = true;
    pendingSlot = 2;
    pendingStart = millis();
    Serial.println("JADWAL 2 TERDETEKSI!");
  }
}


void processAutomatic() {
  if (!schedulePending || feeding) return;

  if (millis() - pendingStart > waitPetMs) {
    Serial.println("Waktu tunggu ketersediaan pakan habis; jadwal dilewati.");
    schedulePending = false; pendingSlot = 0;
    return;
  }

  float d = readDistanceCm();
  if (foodAvailable(d)) {
    Serial.println("Jadwal tiba dan pakan tersedia. Memulai pemberian pakan.");
    startFeeding("automatic");
  } else {
    if (!foodAlertSentThisSession) {
      Serial.println("Pakan kosong atau sensor ultrasonik tidak valid.");
      postEvent("food_unavailable", "Pakan kosong atau sensor tidak terbaca.");
      foodAlertSentThisSession = true;
    }
    delay(300);
  }
}

void processIrTrigger() {
  bool pet = petDetected();

  // Hanya memproses perubahan dari tidak terdeteksi
  // menjadi terdeteksi.
  bool newDetection = pet && !previousPetDetected;
  previousPetDetected = pet;

  if (!newDetection || feeding) return;

  // Cegah pemberian pakan berulang.
  if (irCooldownActive &&
      millis() - lastIrFeedMs < IR_COOLDOWN_MS) {
    Serial.println("IR terdeteksi, tetapi masih dalam cooldown.");
    return;
  }

  Serial.println("Hewan terdeteksi! Memeriksa ketersediaan pakan...");

  float distance = readDistanceCm();

  if (!foodAvailable(distance)) {
    Serial.println("Pakan kosong atau sensor ultrasonik tidak valid.");
    postEvent("food_unavailable",
              "Hewan terdeteksi, tetapi pakan tidak tersedia.");
    return;
  }

  // Jika sedang menunggu jadwal, deteksi ini sekaligus
  // menyelesaikan sesi jadwal tersebut.
  if (schedulePending) {
    if (pendingSlot == 1) lastFeedDate1 = dateKey(rtc.now());
    if (pendingSlot == 2) lastFeedDate2 = dateKey(rtc.now());

    savePersisted();
    schedulePending = false;
    pendingSlot = 0;
  }

  lastIrFeedMs = millis();
  irCooldownActive = true;

  startFeeding("automatic");

  Serial.println("Pemberian pakan dipicu langsung oleh sensor IR.");
}

void pollCommands() {
  String response;
  if (!httpRequest("/api/device/poll", "GET", "", response)) return;
  StaticJsonDocument<256> doc;
  if (deserializeJson(doc, response)) return;
  if (doc["command"].isNull()) return;
  int id = doc["command"]["id"] | -1;
  const char* type = doc["command"]["type"] | "";
  if (id < 0 || String(type) != "manual_feed" || feeding) return;

  float d = readDistanceCm();
  if (foodAvailable(d)) {
    startFeeding("manual", id);
  } else {
    rejectManual(id, "Pakan kosong atau sensor ultrasonik tidak valid.");
    postEvent("food_unavailable", "Permintaan manual ditolak: pakan kosong atau sensor tidak valid.");
  }
}

void sendTelemetry() {
  float d = readDistanceCm();
  bool pet = petDetected();
  StaticJsonDocument<384> doc;
  DateTime now = rtcReady ? rtc.now() : DateTime(2000,1,1,0,0,0);
  char stamp[25];
  snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d:%02d",
    now.year(), now.month(), now.day(), now.hour(), now.minute(), now.second());
  doc["rtcTime"] = stamp;
  doc["petDetected"] = pet;
  doc["distanceCm"] = d;
  doc["foodAvailable"] = foodAvailable(d);
  doc["feeding"] = feeding;
  doc["wifiRssi"] = WiFi.RSSI();
  String body, response; serializeJson(doc, body);
  httpRequest("/api/device/telemetry", "POST", body, response);
  Serial.print("FC-51: "); Serial.print(pet ? "TERDETEKSI" : "Tidak");
  Serial.print(" | HC-SR04: "); Serial.print(d);
  Serial.print(" cm | Pakan: "); Serial.println(foodAvailable(d) ? "Tersedia" : "Kosong/tidak valid");
}

void setup() {
  Serial.begin(115200);
  pinMode(IR_PIN, INPUT);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(TRIG_PIN, LOW);

  Wire.begin(D2, D1);
  if (rtc.begin()) {
    rtcReady = true;
    if (rtc.lostPower()) Serial.println("PERINGATAN: RTC kehilangan daya; atur waktu RTC.");
  } else {
    Serial.println("RTC tidak ditemukan. Jadwal otomatis dinonaktifkan.");
  }

  loadPersisted();
  lastFeedDate2 = -1;
  savePersisted();
  connectWiFi();
  loadServerConfig();

  // Servo tidak ditahan terus-menerus; hanya attach saat proses feeding.
  Serial.println("SMART PET FEEDER siap.");
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    static unsigned long lastReconnect = 0;
    if (millis() - lastReconnect > 10000) {
      lastReconnect = millis(); WiFi.disconnect(); WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    }
  }

  unsigned long nowMs = millis();
  processIrTrigger();
  if (nowMs - lastConfig >= 60000) {
    lastConfig = nowMs; loadServerConfig();
  }
  if (nowMs - lastPoll >= 3000) {
    lastPoll = nowMs; pollCommands();
  }
  if (rtcReady && nowMs - lastScheduleCheck >= 1000) {
    lastScheduleCheck = nowMs; checkSchedule(rtc.now());
  }
  processAutomatic();

  if (feeding && millis() - feedingStart >= feedDurationMs) {
    finishFeeding();
  }

  if (nowMs - lastTelemetry >= 5000) {
    lastTelemetry = nowMs; sendTelemetry();
  }
  delay(30);
}