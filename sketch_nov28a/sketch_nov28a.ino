
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_system.h>
#include <time.h>

// ========================================
// EMORA CONFIGURATION
// ========================================

const char* WIFI_SSID = "Admin’s iPhone";
const char* WIFI_PASSWORD = "12345678";

const char* DEVICE_SERIAL = "EMORA-001";
const char* DEVICE_TOKEN = "d46eac13b4477247b79a5c72c7efc4a2d457031ca0b78dad77508fd6d65704f3";

const char* SUPABASE_ENDPOINT =
  "https://mqwmfxodzfccfqssbigx.supabase.co"
  "/functions/v1/device_ingest";


const char* ROOT_CA = R"PEM(
-----BEGIN CERTIFICATE-----
MIICCTCCAY6gAwIBAgINAgPlwGjvYxqccpBQUjAKBggqhkjOPQQDAzBHMQswCQYD
VQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2VzIExMQzEUMBIG
A1UEAxMLR1RTIFJvb3QgUjQwHhcNMTYwNjIyMDAwMDAwWhcNMzYwNjIyMDAwMDAw
WjBHMQswCQYDVQQGEwJVUzEiMCAGA1UEChMZR29vZ2xlIFRydXN0IFNlcnZpY2Vz
IExMQzEUMBIGA1UEAxMLR1RTIFJvb3QgUjQwdjAQBgcqhkjOPQIBBgUrgQQAIgNi
AATzdHOnaItgrkO4NcWBMHtLSZ37wWHO5t5GvWvVYRg1rkDdc/eJkTBa6zzuhXyi
QHY7qca4R9gq55KRanPpsXI5nymfopjTX15YhmUPoYRlBtHci8nHc8iMai/lxKvR
HYqjQjBAMA4GA1UdDwEB/wQEAwIBhjAPBgNVHRMBAf8EBTADAQH/MB0GA1UdDgQW
BBSATNbrdP9JNqPV2Py1PsVq8JQdjDAKBggqhkjOPQQDAwNpADBmAjEA6ED/g94D
9J+uHXqnLrmvT/aDHQ4thQEd0dlq7A/Cr8deVl5c1RxYIigL9zC2L7F8AjEA8GE8
p/SgguMh1YQdc4acLa/KNJvxn7kjNuK8YAOdgLOaVsjh4rsUecrNIdSUtUlD
-----END CERTIFICATE-----
)PEM";

// Optional secondary ntfy notification.
const bool ENABLE_NTFY = false;
const char* NTFY_TOPIC = "YOUR_NTFY_TOPIC";

// ========================================
// HARDWARE CONFIGURATION
// ========================================

const int SWITCH_PINS[] = {D0, D1, D2, D3, D4, D5};
const int NUM_SWITCHES = 6;
const int BUZZER_PIN = D6;

const unsigned long DEBOUNCE_MS = 25;
const unsigned int BUZZ_FREQ_HZ = 4100;

bool lastStableState[6] = {
  HIGH, HIGH, HIGH, HIGH, HIGH, HIGH
};

bool lastReading[6] = {
  HIGH, HIGH, HIGH, HIGH, HIGH, HIGH
};

unsigned long lastDebounceTime[6] = {
  0, 0, 0, 0, 0, 0
};

// ========================================
// BUZZER
// ========================================

void buzzPattern(
  int count,
  int onMs,
  int offMs,
  unsigned int freq
) {
  for (int i = 0; i < count; i++) {
    tone(BUZZER_PIN, freq);
    delay(onMs);
    noTone(BUZZER_PIN);

    if (i < count - 1) {
      delay(offMs);
    }
  }
}

// ========================================
// WIFI
// ========================================

bool connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    return true;
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long startAttempt = millis();

  while (
    WiFi.status() != WL_CONNECTED &&
    millis() - startAttempt < 10000
  ) {
    delay(250);
  }

  return WiFi.status() == WL_CONNECTED;
}

// TLS certificate verification requires
// a reasonably accurate system clock.

bool syncClock() {
  if (time(nullptr) > 1700000000) {
    return true;
  }

  configTime(
    0, 0,
    "pool.ntp.org",
    "time.google.com"
  );

  unsigned long start = millis();

  while (
    time(nullptr) < 1700000000 &&
    millis() - start < 10000
  ) {
    delay(200);
  }

  return time(nullptr) > 1700000000;
}

