#include <M5Unified.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>
#include "secrets.h"

// ---------- Config ----------
#define GEMINI_MODEL "gemini-3.5-flash-lite"

// ---------- App state ----------
enum Screen { SCR_DASH, SCR_CHAT };
Screen screen = SCR_DASH;

struct Weather {
  float tempC = 0;
  int code = 0;
  bool valid = false;
};
Weather wx;

const char* PRESET_LABELS[] = { "Weather tip", "Fun fact", "Motivate me", "Evening idea" };
const char* PRESET_PROMPTS[] = {
  "Give me a one-line practical tip for today's weather.",
  "Tell me one short, surprising fun fact.",
  "Give me a 10-second motivational line.",
  "Suggest one thing I could do this evening."
};
const int NUM_PRESETS = 4;
int presetIdx = 0;
String lastReply = "Press A to ask.";
bool busy = false;

unsigned long lastWeatherMs = 0;
unsigned long lastDashDraw = 0;
const unsigned long WEATHER_EVERY_MS = 15UL * 60UL * 1000UL;

// ---------- Helpers ----------
const char* wmoText(int c) {
  if (c == 0) return "Clear";
  if (c <= 3) return "Partly cloudy";
  if (c <= 48) return "Fog";
  if (c <= 67) return "Rain";
  if (c <= 77) return "Snow";
  if (c <= 82) return "Showers";
  if (c <= 99) return "Storm";
  return "Unknown";
}

bool connectWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
    delay(250);
  }
  return WiFi.status() == WL_CONNECTED;
}

// ---------- Weather (Open-Meteo, no API key needed) ----------
bool fetchWeather() {
  if (WiFi.status() != WL_CONNECTED) return false;

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(10000);

  String url = String("https://api.open-meteo.com/v1/forecast?latitude=") + LATITUDE +
               "&longitude=" + LONGITUDE +
               "&current=temperature_2m,weather_code&timezone=auto";
  if (!http.begin(client, url)) return false;

  int code = http.GET();
  if (code != 200) {
    Serial.printf("Weather HTTP %d\n", code);
    http.end();
    return false;
  }

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, http.getStream());
  http.end();
  if (err) {
    Serial.printf("Weather parse error: %s\n", err.c_str());
    return false;
  }

  wx.tempC = doc["current"]["temperature_2m"] | 0.0f;
  wx.code = doc["current"]["weather_code"] | 0;
  wx.valid = true;
  lastWeatherMs = millis();
  return true;
}

// ---------- Gemini API ----------
String askAI(const String& userMsg) {
  if (WiFi.status() != WL_CONNECTED) return "No WiFi connection.";

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(25000);

  String url = String("https://generativelanguage.googleapis.com/v1beta/models/") +
               GEMINI_MODEL + ":generateContent";
  if (!http.begin(client, url)) {
    return "Could not connect to API.";
  }
  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-goog-api-key", GEMINI_API_KEY);

  // Live context so the assistant knows the time and weather
  String ctx;
  struct tm ti;
  if (getLocalTime(&ti)) {
    char buf[40];
    strftime(buf, sizeof buf, "%A %H:%M", &ti);
    ctx += String("Current local time: ") + buf + ". ";
  }
  if (wx.valid) {
    ctx += String("Current weather: ") + String(wx.tempC, 1) + " C, " + wmoText(wx.code) + ". ";
  }
  String system =
    "You are a helpful assistant running on a tiny 240x135 pixel screen. "
    "Reply in at most 3 short sentences, plain text only, no markdown, no lists. " + ctx;

  JsonDocument req;
  req["systemInstruction"]["parts"][0]["text"] = system;
  req["contents"][0]["role"] = "user";
  req["contents"][0]["parts"][0]["text"] = userMsg;
  req["generationConfig"]["maxOutputTokens"] = 400;

  String body;
  serializeJson(req, body);

  int code = http.POST(body);
  String resp = http.getString();
  http.end();

  if (code != 200) {
    Serial.printf("Gemini HTTP %d: %s\n", code, resp.c_str());
    return String("API error ") + code;
  }

  JsonDocument doc;
  if (deserializeJson(doc, resp)) return "Bad response from API.";
  const char* text = doc["candidates"][0]["content"]["parts"][0]["text"];
  return text ? String(text) : String("Empty reply.");
}

