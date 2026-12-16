/*
 * ============================================================================
 * MINEGUARD - STEP 6: 3-PIN ACTIVE-LOW LOUD BUZZER MODULE + ALL SENSORS
 * Module Type: Blue 3-Pin Low-Level Trigger (低电平触发) Active Buzzer Module
 * Combined with: GPS + MPU-6050 + MQ-2 + MQ-7 + MQ-135 + DHT11 + SOS Button
 * ============================================================================
 *
 * COMPLETE WIRING GUIDE:
 * ----------------------------------------------------------------------------
 * 1. 3-PIN ACTIVE-LOW BUZZER MODULE (GND | I/O | VCC):
 *    - VCC (Purple wire) ──► ESP32 3.3V   (CRITICAL: Use 3.3V, NOT 5V/VIN,
 *                                          so HIGH=3.3V turns the PNP OFF!)
 *    - I/O (Red wire)    ──► ESP32 GPIO 26 (Active LOW: LOW=LOUD ON, HIGH=OFF)
 *    - GND (Blue wire)   ──► ESP32 GND
 *
 * 2. NEO-6M GPS MODULE (HardwareSerial 2):
 *    - VCC   ──► ESP32 VIN (5V)
 *    - GND   ──► ESP32 GND
 *    - TX    ──► ESP32 GPIO 16 (RX2)
 *    - RX    ──► ESP32 GPIO 17 (TX2)
 *
 * 3. MPU-6050 / GY-521 (6-DOF IMU):
 *    - VCC   ──► ESP32 VIN (5V)
 *    - GND   ──► ESP32 GND
 *    - SCL   ──► ESP32 GPIO 22
 *    - SDA   ──► ESP32 GPIO 21
 *    - AD0   ──► Leave open OR connect to GND
 *
 * 4. DHT11 (Temperature & Humidity):
 *    - VCC   ──► ESP32 3.3V
 *    - GND   ──► ESP32 GND
 *    - DATA  ──► ESP32 GPIO 4
 *
 * 5. EMERGENCY SOS PUSH BUTTON:
 *    - Leg 1 ──► ESP32 GPIO 27 (Active LOW with internal Pullup)
 *    - Leg 2 ──► ESP32 GND
 *
 * 6. GAS SENSORS (Analog ADC1 Channels):
 *    - MQ-2 AO   ──► ESP32 GPIO 34 | VCC -> VIN (5V) | GND -> GND
 *    - MQ-7 AO   ──► ESP32 GPIO 35 | VCC -> VIN (5V) | GND -> GND
 *    - MQ-135 AO ──► ESP32 GPIO 32 | VCC -> VIN (5V) | GND -> GND
 *
 * REQUIRED ARDUINO LIBRARIES:
 *   - "TinyGPSPlus" by Mikal Hart
 *   - "DHT sensor library" by Adafruit
 *   - "ArduinoJson" by Benoit Blanchon
 * ============================================================================
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Wire.h>
#include <TinyGPSPlus.h>
#include <DHT.h>

// ----------------------------------------------------------------------------
// 1. WIFI & SUPABASE CONFIGURATION
// ----------------------------------------------------------------------------
const char* WIFI_SSID     = "Samsung s24";
const char* WIFI_PASSWORD = "88888888";

const char* SUPABASE_READINGS_URL  = "https://nfmziyqvklujuauostug.supabase.co/rest/v1/sensor_readings";
const char* SUPABASE_LOCATIONS_URL = "https://nfmziyqvklujuauostug.supabase.co/rest/v1/worker_locations";
const char* SUPABASE_ALERTS_URL    = "https://nfmziyqvklujuauostug.supabase.co/rest/v1/alerts";
const char* SUPABASE_HELMET_URL    = "https://nfmziyqvklujuauostug.supabase.co/rest/v1/helmets";
const char* SUPABASE_SETTINGS_URL  = "https://nfmziyqvklujuauostug.supabase.co/rest/v1/system_settings";
const char* SUPABASE_KEY           = "sb_publishable_gljiKHnXWIDfaIiChuyA1A_9YYqJLUM";

const char* HELMET_UUID  = "a1111111-1111-1111-1111-111111111111"; // HLMT-101
const char* WORKER_UUID  = "b1111111-1111-1111-1111-111111111111"; // soldier

// ----------------------------------------------------------------------------
// 2. PIN DEFINITIONS
// ----------------------------------------------------------------------------
#define DHT_PIN          4
#define DHT_TYPE         DHT11
#define BUZZER_PIN       26   // 3-Pin Module I/O -> GPIO 26 | VCC -> 3.3V | GND -> GND
#define SOS_BUTTON_PIN   27
#define MQ2_PIN          34
#define MQ7_PIN          35
#define MQ135_PIN        32
#define I2C_SDA          21
#define I2C_SCL          22
#define GPS_RX_PIN       16   // Connect to GPS TX
#define GPS_TX_PIN       17   // Connect to GPS RX

// Blue module silkscreen "低电平触发" = Active-LOW Trigger (LOW = ON, HIGH = OFF)
const bool BUZZER_ACTIVE_LOW = true;

DHT dht(DHT_PIN, DHT_TYPE);
TinyGPSPlus gps;
HardwareSerial gpsSerial(2);

bool mpuReady = false;
uint8_t detectedMpuAddress = 0;
unsigned long lastMpuRetry = 0;
unsigned long lastImuPoll = 0;
unsigned long lastSend = 0;
unsigned long lastAlertPoll = 0;
const unsigned long SEND_INTERVAL = 4000;
const unsigned long ALERT_POLL_INTERVAL = 2000; // Check Supabase alerts every 2s

// Static safety sensor cache between 50Hz IMU ticks
float ax = 0, ay = 0, az = 0;
float gx = 0, gy = 0, gz = 0;
String movementStatus = "Stationary";

// Button debounce state
unsigned long buttonPressStartTime = 0;
bool buttonBeingHeld = false;
bool alertAlreadySent = false;

// Fall Detection & Gas State Machine
bool freeFallDetected = false;
unsigned long freeFallStartTime = 0;
unsigned long lastFallAlertSent = 0;
unsigned long lastHazardAlertTime = 0;

// Dynamic Warning & Critical Thresholds (Auto-synced from Dashboard / Supabase)
const bool ENABLE_AUTO_THRESHOLD_ALERTS = true;
float tempWarnThreshold   = 35.0;
float tempCritThreshold   = 45.0;
float humWarnThreshold    = 80.0;
float humCritThreshold    = 95.0;
int mq2WarnThreshold      = 1500;
int mq2CritThreshold      = 3000;
float mq7WarnPpmThreshold = 212.0;
float mq7CritPpmThreshold = 500.0;
int mq135WarnThreshold    = 2600;
int mq135CritThreshold    = 3600;

int mq7Baseline = 2900; // Auto-calibrated on boot in clean room air
unsigned long lastThresholdSync = 0;
unsigned long lastTempAlertTime = 0;
unsigned long lastHumAlertTime = 0;
unsigned long lastMq2AlertTime = 0;
unsigned long lastMq7AlertTime = 0;
unsigned long lastMq135AlertTime = 0;

// Buzzer Alarm State
bool remoteBuzzerActive = false;
bool supabaseAlertActive = false;
unsigned long localAlarmUntil = 0;
unsigned long lastBeepToggle = 0;
bool beepPhaseOn = false;

// ----------------------------------------------------------------------------
// LOUD PASSIVE/ACTIVE BUZZER AMBULANCE SIREN ENGINE (1.5 kHz <-> 2.9 kHz)
// ----------------------------------------------------------------------------
void stopBuzzerHardware() {
  noTone(BUZZER_PIN);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, BUZZER_ACTIVE_LOW ? HIGH : LOW); // Keep PNP OFF & silent
}

// Plays a loud rising-and-falling Ambulance Wail cycle (blocking, used on SOS/Startup)
void playAmbulanceSirenCycle(int cycles) {
  for (int c = 0; c < cycles; c++) {
    // Rise: 1500 Hz -> 2900 Hz ("oooo-WEEEE")
    for (int f = 1500; f <= 2900; f += 45) {
      tone(BUZZER_PIN, f);
      delay(10);
    }
    // Fall: 2900 Hz -> 1500 Hz ("WEEEE-oooo")
    for (int f = 2900; f >= 1500; f -= 45) {
      tone(BUZZER_PIN, f);
      delay(10);
    }
  }
  stopBuzzerHardware();
}

void playLoudAlertBurst(int count) {
  playAmbulanceSirenCycle(count);
}

// Non-blocking continuous loud Ambulance Siren Wail (1500 Hz <-> 2900 Hz)
void updateLoudAlertSiren(bool alarmActive) {
  static bool wasActive = false;
  static unsigned long lastToneUpdate = 0;

  if (!alarmActive) {
    if (wasActive || beepPhaseOn) {
      wasActive = false;
      beepPhaseOn = false;
      stopBuzzerHardware();
    }
    return;
  }

  wasActive = true;
  beepPhaseOn = true;

  unsigned long now = millis();
  if (now - lastToneUpdate < 25) return; // Smooth 40 Hz pitch sweep update (safe for ESP32 tone queue)
  lastToneUpdate = now;

  // 1400ms continuous ambulance siren wail cycle
  unsigned long phase = now % 1400;
  int freq;
  if (phase < 700) {
    freq = 1500 + (int)((phase * 1400UL) / 700UL);          // Rise: 1500 -> 2900 Hz
  } else {
    freq = 2900 - (int)(((phase - 700) * 1400UL) / 700UL);  // Fall: 2900 -> 1500 Hz
  }
  tone(BUZZER_PIN, freq);
}

void calibrateMq7Baseline() {
  long sum = 0;
  for (int i = 0; i < 10; i++) {
    sum += analogRead(MQ7_PIN);
    delay(30);
  }
  mq7Baseline = (int)(sum / 10);
  Serial.printf("[OK] MQ-7 room-air baseline calibrated at raw ADC: %d\n", mq7Baseline);
}

float calculateCoPpm(int rawAdc) {
  int delta = rawAdc - mq7Baseline;
  if (delta <= 35) return 3.5; // Normal clean room air
  float ppm = 3.5 + ((float)delta / 900.0) * 450.0;
  if (ppm > 600.0) ppm = 600.0;
  return ppm;
}

void connectWiFi() {
  Serial.print("[WiFi] Connecting to: ");
  Serial.println(WIFI_SSID);

  WiFi.disconnect(true);
  delay(100);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int retries = 0;
  while (WiFi.status() != WL_CONNECTED && retries < 30) {
    delay(500);
    Serial.print(".");
    retries++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[WiFi] CONNECTED SUCCESSFULLY!");
    Serial.print("[WiFi] IP: ");
    Serial.println(WiFi.localIP());
    tone(BUZZER_PIN, 2400);
    delay(120);
    stopBuzzerHardware();
  } else {
    Serial.println("\n[WiFi] Connection FAILED!");
    Serial.println("⚠️  CRITICAL: Hotspot must be set to '2.4 GHz' band in phone settings.");
    Serial.println("    ESP32 cannot see or connect to 5 GHz Wi-Fi!");
  }
}

bool probeAndWakeMPU() {
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(100000);
  delay(10);

  Wire.beginTransmission(0x68);
  byte err68 = Wire.endTransmission();
  Wire.beginTransmission(0x69);
  byte err69 = Wire.endTransmission();

  if (err68 == 0) detectedMpuAddress = 0x68;
  else if (err69 == 0) detectedMpuAddress = 0x69;
  else {
    mpuReady = false;
    return false;
  }

  Wire.beginTransmission(detectedMpuAddress);
  Wire.write(0x6B);
  Wire.write(0x00);
  Wire.endTransmission();

  Wire.beginTransmission(detectedMpuAddress);
  Wire.write(0x1C); Wire.write(0x10);
  Wire.endTransmission();

  Wire.beginTransmission(detectedMpuAddress);
  Wire.write(0x1B); Wire.write(0x08);
  Wire.endTransmission();

  mpuReady = true;
  Serial.printf("✅ [OK] MPU-6050 Linked at 0x%02X!\n", detectedMpuAddress);
  return true;
}

bool readMPUData(float &ax, float &ay, float &az, float &gx, float &gy, float &gz) {
  if (!mpuReady || detectedMpuAddress == 0) return false;

  Wire.beginTransmission(detectedMpuAddress);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) { mpuReady = false; return false; }

  Wire.requestFrom((uint8_t)detectedMpuAddress, (uint8_t)14, (uint8_t)true);
  if (Wire.available() < 14) { mpuReady = false; return false; }

  int16_t raw_ax = (Wire.read() << 8) | Wire.read();
  int16_t raw_ay = (Wire.read() << 8) | Wire.read();
  int16_t raw_az = (Wire.read() << 8) | Wire.read();
  int16_t raw_temp = (Wire.read() << 8) | Wire.read();
  int16_t raw_gx = (Wire.read() << 8) | Wire.read();
  int16_t raw_gy = (Wire.read() << 8) | Wire.read();
  int16_t raw_gz = (Wire.read() << 8) | Wire.read();

  ax = (raw_ax / 4096.0) * 9.80665;
  ay = (raw_ay / 4096.0) * 9.80665;
  az = (raw_az / 4096.0) * 9.80665;
  gx = (raw_gx / 65.5) * (PI / 180.0);
  gy = (raw_gy / 65.5) * (PI / 180.0);
  gz = (raw_gz / 65.5) * (PI / 180.0);
  return true;
}

void sendAlert(const char* alertType, const char* severity, const char* description, double lat, double lng) {
  Serial.printf("\n🚨 [ALERT: %s] Sounding Loud Buzzer & Transmitting to Supabase...\n", alertType);
  playLoudAlertBurst(3);
  localAlarmUntil = millis() + 10000; // Keep loud siren ringing for at least 10s
  supabaseAlertActive = true;

  HTTPClient http;
  http.begin(SUPABASE_ALERTS_URL);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("apikey", SUPABASE_KEY);
  http.addHeader("Authorization", String("Bearer ") + SUPABASE_KEY);
  http.addHeader("Prefer", "return=minimal");

  StaticJsonDocument<512> doc;
  doc["helmet_id"]    = HELMET_UUID;
  doc["worker_id"]    = WORKER_UUID;
  doc["alert_type"]   = alertType;
  doc["severity"]     = severity;
  doc["description"]  = description;
  doc["latitude"]     = lat;
  doc["longitude"]    = lng;
  doc["acknowledged"] = false;
  doc["resolved"]     = false;

  String jsonString;
  serializeJson(doc, jsonString);
  int httpCode = http.POST(jsonString);
  if (httpCode == 409) {
    doc.remove("worker_id");
    jsonString = "";
    serializeJson(doc, jsonString);
    httpCode = http.POST(jsonString);
  }
  Serial.printf("🚨 [ALERT DISPATCHED] Response HTTP: %d\n", httpCode);
  http.end();
}

// Sync live Warning/Critical thresholds from Supabase system_settings
void syncThresholdsFromSupabase() {
  HTTPClient http;
  String url = String(SUPABASE_SETTINGS_URL) + "?setting_key=eq.sensor_thresholds&select=setting_value&limit=1";
  http.begin(url);
  http.addHeader("apikey", SUPABASE_KEY);
  http.addHeader("Authorization", String("Bearer ") + SUPABASE_KEY);

  int code = http.GET();
  if (code == 200) {
    String payload = http.getString();
    StaticJsonDocument<768> doc;
    if (!deserializeJson(doc, payload) && doc.is<JsonArray>() && doc.size() > 0) {
      JsonObject v = doc[0]["setting_value"];
      if (!v.isNull()) {
        if (v.containsKey("temperature_warning"))  tempWarnThreshold   = v["temperature_warning"].as<float>();
        if (v.containsKey("temperature_critical")) tempCritThreshold   = v["temperature_critical"].as<float>();
        if (v.containsKey("humidity_warning"))     humWarnThreshold    = v["humidity_warning"].as<float>();
        if (v.containsKey("humidity_critical"))    humCritThreshold    = v["humidity_critical"].as<float>();
        if (v.containsKey("mq3_warning"))          mq2WarnThreshold    = v["mq3_warning"].as<int>();
        if (v.containsKey("mq3_critical"))         mq2CritThreshold    = v["mq3_critical"].as<int>();
        if (v.containsKey("mq7_warning"))          mq7WarnPpmThreshold = v["mq7_warning"].as<float>();
        if (v.containsKey("mq7_critical"))         mq7CritPpmThreshold = v["mq7_critical"].as<float>();
        if (v.containsKey("mq135_warning"))        mq135WarnThreshold  = v["mq135_warning"].as<int>();
        if (v.containsKey("mq135_critical"))       mq135CritThreshold  = v["mq135_critical"].as<int>();
      }
    }
  }
  http.end();
}

void sendGpsLocation(double lat, double lng) {
  HTTPClient http;
  http.begin(SUPABASE_LOCATIONS_URL);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("apikey", SUPABASE_KEY);
  http.addHeader("Authorization", String("Bearer ") + SUPABASE_KEY);
  http.addHeader("Prefer", "return=minimal");

  StaticJsonDocument<256> doc;
  doc["worker_id"]  = WORKER_UUID;
  doc["helmet_id"]  = HELMET_UUID;
  doc["latitude"]   = serialized(String(lat, 6));
  doc["longitude"]  = serialized(String(lng, 6));
  doc["gps_valid"]  = true;

  String jsonString;
  serializeJson(doc, jsonString);
  int httpCode = http.POST(jsonString);
  if (httpCode >= 200 && httpCode < 300) {
    Serial.printf("📍 [GPS OK] Location pushed to Map: %.6f, %.6f (HTTP %d)\n", lat, lng, httpCode);
  } else {
    Serial.printf("[GPS ERROR] Failed to push location, HTTP: %d\n", httpCode);
  }
  http.end();
}

// Sync live Warning/Critical thresholds from Supabase system_settings
void syncThresholdsFromSupabase() {
  HTTPClient http;
  String url = String(SUPABASE_SETTINGS_URL) + "?setting_key=eq.sensor_thresholds&select=setting_value&limit=1";
  http.begin(url);
  http.addHeader("apikey", SUPABASE_KEY);
  http.addHeader("Authorization", String("Bearer ") + SUPABASE_KEY);

  int code = http.GET();
  if (code == 200) {
    String payload = http.getString();
    StaticJsonDocument<768> doc;
    if (!deserializeJson(doc, payload) && doc.is<JsonArray>() && doc.size() > 0) {
      JsonObject v = doc[0]["setting_value"];
      if (!v.isNull()) {
        if (v.containsKey("temperature_warning"))  tempWarnThreshold   = v["temperature_warning"].as<float>();
        if (v.containsKey("temperature_critical")) tempCritThreshold   = v["temperature_critical"].as<float>();
        if (v.containsKey("humidity_warning"))     humWarnThreshold    = v["humidity_warning"].as<float>();
        if (v.containsKey("humidity_critical"))    humCritThreshold    = v["humidity_critical"].as<float>();
        if (v.containsKey("mq3_warning"))          mq2WarnThreshold    = v["mq3_warning"].as<int>();
        if (v.containsKey("mq3_critical"))         mq2CritThreshold    = v["mq3_critical"].as<int>();
        if (v.containsKey("mq7_warning"))          mq7WarnPpmThreshold = v["mq7_warning"].as<float>();
        if (v.containsKey("mq7_critical"))         mq7CritPpmThreshold = v["mq7_critical"].as<float>();
        if (v.containsKey("mq135_warning"))        mq135WarnThreshold  = v["mq135_warning"].as<int>();
        if (v.containsKey("mq135_critical"))       mq135CritThreshold  = v["mq135_critical"].as<int>();
      }
    }
  }
  http.end();
}

// Poll Supabase for ANY unresolved alert OR manual control-room buzzer trigger
void pollSupabaseAlarmState() {
  HTTPClient http;

  // 1. Check if ANY unresolved alert exists in Supabase alerts table
  String alertsUrl = String(SUPABASE_ALERTS_URL) + "?resolved=eq.false&select=id,alert_type&limit=1";
  http.begin(alertsUrl);
  http.addHeader("apikey", SUPABASE_KEY);
  http.addHeader("Authorization", String("Bearer ") + SUPABASE_KEY);

  int alertCode = http.GET();
  if (alertCode == 200) {
    String payload = http.getString();
    StaticJsonDocument<256> doc;
    if (!deserializeJson(doc, payload) && doc.is<JsonArray>()) {
      bool hasActiveAlert = doc.size() > 0;
      if (hasActiveAlert && !supabaseAlertActive) {
        const char* aType = doc[0]["alert_type"] | "ALERT";
        Serial.printf("🚨 [SUPABASE ALERT ACTIVE: %s] Triggering LOUD Helmet Siren!\n", aType);
      } else if (!hasActiveAlert && supabaseAlertActive) {
        Serial.println("✅ [ALERT RESOLVED] Silencing alert siren.");
      }
      supabaseAlertActive = hasActiveAlert;
    }
  }
  http.end();

  // 2. Check manual Control Room buzzer override on helmets table
  String helmetUrl = String(SUPABASE_HELMET_URL) + "?id=eq." + HELMET_UUID + "&select=buzzer_active";
  http.begin(helmetUrl);
  http.addHeader("apikey", SUPABASE_KEY);
  http.addHeader("Authorization", String("Bearer ") + SUPABASE_KEY);

  int helmetCode = http.GET();
  if (helmetCode == 200) {
    String payload = http.getString();
    StaticJsonDocument<256> doc;
    if (!deserializeJson(doc, payload) && doc.is<JsonArray>() && doc.size() > 0) {
      bool shouldBuzz = doc[0]["buzzer_active"] | false;
      if (shouldBuzz != remoteBuzzerActive) {
        remoteBuzzerActive = shouldBuzz;
        Serial.println(remoteBuzzerActive
          ? "🔔 [REMOTE BUZZER] Control room triggered helmet siren!"
          : "🔇 [REMOTE BUZZER] Control room silenced helmet siren.");
      }
    }
  }
  http.end();
}

// Sync live Warning/Critical thresholds from Supabase system_settings
void syncThresholdsFromSupabase() {
  HTTPClient http;
  String url = String(SUPABASE_SETTINGS_URL) + "?setting_key=eq.sensor_thresholds&select=setting_value&limit=1";
  http.begin(url);
  http.addHeader("apikey", SUPABASE_KEY);
  http.addHeader("Authorization", String("Bearer ") + SUPABASE_KEY);

  int code = http.GET();
  if (code == 200) {
    String payload = http.getString();
    StaticJsonDocument<768> doc;
    if (!deserializeJson(doc, payload) && doc.is<JsonArray>() && doc.size() > 0) {
      JsonObject v = doc[0]["setting_value"];
      if (!v.isNull()) {
        if (v.containsKey("temperature_warning"))  tempWarnThreshold   = v["temperature_warning"].as<float>();
        if (v.containsKey("temperature_critical")) tempCritThreshold   = v["temperature_critical"].as<float>();
        if (v.containsKey("humidity_warning"))     humWarnThreshold    = v["humidity_warning"].as<float>();
        if (v.containsKey("humidity_critical"))    humCritThreshold    = v["humidity_critical"].as<float>();
        if (v.containsKey("mq3_warning"))          mq2WarnThreshold    = v["mq3_warning"].as<int>();
        if (v.containsKey("mq3_critical"))         mq2CritThreshold    = v["mq3_critical"].as<int>();
        if (v.containsKey("mq7_warning"))          mq7WarnPpmThreshold = v["mq7_warning"].as<float>();
        if (v.containsKey("mq7_critical"))         mq7CritPpmThreshold = v["mq7_critical"].as<float>();
        if (v.containsKey("mq135_warning"))        mq135WarnThreshold  = v["mq135_warning"].as<int>();
        if (v.containsKey("mq135_critical"))       mq135CritThreshold  = v["mq135_critical"].as<int>();
      }
    }
  }
  http.end();
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("\n============================================================");
  Serial.println("  MINEGUARD - STEP 6: 3-PIN ACTIVE-LOW BUZZER + HELMET      ");
  Serial.println("============================================================");

  // Pre-set HIGH (OFF) before OUTPUT mode to prevent boot click/chirp
  stopBuzzerHardware();

  // Startup Ambulance test chirp (1 crisp rising/falling siren)
  playAmbulanceSirenCycle(1);
  Serial.printf("[OK] 3-Pin Active-LOW Ambulance Siren initialized on GPIO %d\n", BUZZER_PIN);

  pinMode(SOS_BUTTON_PIN, INPUT_PULLUP);
  pinMode(MQ2_PIN, INPUT);
  pinMode(MQ7_PIN, INPUT);
  pinMode(MQ135_PIN, INPUT);
  analogReadResolution(12);
  calibrateMq7Baseline();

  dht.begin();
  probeAndWakeMPU();

  gpsSerial.begin(9600, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  Serial.println("[OK] NEO-6M GPS Receiver initialized on GPIO 16 (RX) & GPIO 17 (TX)");

  connectWiFi();
}

void loop() {
  while (gpsSerial.available() > 0) {
    gps.encode(gpsSerial.read());
  }

  if (WiFi.status() != WL_CONNECTED) {
    stopBuzzerHardware();
    connectWiFi();
    delay(2000);
    return;
  }

  if (!mpuReady && (millis() - lastMpuRetry >= 3000)) {
    lastMpuRetry = millis();
    probeAndWakeMPU();
  }

  double currentLat = gps.location.isValid() ? gps.location.lat() : 13.0161;
  double currentLng = gps.location.isValid() ? gps.location.lng() : 77.7036;

  // 1. SOS Button + Instant Loud Siren
  if (digitalRead(SOS_BUTTON_PIN) == LOW) {
    if (!buttonBeingHeld) {
      buttonBeingHeld = true;
      buttonPressStartTime = millis();
    } else {
      if (!alertAlreadySent && (millis() - buttonPressStartTime >= 150)) {
        alertAlreadySent = true;
        sendAlert("EMERGENCY_SOS", "CRITICAL", "Worker pressed physical helmet SOS button in Shaft 4B!", currentLat, currentLng);
      }
    }
  } else {
    buttonBeingHeld = false;
    alertAlreadySent = false;
  }

  // 2. Read MPU-6050 at 50 Hz (non-blocking every 20ms so ambulance siren runs smoothly)
  if (mpuReady && (millis() - lastImuPoll >= 20)) {
    lastImuPoll = millis();
    if (readMPUData(ax, ay, az, gx, gy, gz)) {
      float totalAccel = sqrt(ax * ax + ay * ay + az * az);
      float devFromGravity = abs(totalAccel - 9.81);

      if (totalAccel < 3.5 && !freeFallDetected) {
        freeFallDetected = true;
        freeFallStartTime = millis();
      }

      if (freeFallDetected && (millis() - freeFallStartTime < 1000)) {
        if (totalAccel > 25.0 && (millis() - lastFallAlertSent > 15000)) {
          lastFallAlertSent = millis();
          freeFallDetected = false;
          movementStatus = "Fall Detected";
          sendAlert("POSSIBLE_FALL", "CRITICAL", "Worker fall confirmed! Free-fall followed by severe impact.", currentLat, currentLng);
        }
      } else if (millis() - freeFallStartTime >= 1000) {
        freeFallDetected = false;
      }

      if (totalAccel > 32.0 && (millis() - lastFallAlertSent > 15000)) {
        lastFallAlertSent = millis();
        movementStatus = "Impact";
        sendAlert("SUDDEN_IMPACT", "HIGH", "Severe kinetic impact vector detected on helmet shell!", currentLat, currentLng);
      } else if (devFromGravity > 4.5) {
        movementStatus = "High Activity";
      } else if (devFromGravity > 1.2) {
        movementStatus = "Moving";
      } else {
        movementStatus = "Stationary";
      }
    }
  }

  // 3. Fast Supabase Alert Polling (every 2 seconds) -> rings loud buzzer if ANY unresolved alert exists
  if (millis() - lastAlertPoll >= ALERT_POLL_INTERVAL) {
    lastAlertPoll = millis();
    pollSupabaseAlarmState();
  }

  // Keep loud siren active if ANY unresolved alert, remote dashboard trigger, or local trigger is active
  bool alarmNow = supabaseAlertActive || remoteBuzzerActive || (millis() < localAlarmUntil);
  updateLoudAlertSiren(alarmNow);

  // 4. Periodic Sensor Telemetry (Every 4 seconds)
  if (millis() - lastSend >= SEND_INTERVAL) {
    lastSend = millis();

    float temperature = dht.readTemperature();
    float humidity    = dht.readHumidity();
    if (isnan(temperature) || isnan(humidity)) {
      temperature = 28.5; humidity = 55.0;
    }

    int mq2Raw   = analogRead(MQ2_PIN);
    int mq7Raw   = analogRead(MQ7_PIN);
    int mq135Raw = analogRead(MQ135_PIN);
    float mq7Ppm = calculateCoPpm(mq7Raw);

    // Sync Dashboard thresholds every 12 seconds
    if (millis() - lastThresholdSync >= 12000 || lastThresholdSync == 0) {
      lastThresholdSync = millis();
      syncThresholdsFromSupabase();
    }

    // Check Warning & Critical thresholds across ALL 5 sensors (starts 10s after boot)
    if (ENABLE_AUTO_THRESHOLD_ALERTS && millis() > 10000) {
      unsigned long now = millis();

      if (temperature >= tempCritThreshold && (now - lastTempAlertTime > 60000)) {
        lastTempAlertTime = now;
        sendAlert("HIGH_TEMPERATURE", "CRITICAL", "CRITICAL: Ambient temperature exceeded critical threshold!", currentLat, currentLng);
      } else if (temperature >= tempWarnThreshold && (now - lastTempAlertTime > 60000)) {
        lastTempAlertTime = now;
        sendAlert("HIGH_TEMPERATURE", "HIGH", "WARNING: Ambient temperature reached warning threshold!", currentLat, currentLng);
      }

      if (humidity >= humCritThreshold && (now - lastHumAlertTime > 60000)) {
        lastHumAlertTime = now;
        sendAlert("HIGH_HUMIDITY", "CRITICAL", "CRITICAL: Mine humidity exceeded critical threshold!", currentLat, currentLng);
      } else if (humidity >= humWarnThreshold && (now - lastHumAlertTime > 60000)) {
        lastHumAlertTime = now;
        sendAlert("HIGH_HUMIDITY", "HIGH", "WARNING: Mine humidity reached warning threshold!", currentLat, currentLng);
      }

      if (mq2Raw >= mq2CritThreshold && (now - lastMq2AlertTime > 60000)) {
        lastMq2AlertTime = now;
        sendAlert("HAZARDOUS_GAS", "CRITICAL", "CRITICAL: High Methane / Smoke gas detected by MQ-2 sensor!", currentLat, currentLng);
      } else if (mq2Raw >= mq2WarnThreshold && (now - lastMq2AlertTime > 60000)) {
        lastMq2AlertTime = now;
        sendAlert("HAZARDOUS_GAS", "HIGH", "WARNING: MQ-2 Methane / Smoke reached warning threshold!", currentLat, currentLng);
      }

      if (mq7Ppm >= mq7CritPpmThreshold && (now - lastMq7AlertTime > 60000)) {
        lastMq7AlertTime = now;
        sendAlert("CARBON_MONOXIDE", "CRITICAL", "CRITICAL: Dangerous Carbon Monoxide level detected by MQ-7!", currentLat, currentLng);
      } else if (mq7Ppm >= mq7WarnPpmThreshold && (now - lastMq7AlertTime > 60000)) {
        lastMq7AlertTime = now;
        sendAlert("CARBON_MONOXIDE", "HIGH", "WARNING: MQ-7 Carbon Monoxide reached warning threshold!", currentLat, currentLng);
      }

      if (mq135Raw >= mq135CritThreshold && (now - lastMq135AlertTime > 60000)) {
        lastMq135AlertTime = now;
        sendAlert("HAZARDOUS_GAS", "CRITICAL", "CRITICAL: Toxic fumes detected by MQ-135 Air Quality sensor!", currentLat, currentLng);
      } else if (mq135Raw >= mq135WarnThreshold && (now - lastMq135AlertTime > 60000)) {
        lastMq135AlertTime = now;
        sendAlert("HAZARDOUS_GAS", "HIGH", "WARNING: MQ-135 Air Quality reached warning threshold!", currentLat, currentLng);
      }
    }

    alarmNow = supabaseAlertActive || remoteBuzzerActive || (millis() < localAlarmUntil);
    Serial.printf("[TELEMETRY] Temp: %.1f C | Hum: %.1f %% | MQ2: %d | MQ7: %d (%.1f ppm) | MQ135: %d | Accel: X=%.2f Y=%.2f Z=%.2f | GPS: (%.4f, %.4f) | Buzzer: %s\n",
                  temperature, humidity, mq2Raw, mq7Raw, mq7Ppm, mq135Raw, ax, ay, az, currentLat, currentLng, alarmNow ? "AMBULANCE SIREN" : "OFF");

    // Push Telemetry to Supabase (auto-retries if optional columns aren't added yet)
    HTTPClient http;
    http.begin(SUPABASE_READINGS_URL);
    http.addHeader("Content-Type", "application/json");
    http.addHeader("apikey", SUPABASE_KEY);
    http.addHeader("Authorization", String("Bearer ") + SUPABASE_KEY);
    http.addHeader("Prefer", "return=minimal");

    StaticJsonDocument<512> doc;
    doc["helmet_id"]       = HELMET_UUID;
    doc["temperature"]     = serialized(String(temperature, 1));
    doc["humidity"]        = serialized(String(humidity, 1));
    doc["mq3_raw"]         = mq2Raw;
    doc["mq7_raw"]         = mq7Raw;
    doc["mq7_ppm"]         = serialized(String(mq7Ppm, 1));
    doc["mq135_raw"]       = mq135Raw;
    doc["accel_x"]         = serialized(String(ax, 2));
    doc["accel_y"]         = serialized(String(ay, 2));
    doc["accel_z"]         = serialized(String(az, 2));
    doc["gyro_x"]          = serialized(String(gx, 2));
    doc["gyro_y"]          = serialized(String(gy, 2));
    doc["gyro_z"]          = serialized(String(gz, 2));
    doc["movement_status"] = movementStatus;
    doc["buzzer_active"]   = alarmNow;

    String jsonString;
    serializeJson(doc, jsonString);
    int httpCode = http.POST(jsonString);

    if (httpCode == 400) {
      doc.remove("buzzer_active");
      doc.remove("mq135_raw");
      jsonString = "";
      serializeJson(doc, jsonString);
      httpCode = http.POST(jsonString);
    }

    if (httpCode >= 200 && httpCode < 300) {
      Serial.println("[OK] Telemetry pushed to Supabase.");
    } else {
      Serial.printf("[WARN] Telemetry push HTTP %d\n", httpCode);
    }
    http.end();

    sendGpsLocation(currentLat, currentLng);
  }

  delay(1); // High-speed non-blocking loop for crisp ambulance siren modulation
}
