#include "arduino_secrets.h"
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>
#include <math.h>
#include <driver/i2s.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include "arduino_secrets.h"

// Arduino Cloud Sketch Secrets expected:
// SECRET_SSID1
// SECRET_OPTIONAL_PASS1

// ---------- Pins: match these to your actual wiring ----------
const int OLED_SDA = 4;
const int OLED_SCL = 5;

const int MIC_BCLK = 0;  // INMP441 SCK
const int MIC_WS   = 1;  // INMP441 WS
const int MIC_DATA = 3;  // INMP441 SD

const int MOTOR_IN1 = 6;
const int MOTOR_IN2 = 7;
const int MOTOR_IN3 = 10;
const int MOTOR_IN4 = 20;

const int SPEAKER_PWM_PIN = 21; // Optional PWM beep into PAM8403 input

// ---------- Display ----------
const int SCREEN_WIDTH = 128;
const int SCREEN_HEIGHT = 64;
const uint8_t OLED_ADDRESS = 0x3C;
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);
bool displayReady = false;

// ---------- Wi-Fi and online feeds ----------
const char *WIFI_NAME = SECRET_SSID1;
const char *WIFI_PASSWORD = SECRET_OPTIONAL_PASS1;

const char *WEATHER_URL =
  "https://api.open-meteo.com/v1/forecast"
  "?latitude=10.22&longitude=76.20"
  "&current=temperature_2m,relative_humidity_2m,weather_code"
  "&timezone=Asia%2FKolkata";

const char *NEWS_URL = "https://feeds.bbci.co.uk/news/world/rss.xml";

String headlines[10];
int headlineCount = 0;
int headlineIndex = 0;

float liveTemperatureC = NAN;
int liveHumidity = -1;
int liveWeatherCode = -1;
bool weatherIsValid = false;

unsigned long lastWeatherFetch = 0;
unsigned long lastNewsFetch = 0;
const unsigned long WEATHER_REFRESH_MS = 15UL * 60UL * 1000UL;
const unsigned long NEWS_REFRESH_MS = 10UL * 60UL * 1000UL;

// ---------- Quotes ----------
const char *quotes[] = {
  "Small steps still move you forward.",
  "Courage grows when you keep going.",
  "Your effort today shapes tomorrow.",
  "A hard moment is not the whole story.",
  "Keep learning. Keep building.",
  "Be patient with your progress.",
  "One good choice can change your day.",
  "Rest, then return stronger.",
  "You can begin again.",
  "Make your next step count."
};
const int QUOTE_COUNT = sizeof(quotes) / sizeof(quotes[0]);
int quoteIndex = 0;

// ---------- Microphone and mood ----------
enum Mood { MOOD_NEUTRAL, MOOD_SOFT, MOOD_ANGRY };
Mood currentMood = MOOD_NEUTRAL;
Mood candidateMood = MOOD_NEUTRAL;
int candidateCount = 0;
float noiseFloor = 20.0f;
float latestMicRms = 0.0f;
bool micReady = false;
unsigned long lastMicRead = 0;
unsigned long lastMicPrint = 0;
unsigned long emotionFaceUntil = 0;

// ---------- Display rotation ----------
enum ScreenPhase {
  PHASE_INTRO_EYES,
  PHASE_NEWS,
  PHASE_WEATHER,
  PHASE_QUOTE,
  PHASE_DOOM_LINE,
  PHASE_FURIOUS_EYES
};

ScreenPhase phase = PHASE_INTRO_EYES;
unsigned long phaseStarted = 0;
unsigned long lastScreenDraw = 0;

// ---------- BLE motor control ----------
const char *BLE_DEVICE_NAME = "DoomBot-C3";
const char *BLE_SERVICE_UUID = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
const char *BLE_RX_UUID      = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";

volatile char pendingMotorCommand = 0;
unsigned long lastMotorCommand = 0;
bool motorsMoving = false;

class MotorCommandCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *characteristic) override {
    String value = characteristic->getValue();
    if (value.length() > 0) {
      pendingMotorCommand = toupper(value.charAt(0));
    }
  }
};