// ---------- Drawing ----------
void drawDash() {
  auto& d = M5.Display;
  d.setTextWrap(false);

  struct tm ti;
  d.setTextColor(WHITE, BLACK);
  if (getLocalTime(&ti)) {
    char hm[8], date[24];
    strftime(hm, sizeof hm, "%H:%M", &ti);
    strftime(date, sizeof date, "%a %b %d", &ti);
    d.setTextSize(4);
    d.setCursor(6, 14);
    d.print(hm);
    d.setTextSize(2);
    d.setCursor(6, 78);
    d.print(date);
  } else {
    d.setTextSize(2);
    d.setCursor(6, 20);
    d.print("Syncing time...");
  }

  d.setTextSize(3);
  d.setCursor(150, 14);
  if (wx.valid) {
    char t[12];
    snprintf(t, sizeof t, "%.0fC", wx.tempC);
    d.print(t);
    d.setTextSize(2);
    d.setCursor(150, 56);
    d.print(wmoText(wx.code));
  } else {
    d.setTextSize(2);
    d.setCursor(150, 20);
    d.print("No wx");
  }

  d.setTextSize(1);
  d.setTextColor(DARKGREY, BLACK);
  d.setCursor(6, 118);
  d.print(WiFi.status() == WL_CONNECTED ? "WiFi OK" : "WiFi offline");
  d.setCursor(120, 118);
  d.print("A:refresh  B:chat");
}

void drawChat(const char* status = nullptr) {
  auto& d = M5.Display;
  d.fillScreen(BLACK);
  d.setTextWrap(true);

  d.setTextSize(1);
  d.setTextColor(CYAN, BLACK);
  d.setCursor(4, 4);
  d.print("ASSISTANT");

  d.setTextColor(YELLOW, BLACK);
  d.setCursor(4, 18);
  d.print("> ");
  d.print(PRESET_LABELS[presetIdx]);

  d.setTextColor(WHITE, BLACK);
  d.setCursor(4, 38);
  d.print(status ? status : lastReply.c_str());

  d.setTextColor(DARKGREY, BLACK);
  d.setCursor(4, 122);
  d.print("A:ask  B:next  hold B:dash");
}

// ---------- Setup / loop ----------
void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);
  M5.Display.setBrightness(128);
  M5.Display.fillScreen(BLACK);
  M5.Display.setTextColor(WHITE, BLACK);
  M5.Display.setTextSize(2);
  M5.Display.setCursor(6, 40);
  M5.Display.print("Connecting...");

  Serial.begin(115200);

  if (connectWifi()) {
    configTzTime(TZ_RULE, "pool.ntp.org", "time.nist.gov");
    fetchWeather();
  } else {
    Serial.println("WiFi failed");
  }
  M5.Display.fillScreen(BLACK);
  drawDash();
}

void loop() {
  M5.update();

  // Button A: refresh (dash) or ask the assistant (chat)
  if (M5.BtnA.wasClicked()) {
    if (screen == SCR_DASH) {
      fetchWeather();
      drawDash();
    } else if (!busy) {
      busy = true;
      drawChat("Thinking...");
      lastReply = askAI(PRESET_PROMPTS[presetIdx]);
      busy = false;
      drawChat();
    }
  }

  // Button B: go to chat / next preset. Hold: toggle dash/chat
  if (M5.BtnB.wasHold()) {
    screen = (screen == SCR_DASH) ? SCR_CHAT : SCR_DASH;
    if (screen == SCR_DASH) {
      M5.Display.fillScreen(BLACK);
      drawDash();
    } else {
      drawChat();
    }
  } else if (M5.BtnB.wasClicked()) {
    if (screen == SCR_DASH) {
      screen = SCR_CHAT;
      drawChat();
    } else {
      presetIdx = (presetIdx + 1) % NUM_PRESETS;
      drawChat();
    }
  }

  // Periodic refresh
  if (screen == SCR_DASH && millis() - lastDashDraw > 1000) {
    lastDashDraw = millis();
    drawDash();
  }
  if (millis() - lastWeatherMs > WEATHER_EVERY_MS && WiFi.status() == WL_CONNECTED) {
    fetchWeather();
  }
  if (WiFi.status() != WL_CONNECTED) {
    static unsigned long lastRetry = 0;
    if (millis() - lastRetry > 30000) {
      lastRetry = millis();
      WiFi.reconnect();
    }
  }

  delay(10);
}
