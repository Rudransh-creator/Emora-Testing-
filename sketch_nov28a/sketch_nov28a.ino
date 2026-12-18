#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_system.h>
#include <time.h>

const char* WIFI_SSID = "SSID";
const char* WIFI_PASSWORD = "PASSWORD";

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

const bool ENABLE_NTFY = false;
const char* NTFY_TOPIC = "YOUR_NTFY_TOPIC";

const int SWITCH_PINS[] = {D0, D1, D2, D3, D4, D5};
const int NUM_SWITCHES = 6;
const int BUZZER_PIN = D6;

const unsigned long DEBOUNCE_MS = 25;
const unsigned int BUZZ_FREQ_HZ = 4100;

// Awake window tuning
const unsigned long IDLE_TIMEOUT_MS = 3000;   // sleep after 3s of no new presses
const unsigned long MAX_AWAKE_MS = 10000;     // hard cap: never stay awake >10s

void buzzPattern(int count, int onMs, int offMs, unsigned int freq) {
  for (int i = 0; i < count; i++) {
    tone(BUZZER_PIN, freq);
    delay(onMs);
    noTone(BUZZER_PIN);
    if (i < count - 1) {
      delay(offMs);
    }
  }
}

bool connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    return true;
  }
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long startAttempt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttempt < 10000) {
    delay(250);
  }
  return WiFi.status() == WL_CONNECTED;
}

bool syncClock() {
  if (time(nullptr) > 1700000000) {
    return true;
  }
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  unsigned long start = millis();
  while (time(nullptr) < 1700000000 && millis() - start < 10000) {
    delay(200);
  }
  return time(nullptr) > 1700000000;
}

String generateEventId() {
  char id[33];
  snprintf(id, sizeof(id), "%08lx%08lx%08lx%08lx",
    (unsigned long)esp_random(),
    (unsigned long)esp_random(),
    (unsigned long)esp_random(),
    (unsigned long)esp_random());
  return String(id);
}

bool postEmoraAlert(int index) {
  String eventId = generateEventId();
  String payload = String("{\"device_serial\":\"") + DEVICE_SERIAL +
    "\",\"button\":\"D" + String(index) +
    "\",\"event_id\":\"" + eventId + "\"}";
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
    http.addHeader("Content-Type", "application/json");
    http.addHeader("x-device-token", DEVICE_TOKEN);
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
    if (httpCode >= 400 && httpCode < 500 && httpCode != 408 && httpCode != 429) {
      return false;
    }
    delay(500 * (attempt + 1));
  }
  return false;
}

bool postNtfyAlert(int index) {
  if (!connectWiFi()) return false;
  WiFiClientSecure client;
  client.setCACert(ROOT_CA);
  HTTPClient http;
  http.setTimeout(4000);
  String url = String("https://ntfy.sh/") + NTFY_TOPIC;
  if (!http.begin(client, url)) {
    return false;
  }
  http.addHeader("Title", "Emora Alert");
  http.addHeader("Priority", "high");
  String message = "Button D" + String(index) + " pressed";
  int httpCode = http.POST(message);
  http.end();
  return httpCode >= 200 && httpCode < 300;
}

void setup() {
  Serial.begin(115200);
  delay(100);

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  for (int i = 0; i < NUM_SWITCHES; i++) {
    pinMode(SWITCH_PINS[i], INPUT_PULLUP);
  }

  bool buttonsPressed[6] = {false};
  int buttonsPressedCount = 0;

  esp_sleep_wakeup_cause_t wakeup_reason = esp_sleep_get_wakeup_cause();

  if (wakeup_reason == ESP_SLEEP_WAKEUP_EXT1) {
    uint64_t wakeup_mask = esp_sleep_get_ext1_wakeup_status();

    // Identify the button that woke us, wait for release, record it
    for (int i = 0; i < NUM_SWITCHES; i++) {
      if (wakeup_mask & (1ULL << SWITCH_PINS[i])) {
        buttonsPressed[i] = true;
        buttonsPressedCount++;
        Serial.print("Woken by button D");
        Serial.println(i);
        while (digitalRead(SWITCH_PINS[i]) == LOW) {
          delay(10);
        }
        break;
      }
    }

    // Collection window: stay awake and accept more button presses
    // until IDLE_TIMEOUT_MS of inactivity or MAX_AWAKE_MS hard cap
    unsigned long sessionStart = millis();
    unsigned long lastActivity = millis();

    while ((millis() - lastActivity < IDLE_TIMEOUT_MS) &&
           (millis() - sessionStart < MAX_AWAKE_MS)) {
      for (int i = 0; i < NUM_SWITCHES; i++) {
        if (digitalRead(SWITCH_PINS[i]) == LOW && !buttonsPressed[i]) {
          buttonsPressed[i] = true;
          buttonsPressedCount++;
          lastActivity = millis();
          Serial.print("Additional button D");
          Serial.println(i);
          while (digitalRead(SWITCH_PINS[i]) == LOW) {
            delay(10);
          }
          break; // restart the outer while after recording this press
        }
      }
      delay(10); // light poll delay
    }

    // Send all collected alerts (WiFi only comes up once)
    if (buttonsPressedCount > 0) {
      connectWiFi();
      syncClock();
      for (int i = 0; i < NUM_SWITCHES; i++) {
        if (buttonsPressed[i]) {
          bool ok = postEmoraAlert(i);
          if (ok) {
            buzzPattern(1, 180, 0, BUZZ_FREQ_HZ + (i * 120));
          } else {
            buzzPattern(2, 80, 70, BUZZ_FREQ_HZ);
          }
          delay(200); // small gap between buzzes for distinct buttons
        }
      }
      if (ENABLE_NTFY) {
        for (int i = 0; i < NUM_SWITCHES; i++) {
          if (buttonsPressed[i]) {
            postNtfyAlert(i);
          }
        }
      }
    }
  } else {
    Serial.println("Fresh boot or other wake reason");
  }

  // Re-enable EXT1 wakeup on all switch pins (active LOW)
  uint64_t mask = 0;
  for (int i = 0; i < NUM_SWITCHES; i++) {
    mask |= (1ULL << SWITCH_PINS[i]);
  }
  esp_sleep_enable_ext1_wakeup(mask, ESP_SLEEP_EXT1_WAKEUP_ANY_LOW);

  Serial.println("Going to deep sleep...");
  delay(100);
  esp_deep_sleep_start();
}

void loop() {
  // Never reached — device sleeps in setup()
}