// ---------- Text helpers ----------
void printWrapped(const String &text, int x, int y, int maxChars, int maxLines) {
  display.setCursor(x, y);

  int position = 0;
  int line = 0;

  while (position < text.length() && line < maxLines) {
    int end = position + maxChars;
    if (end >= text.length()) {
      display.println(text.substring(position));
      return;
    }

    int split = text.lastIndexOf(' ', end);
    if (split <= position) split = end;

    display.println(text.substring(position, split));
    position = split + 1;
    line++;
  }
}

String cleanXmlTitle(String title) {
  title.replace("<![CDATA[", "");
  title.replace("]]>", "");
  title.replace("&amp;", "&");
  title.replace("&quot;", "\"");
  title.replace("&apos;", "'");
  title.replace("&lt;", "<");
  title.replace("&gt;", ">");
  title.trim();
  return title;
}

// ---------- OLED drawing ----------
void drawSunIcon(int x, int y) {
  display.drawCircle(x, y, 5, SSD1306_WHITE);
  display.drawLine(x, y - 9, x, y - 7, SSD1306_WHITE);
  display.drawLine(x, y + 7, x, y + 9, SSD1306_WHITE);
  display.drawLine(x - 9, y, x - 7, y, SSD1306_WHITE);
  display.drawLine(x + 7, y, x + 9, y, SSD1306_WHITE);
  display.drawLine(x - 7, y - 7, x - 5, y - 5, SSD1306_WHITE);
  display.drawLine(x + 5, y + 5, x + 7, y + 7, SSD1306_WHITE);
  display.drawLine(x + 5, y - 5, x + 7, y - 7, SSD1306_WHITE);
  display.drawLine(x - 7, y + 7, x - 5, y + 5, SSD1306_WHITE);
}

void drawEyes(Mood mood, int gazeX, int lidCover) {
  display.clearDisplay();

  // Dark visor outline and two eye sockets
  display.drawRoundRect(8, 7, 112, 48, 8, SSD1306_WHITE);
  display.drawRoundRect(17, 18, 43, 25, 5, SSD1306_WHITE);
  display.drawRoundRect(68, 18, 43, 25, 5, SSD1306_WHITE);

  // Eye whites
  display.fillRoundRect(21, 21, 35, 19, 5, SSD1306_WHITE);
  display.fillRoundRect(72, 21, 35, 19, 5, SSD1306_WHITE);

  // Pupils
  int pupilY = 29;
  if (mood == MOOD_SOFT) pupilY = 32;
  display.fillCircle(38 + gazeX, pupilY, 5, SSD1306_BLACK);
  display.fillCircle(89 + gazeX, pupilY, 5, SSD1306_BLACK);

  // Eyebrows
  if (mood == MOOD_ANGRY) {
    display.fillTriangle(17, 11, 59, 19, 59, 24, SSD1306_WHITE);
    display.fillTriangle(111, 11, 69, 19, 69, 24, SSD1306_WHITE);
  } else if (mood == MOOD_SOFT) {
    display.drawLine(18, 16, 57, 20, SSD1306_WHITE);
    display.drawLine(70, 20, 109, 16, SSD1306_WHITE);
  } else {
    display.drawLine(19, 15, 58, 16, SSD1306_WHITE);
    display.drawLine(69, 16, 108, 15, SSD1306_WHITE);
  }

  // Animated eyelids
  if (lidCover > 0) {
    int cover = constrain(lidCover, 0, 19);
    display.fillRect(20, 21, 37, cover, SSD1306_BLACK);
    display.fillRect(71, 21, 37, cover, SSD1306_BLACK);
  }

  // Simple mask line
  display.drawLine(48, 48, 80, 48, SSD1306_WHITE);
  display.drawPixel(64, 46, SSD1306_WHITE);

  display.display();
}