// ========================================
// UNIQUE EVENT ID
// ========================================

String generateEventId() {
  char id[33];

  snprintf(
    id, sizeof(id),
    "%08lx%08lx%08lx%08lx",
    (unsigned long)esp_random(),
    (unsigned long)esp_random(),
    (unsigned long)esp_random(),
    (unsigned long)esp_random()
  );

  return String(id);
}

// ========================================
// SUPABASE COMMUNICATION
// ========================================

bool postEmoraAlert(int index) {
  // Reuse the same event ID for all retries.
  String eventId = generateEventId();

  String payload =
    String("{\"device_serial\":\"") +
    DEVICE_SERIAL +
    "\",\"button\":\"D" +
    String(index) +
    "\",\"event_id\":\"" +
    eventId +
    "\"}";

  for (int attempt = 0; attempt < 3; attempt++) {

    if (!connectWiFi() || !syncClock()) {
      Serial.println("Network unavailable");
      delay(500);
      continue;
    }

    WiFiClientSecure client;
    client.setCACert(ROOT_CA);

    HTTPClient http;
    http.setConnectTimeout(4000);
    http.setTimeout(5000);

    if (!http.begin(client, SUPABASE_ENDPOINT)) {
      delay(500);
      continue;
    }

    http.addHeader(
      "Content-Type",
      "application/json"
    );

    http.addHeader(
      "x-device-token",
      DEVICE_TOKEN
    );

    int httpCode = http.POST(payload);

    Serial.print("Supabase response: ");
    Serial.println(httpCode);

    if (httpCode > 0) {
      Serial.println(http.getString());
    }

    http.end();

    if (httpCode >= 200 && httpCode < 300) {
      return true;
    }

    // Do not retry invalid credentials
    // or malformed requests.
    if (
      httpCode >= 400 &&
      httpCode < 500 &&
      httpCode != 408 &&
      httpCode != 429
    ) {
      return false;
    }

    delay(500 * (attempt + 1));
  }

  return false;
}

// ========================================
// OPTIONAL NTFY BACKUP
// ========================================

bool postNtfyAlert(int index) {
  if (!connectWiFi()) return false;

  WiFiClientSecure client;

  // Disabled by default.
  // Configure ntfy's trusted CA before use.
  client.setCACert(ROOT_CA);

  HTTPClient http;
  http.setTimeout(4000);

  String url =
    String("https://ntfy.sh/") + NTFY_TOPIC;

  if (!http.begin(client, url)) {
    return false;
  }

  http.addHeader("Title", "Emora Alert");
  http.addHeader("Priority", "high");

  String message =
    "Button D" + String(index) + " pressed";

  int httpCode = http.POST(message);
  http.end();

  return httpCode >= 200 && httpCode < 300;
}

// ========================================
// SETUP
// ========================================

void setup() {
  Serial.begin(115200);

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  for (int i = 0; i < NUM_SWITCHES; i++) {
    pinMode(SWITCH_PINS[i], INPUT_PULLUP);
  }

  connectWiFi();
  syncClock();

  Serial.println("Emora initialized");

  buzzPattern(1, 200, 0, BUZZ_FREQ_HZ);
}

// ========================================
// MAIN LOOP
// ========================================

void loop() {
  unsigned long now = millis();

  for (int i = 0; i < NUM_SWITCHES; i++) {

    bool reading = digitalRead(SWITCH_PINS[i]);

    if (reading != lastReading[i]) {
      lastDebounceTime[i] = now;
      lastReading[i] = reading;
    }

    if (
      now - lastDebounceTime[i] >= DEBOUNCE_MS
    ) {
      if (reading != lastStableState[i]) {

        lastStableState[i] = reading;

        if (lastStableState[i] == LOW) {

          Serial.print("Button pressed: D");
          Serial.println(i);

          bool ok = postEmoraAlert(i);

          if (ok) {
            buzzPattern(
              1, 180, 0,
              BUZZ_FREQ_HZ + (i * 120)
            );
          } else {
            buzzPattern(
              2, 80, 70, BUZZ_FREQ_HZ
            );
          }

          if (ENABLE_NTFY) {
            postNtfyAlert(i);
          }
        }
      }
    }
  }
}