void drawNewsScreen() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println("LIVE WORLD NEWS");
  display.drawLine(0, 10, 127, 10, SSD1306_WHITE);

  if (WiFi.status() != WL_CONNECTED) {
    display.setCursor(0, 20);
    display.println("Wi-Fi disconnected");
  } else if (headlineCount == 0) {
    display.setCursor(0, 20);
    display.println("Headlines unavailable");
  } else {
    printWrapped(headlines[headlineIndex], 0, 17, 21, 5);
  }

  display.setCursor(0, 56);
  display.print("BBC RSS");
  display.display();
}

void drawWeatherScreen() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println("KODUNGALLUR WEATHER");
  display.drawLine(0, 10, 127, 10, SSD1306_WHITE);

  drawSunIcon(110, 27);

  if (weatherIsValid) {
    display.setTextSize(2);
    display.setCursor(0, 17);
    display.print(liveTemperatureC, 1);
    display.print(" C");

    display.setTextSize(1);
    display.setCursor(0, 42);
    display.print("Humidity: ");
    display.print(liveHumidity);
    display.println("%");
  } else {
    display.setCursor(0, 22);
    display.println(WiFi.status() == WL_CONNECTED
                      ? "Weather not loaded"
                      : "Waiting for Wi-Fi");
  }

  struct tm timeInfo;
  display.setCursor(0, 56);
  if (getLocalTime(&timeInfo, 10)) {
    char timeText[16];
    strftime(timeText, sizeof(timeText), "%I:%M %p", &timeInfo);
    display.print(timeText);
  } else {
    display.print("Time syncing");
  }

  display.display();
}

void drawQuoteScreen() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println("A THOUGHT FOR YOU");
  display.drawLine(0, 10, 127, 10, SSD1306_WHITE);
  printWrapped(String(quotes[quoteIndex]), 0, 21, 21, 5);
  display.display();
}

void drawDoomLineScreen() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(22, 4);
  display.println("DOOM DECLARES");

  display.drawRoundRect(10, 17, 108, 38, 7, SSD1306_WHITE);
  display.setTextSize(2);
  display.setCursor(17, 25);
  display.println("WE WILL");
  display.setCursor(29, 42);
  display.println("WIN!");

  display.display();
}

// ---------- Speaker: simple beeps only ----------
void playBeep(unsigned int frequency, unsigned int durationMs) {
  ledcWriteTone(SPEAKER_PWM_PIN, frequency);
  delay(durationMs);
  ledcWriteTone(SPEAKER_PWM_PIN, 0);
}

// ---------- INMP441 microphone ----------
void startMicrophone() {
  i2s_config_t config = {};
  config.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX);
  config.sample_rate = 16000;
  config.bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT;
  config.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
  config.communication_format = I2S_COMM_FORMAT_I2S;
  config.intr_alloc_flags = 0;
  config.dma_buf_count = 4;
  config.dma_buf_len = 128;
  config.use_apll = false;
  config.tx_desc_auto_clear = false;
  config.fixed_mclk = 0;

  i2s_pin_config_t pins = {};
  pins.mck_io_num = I2S_PIN_NO_CHANGE;
  pins.bck_io_num = MIC_BCLK;
  pins.ws_io_num = MIC_WS;
  pins.data_out_num = I2S_PIN_NO_CHANGE;
  pins.data_in_num = MIC_DATA;

  if (i2s_driver_install(I2S_NUM_0, &config, 0, nullptr) != ESP_OK) {
    Serial.println("I2S microphone setup failed");
    return;
  }

  if (i2s_set_pin(I2S_NUM_0, &pins) != ESP_OK) {
    Serial.println("I2S microphone pin setup failed");
    i2s_driver_uninstall(I2S_NUM_0);
    return;
  }

  i2s_zero_dma_buffer(I2S_NUM_0);
  micReady = true;
  Serial.println("INMP441 ready");
}

float readMicRms() {
  if (!micReady) return 0.0f;

  int32_t samples[128];
  size_t bytesRead = 0;

  esp_err_t result = i2s_read(
    I2S_NUM_0,
    samples,
    sizeof(samples),
    &bytesRead,
    pdMS_TO_TICKS(20)
  );

  if (result != ESP_OK || bytesRead < sizeof(int32_t)) return 0.0f;

  int count = bytesRead / sizeof(int32_t);
  double sumSquares = 0.0;

  for (int i = 0; i < count; i++) {
    int32_t sample = samples[i] >> 14;
    sumSquares += (double)sample * (double)sample;
  }

  return sqrt(sumSquares / count);
}

Mood classifyMood(float rms) {
  // The quiet baseline adapts slowly. Use Serial Monitor readings to tune
  // the ratios below if your particular microphone needs it.
  if (rms < noiseFloor * 1.7f) {
    noiseFloor = noiseFloor * 0.97f + rms * 0.03f;
  }

  float safeFloor = max(noiseFloor, 2.0f);
  float ratio = rms / safeFloor;

  if (ratio > 2.8f) return MOOD_ANGRY;
  if (ratio > 1.25f) return MOOD_SOFT;
  return MOOD_NEUTRAL;
}

void updateMicrophone() {
  if (!micReady || millis() - lastMicRead < 70) return;
  lastMicRead = millis();

  latestMicRms = readMicRms();
  Mood detected = classifyMood(latestMicRms);

  if (detected == candidateMood) {
    candidateCount++;
  } else {
    candidateMood = detected;
    candidateCount = 1;
  }

  if (candidateCount >= 3 && detected != currentMood) {
    currentMood = detected;
    emotionFaceUntil = millis() + 1800;
    Serial.println("Expression changed");

    if (currentMood == MOOD_ANGRY) playBeep(880, 70);
    if (currentMood == MOOD_SOFT)  playBeep(440, 70);
  }

  if (millis() - lastMicPrint > 500) {
    lastMicPrint = millis();
    Serial.print("Mic RMS: ");
    Serial.print(latestMicRms, 1);
    Serial.print(" | floor: ");
    Serial.print(noiseFloor, 1);
    Serial.print(" | mood: ");
    Serial.println(currentMood == MOOD_ANGRY ? "ANGRY" :
                   currentMood == MOOD_SOFT ? "SOFT" : "NEUTRAL");
  }
}

// ---------- Live weather ----------
void fetchWeather() {
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setInsecure(); // Prototype convenience; use certificate validation in a published device.

  HTTPClient http;
  http.setTimeout(8000);

  if (!http.begin(client, WEATHER_URL)) {
    Serial.println("Weather request could not start");
    return;
  }

  int status = http.GET();
  if (status == HTTP_CODE_OK) {
    StaticJsonDocument<2048> doc;
    DeserializationError error = deserializeJson(doc, http.getStream());

    if (!error) {
      JsonObject current = doc["current"];
      if (!current.isNull()) {
        liveTemperatureC = current["temperature_2m"] | NAN;
        liveHumidity = current["relative_humidity_2m"] | -1;
        liveWeatherCode = current["weather_code"] | -1;
        weatherIsValid = isfinite(liveTemperatureC);
        Serial.println(weatherIsValid ? "Live weather updated" :
                                         "Weather data missing");
      }
    } else {
      Serial.println("Weather JSON could not be read");
    }
  } else {
    Serial.print("Weather HTTP status: ");
    Serial.println(status);
  }

  http.end();
}

// ---------- Live RSS headlines ----------
void fetchNews() {
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setInsecure(); // Prototype convenience; use certificate validation in a published device.

  HTTPClient http;
  http.setTimeout(8000);

  if (!http.begin(client, NEWS_URL)) {
    Serial.println("News request could not start");
    return;
  }

  int status = http.GET();
  if (status == HTTP_CODE_OK) {
    String xml = http.getString();
    headlineCount = 0;
    int position = 0;

    while (headlineCount < 10) {
      int itemStart = xml.indexOf("<item", position);
      if (itemStart < 0) break;

      int titleStart = xml.indexOf("<title>", itemStart);
      int titleEnd = (titleStart >= 0)
                       ? xml.indexOf("</title>", titleStart)
                       : -1;

      if (titleStart < 0 || titleEnd < 0) break;

      titleStart += 7;
      String title = cleanXmlTitle(xml.substring(titleStart, titleEnd));

      if (title.length() > 0 && title != "BBC News") {
        headlines[headlineCount++] = title;
      }

      position = titleEnd + 8;
    }

    Serial.print("Headlines loaded: ");
    Serial.println(headlineCount);
  } else {
    Serial.print("News HTTP status: ");
    Serial.println(status);
  }

  http.end();
}

// ---------- Motors ----------
void stopMotors() {
  digitalWrite(MOTOR_IN1, LOW);
  digitalWrite(MOTOR_IN2, LOW);
  digitalWrite(MOTOR_IN3, LOW);
  digitalWrite(MOTOR_IN4, LOW);
  motorsMoving = false;
}

void driveForward() {
  digitalWrite(MOTOR_IN1, HIGH);
  digitalWrite(MOTOR_IN2, LOW);
  digitalWrite(MOTOR_IN3, HIGH);
  digitalWrite(MOTOR_IN4, LOW);
  motorsMoving = true;
}

void driveBackward() {
  digitalWrite(MOTOR_IN1, LOW);
  digitalWrite(MOTOR_IN2, HIGH);
  digitalWrite(MOTOR_IN3, LOW);
  digitalWrite(MOTOR_IN4, HIGH);
  motorsMoving = true;
}

void turnLeft() {
  digitalWrite(MOTOR_IN1, LOW);
  digitalWrite(MOTOR_IN2, HIGH);
  digitalWrite(MOTOR_IN3, HIGH);
  digitalWrite(MOTOR_IN4, LOW);
  motorsMoving = true;
}

void turnRight() {
  digitalWrite(MOTOR_IN1, HIGH);
  digitalWrite(MOTOR_IN2, LOW);
  digitalWrite(MOTOR_IN3, LOW);
  digitalWrite(MOTOR_IN4, HIGH);
  motorsMoving = true;
}

void processMotorCommand(char command) {
  switch (command) {
    case 'F': driveForward();  break;
    case 'B': driveBackward(); break;
    case 'L': turnLeft();      break;
    case 'R': turnRight();     break;
    case 'S': stopMotors();    break;
    default:
      Serial.println("BLE command: use F, B, L, R, or S");
      return;
  }

  lastMotorCommand = millis();
  Serial.print("Motor command: ");
  Serial.println(command);
}

void startBleMotorControl() {
  BLEDevice::init(BLE_DEVICE_NAME);

  BLEServer *server = BLEDevice::createServer();
  BLEService *service = server->createService(BLE_SERVICE_UUID);

  BLECharacteristic *rx = service->createCharacteristic(
    BLE_RX_UUID,
    BLECharacteristic::PROPERTY_WRITE |
    BLECharacteristic::PROPERTY_WRITE_NR
  );

  rx->setCallbacks(new MotorCommandCallbacks());
  service->start();

  BLEAdvertising *advertising = BLEDevice::getAdvertising();
  advertising->addServiceUUID(BLE_SERVICE_UUID);
  advertising->start();

  Serial.println("BLE ready: DoomBot-C3");
  Serial.println("Use a BLE app to write F, B, L, R, or S");
}

// ---------- Screen rotation ----------
unsigned long phaseDuration(ScreenPhase currentPhase) {
  switch (currentPhase) {
    case PHASE_INTRO_EYES:   return 6000;
    case PHASE_NEWS:         return 4000;
    case PHASE_WEATHER:      return 6000;
    case PHASE_QUOTE:        return 5000;
    case PHASE_DOOM_LINE:    return 3500;
    case PHASE_FURIOUS_EYES: return 8000;
  }
  return 4000;
}

void advancePhase() {
  switch (phase) {
    case PHASE_INTRO_EYES:
      phase = PHASE_NEWS;
      break;

    case PHASE_NEWS:
      if (headlineCount > 0) {
        headlineIndex = (headlineIndex + 1) % headlineCount;
      }
      phase = PHASE_WEATHER;
      break;

    case PHASE_WEATHER:
      phase = PHASE_QUOTE;
      break;

    case PHASE_QUOTE:
      quoteIndex = (quoteIndex + 1) % QUOTE_COUNT;
      phase = PHASE_DOOM_LINE;
      break;

    case PHASE_DOOM_LINE:
      phase = PHASE_FURIOUS_EYES;
      break;

    case PHASE_FURIOUS_EYES:
      phase = PHASE_NEWS;
      break;
  }

  phaseStarted = millis();
}

void drawCurrentScreen() {
  if (millis() < emotionFaceUntil) {
    int gaze = ((millis() / 900) % 3) - 1;
    drawEyes(currentMood, gaze * 2, 0);
    return;
  }

  if (phase == PHASE_INTRO_EYES || phase == PHASE_FURIOUS_EYES) {
    Mood eyeMood = (phase == PHASE_FURIOUS_EYES)
                     ? MOOD_ANGRY
                     : currentMood;

    int gaze = ((millis() / 900) % 3) - 1;
    unsigned long blinkTime = millis() % 4800;
    int lid = 0;

    if (blinkTime < 140) lid = blinkTime / 8;
    else if (blinkTime < 280) lid = (280 - blinkTime) / 8;

    drawEyes(eyeMood, gaze * 2, lid);
    return;
  }

  switch (phase) {
    case PHASE_NEWS:       drawNewsScreen();    break;
    case PHASE_WEATHER:    drawWeatherScreen(); break;
    case PHASE_QUOTE:      drawQuoteScreen();   break;
    case PHASE_DOOM_LINE:  drawDoomLineScreen(); break;
    default: break;
  }
}

// ---------- Setup and loop ----------
void setup() {
  Serial.begin(115200);
  delay(300);

  Wire.begin(OLED_SDA, OLED_SCL);
  displayReady = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS);

  if (displayReady) {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    drawEyes(MOOD_ANGRY, 0, 0);
  } else {
    Serial.println("OLED not found at address 0x3C");
  }

  pinMode(MOTOR_IN1, OUTPUT);
  pinMode(MOTOR_IN2, OUTPUT);
  pinMode(MOTOR_IN3, OUTPUT);
  pinMode(MOTOR_IN4, OUTPUT);
  stopMotors();

  // LEDC PWM makes a simple beep. It does not create speech or music.
  ledcAttach(SPEAKER_PWM_PIN, 1000, 8);
  ledcWriteTone(SPEAKER_PWM_PIN, 0);

  startMicrophone();
  startBleMotorControl();

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_NAME, WIFI_PASSWORD);

  Serial.print("Connecting to Wi-Fi");
  unsigned long wifiStart = millis();

  while (WiFi.status() != WL_CONNECTED &&
         millis() - wifiStart < 15000) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("Wi-Fi connected");
    Serial.println(WiFi.localIP());

    configTime(19800, 0, "pool.ntp.org", "time.google.com");
    fetchWeather();
    fetchNews();
  } else {
    Serial.println("Wi-Fi connection failed");
  }

  phase = PHASE_INTRO_EYES;
  phaseStarted = millis();
}

void loop() {
  updateMicrophone();

  if (pendingMotorCommand != 0) {
    char command = pendingMotorCommand;
    pendingMotorCommand = 0;
    processMotorCommand(command);
  }

  // Stop motors automatically if the phone stops sending commands.
  if (motorsMoving && millis() - lastMotorCommand > 2500) {
    stopMotors();
    Serial.println("Motor timeout: stopped");
  }

  if (WiFi.status() == WL_CONNECTED) {
    if (millis() - lastWeatherFetch > WEATHER_REFRESH_MS) {
      lastWeatherFetch = millis();
      fetchWeather();
    }

    if (millis() - lastNewsFetch > NEWS_REFRESH_MS) {
      lastNewsFetch = millis();
      fetchNews();
    }
  }

  if (millis() - phaseStarted >= phaseDuration(phase)) {
    advancePhase();
  }

  if (displayReady && millis() - lastScreenDraw >= 150) {
    lastScreenDraw = millis();
    drawCurrentScreen();
  }
}