#include <M5Unified.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <time.h>

// ---------- Config ----------
#define GROQ_MODEL "openai/gpt-oss-20b"
#define SETUP_AP_NAME "M5-Dash-Setup"

struct Config {
  String ssid, pass, key, lat, lon;
  bool useF = false;   // false = Celsius, true = Fahrenheit
  bool h24 = true;     // true = 24-hour clock, false = 12-hour with AM/PM
};
Config cfg;
Preferences prefs;
WebServer server(80);
DNSServer dns;
String apPass;
String scanOptions;

void loadConfig() {
  prefs.begin("dash", true);
  cfg.ssid = prefs.getString("ssid", "");
  cfg.pass = prefs.getString("pass", "");
  cfg.key = prefs.getString("key", "");
  cfg.lat = prefs.getString("lat", "");
  cfg.lon = prefs.getString("lon", "");
  cfg.useF = prefs.getBool("useF", false);
  cfg.h24 = prefs.getBool("h24", true);
  prefs.end();
}

void saveConfig() {
  prefs.begin("dash", false);
  prefs.putString("ssid", cfg.ssid);
  prefs.putString("pass", cfg.pass);
  prefs.putString("key", cfg.key);
  prefs.putString("lat", cfg.lat);
  prefs.putString("lon", cfg.lon);
  prefs.putBool("useF", cfg.useF);
  prefs.putBool("h24", cfg.h24);
  prefs.end();
}

bool configComplete() {
  return cfg.ssid.length() && cfg.key.length() && cfg.lat.length() && cfg.lon.length();
}

// ---------- Setup portal ----------
String htmlEsc(const String& s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else if (c == '\'') o += "&#39;";
    else o += c;
  }
  return o;
}

String buildPage(const String& msg) {
  String h = "<!doctype html><html><head><meta charset=utf-8>"
             "<meta name=viewport content='width=device-width,initial-scale=1'>"
             "<title>M5 Dash setup</title><style>"
             "body{font-family:sans-serif;max-width:460px;margin:20px auto;padding:0 14px}"
             "label{display:block;margin-top:14px;font-weight:600}"
             "input[type=text],input[type=password],select{width:100%;padding:10px;margin-top:4px;box-sizing:border-box;font-size:16px}"
             "button{margin-top:22px;padding:12px;width:100%;font-size:17px}"
             "small{color:#666;display:block;margin-top:4px}.m{background:#fdd;padding:8px;margin-top:10px}"
             "</style></head><body><h2>M5 Dash setup</h2>";
  if (msg.length()) { h += "<div class=m>"; h += htmlEsc(msg); h += "</div>"; }
  h += "<form method=post action=/save>";

  h += "<label>WiFi name (must be 2.4 GHz)</label><input type=text name=ssid list=nets required value='";
  h += htmlEsc(cfg.ssid);
  h += "'><datalist id=nets>";
  h += scanOptions;
  h += "</datalist>";

  h += "<label>WiFi password</label><input type=password name=wp placeholder='";
  h += cfg.pass.length() ? "(saved, leave blank to keep)" : "";
  h += "'><label style='font-weight:400'><input type=checkbox name=open value=1> This network has no password</label>";

  h += "<label>Groq API key</label><input type=password name=key placeholder='";
  h += cfg.key.length() ? "(saved, leave blank to keep)" : "gsk_...";
  h += "'";
  if (!cfg.key.length()) h += " required";
  h += "><small>Get a free key at console.groq.com/keys</small>";

  h += "<label>Latitude</label><input type=text name=lat required placeholder='43.84' value='";
  h += htmlEsc(cfg.lat);
  h += "'><label>Longitude</label><input type=text name=lon required placeholder='-79.50' value='";
  h += htmlEsc(cfg.lon);
  h += "'><small>Right-click your spot in Google Maps and tap the two numbers. Numbers only, keep the minus sign.</small>";

  h += "<label>Temperature units</label><select name=u><option value=C";
  h += cfg.useF ? ">" : " selected>";
  h += "Celsius</option><option value=F";
  h += cfg.useF ? " selected>" : ">";
  h += "Fahrenheit</option></select>";

  h += "<label>Clock</label><select name=h><option value=24";
  h += cfg.h24 ? " selected>" : ">";
  h += "24-hour</option><option value=12";
  h += cfg.h24 ? ">" : " selected>";
  h += "12-hour (AM/PM)</option></select>";

  h += "<button type=submit>Save and restart</button></form></body></html>";
  return h;
}

bool validNum(const String& s, float lo, float hi) {
  if (!s.length()) return false;
  char* end;
  float v = strtof(s.c_str(), &end);
  return *end == 0 && v >= lo && v <= hi;
}

void handleSave() {
  String ssid = server.arg("ssid"); ssid.trim();
  String wp = server.arg("wp");
  bool openNet = server.arg("open") == "1";
  String key = server.arg("key"); key.trim();
  String lat = server.arg("lat"); lat.trim();
  String lon = server.arg("lon"); lon.trim();

  String newPass = openNet ? String("") : (wp.length() ? wp : cfg.pass);
  String newKey = key.length() ? key : cfg.key;

  if (!ssid.length()) { server.send(200, "text/html", buildPage("Enter your WiFi name.")); return; }
  if (!openNet && !newPass.length()) { server.send(200, "text/html", buildPage("Enter your WiFi password, or tick the no-password box.")); return; }
  if (newKey.length() < 20) { server.send(200, "text/html", buildPage("Enter your Groq API key.")); return; }
  if (!validNum(lat, -90, 90) || !validNum(lon, -180, 180)) {
    server.send(200, "text/html", buildPage("Latitude and longitude must be plain numbers, like 43.84 and -79.50."));
    return;
  }

  cfg.ssid = ssid; cfg.pass = newPass; cfg.key = newKey; cfg.lat = lat; cfg.lon = lon;
  cfg.useF = server.arg("u") == "F";
  cfg.h24 = server.arg("h") != "12";
  saveConfig();
  server.send(200, "text/html", "<html><body style='font-family:sans-serif;padding:20px'><h2>Saved</h2><p>The stick is restarting. You can close this page.</p></body></html>");
  delay(1500);
  ESP.restart();
}

void drawSetupScreen() {
  auto& d = M5.Display;
  d.fillScreen(BLACK);
  d.setTextWrap(false);
  d.setTextSize(2); d.setTextColor(CYAN, BLACK); d.setCursor(4, 4); d.print("SETUP");
  d.setTextSize(1); d.setTextColor(WHITE, BLACK);
  d.setCursor(4, 26); d.print("1. Join this WiFi on your phone:");
  d.setTextSize(2); d.setTextColor(YELLOW, BLACK);
  d.setCursor(4, 38); d.print(SETUP_AP_NAME);
  d.setTextSize(1); d.setTextColor(WHITE, BLACK);
  d.setCursor(4, 58); d.print("2. Password:");
  d.setTextSize(2); d.setTextColor(YELLOW, BLACK);
  d.setCursor(4, 70); d.print(apPass);
  d.setTextSize(1); d.setTextColor(WHITE, BLACK);
  d.setCursor(4, 92); d.print("3. Open http://192.168.4.1");
  d.setTextColor(DARKGREY, BLACK);
  d.setCursor(4, 106); d.print("(the page may open by itself)");
  if (configComplete()) { d.setCursor(4, 120); d.print("Hold B to cancel"); }
}

void runSetupPortal() {
  WiFi.mode(WIFI_OFF);
  delay(200);
  WiFi.mode(WIFI_AP_STA);
  int n = WiFi.scanNetworks();
  scanOptions = "";
  for (int i = 0; i < n && i < 15; i++) {
    scanOptions += "<option value='"; scanOptions += htmlEsc(WiFi.SSID(i)); scanOptions += "'>";
  }
  WiFi.scanDelete();

  const char* cs = "abcdefghjkmnpqrstuvwxyz23456789";
  apPass = "";
  for (int i = 0; i < 8; i++) apPass += cs[esp_random() % 31];
  WiFi.softAP(SETUP_AP_NAME, apPass.c_str());
  dns.start(53, "*", WiFi.softAPIP());

  server.on("/", HTTP_GET, []() { server.send(200, "text/html", buildPage("")); });
  server.on("/save", HTTP_POST, handleSave);
  server.onNotFound([]() {
    server.sendHeader("Location", "http://192.168.4.1/");
    server.send(302, "text/plain", "");
  });
  server.begin();
  drawSetupScreen();

  while (true) {
    dns.processNextRequest();
    server.handleClient();
    M5.update();
    if (configComplete() && M5.BtnB.wasHold()) ESP.restart();
    delay(5);
  }
}

// ---------- App state ----------
enum Screen { SCR_DASH, SCR_CHAT };
Screen screen = SCR_DASH;

struct Weather {
  float tempC = 0;
  float feelsC = 0;
  float windKmh = 0;
  float precipMm = 0;
  int code = 0;
  bool valid = false;
};
Weather wx;
String wxErr = "";
String wifiWhy = "";
int lastOffset = -99999;

int batLevel = -1;
bool batChg = false;
unsigned long lastBatMs = 0;

const char* PRESET_LABELS[] = { "What to wear now", "Going out tonight", "Rain/cold check", "Outdoor workout" };
const char* PRESET_PROMPTS[] = {
  "What should I wear right now?",
  "What should I wear if I go out this evening?",
  "Do I need an umbrella, gloves, a hat or a scarf?",
  "What should I wear for a run or workout outside?"
};
const int NUM_PRESETS = 4;
int presetIdx = 0;
String lastReply = "Press A to get an outfit suggestion.";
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

float dispTemp(float c) { return cfg.useF ? c * 9.0f / 5.0f + 32.0f : c; }
const char* unitChar() { return cfg.useF ? "F" : "C"; }

void updateBattery() {
  batLevel = M5.Power.getBatteryLevel();
  batChg = ((int)M5.Power.isCharging() == 1);
}

String cleanText(const char* t) {
  String o;
  for (; *t && o.length() < 230; t++) {
    unsigned char c = *t;
    if (c >= 32 && c < 127) o += (char)c;
    else if (c == '\n') o += ' ';
  }
  return o;
}

bool connectWifi() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_OFF);
  delay(200);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // keeps the connection stable on an always-on device

  int n = WiFi.scanNetworks();
  bool seen = false;
  for (int i = 0; i < n; i++) {
    if (WiFi.SSID(i) == cfg.ssid) seen = true;
  }
  WiFi.scanDelete();

  WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(250);
  }
  if (WiFi.status() == WL_CONNECTED) return true;

  wl_status_t s = WiFi.status();
  if (!seen) wifiWhy = "SSID not seen (5GHz/typo?)";
  else if (s == WL_CONNECT_FAILED) wifiWhy = "wrong password?";
  else wifiWhy = String("status ") + (int)s;
  return false;
}

// ---------- Weather (Open-Meteo, no API key needed) ----------
bool fetchWeather() {
  lastWeatherMs = millis();
  if (WiFi.status() != WL_CONNECTED) { wxErr = "no wifi"; return false; }

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(10000);

  String url = String("https://api.open-meteo.com/v1/forecast?latitude=") + cfg.lat +
               "&longitude=" + cfg.lon +
               "&current=temperature_2m,apparent_temperature,precipitation,weather_code,wind_speed_10m"
               "&timezone=auto";
  if (!http.begin(client, url)) { wxErr = "begin failed"; return false; }

  int code = http.GET();
  if (code != 200) {
    wxErr = String("HTTP ") + code;
    http.end();
    return false;
  }

  String payload = http.getString();
  http.end();

  JsonDocument doc;
  if (deserializeJson(doc, payload)) { wxErr = "parse error"; return false; }

  wx.tempC = doc["current"]["temperature_2m"] | 0.0f;
  wx.feelsC = doc["current"]["apparent_temperature"] | wx.tempC;
  wx.windKmh = doc["current"]["wind_speed_10m"] | 0.0f;
  wx.precipMm = doc["current"]["precipitation"] | 0.0f;
  wx.code = doc["current"]["weather_code"] | 0;
  wx.valid = true;
  wxErr = "";

  // The clock follows the timezone of the entered location
  int off = doc["utc_offset_seconds"] | 0;
  if (off != lastOffset) {
    configTime(off, 0, "pool.ntp.org", "time.nist.gov");
    lastOffset = off;
  }
  return true;
}

// ---------- Groq API (OpenAI-compatible): outfit advisor ----------
String askAI(const String& userMsg) {
  if (WiFi.status() != WL_CONNECTED) return "No WiFi connection.";

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.setTimeout(25000);
  if (!http.begin(client, "https://api.groq.com/openai/v1/chat/completions")) {
    return "Could not connect to API.";
  }
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Authorization", String("Bearer ") + cfg.key);

  String ctx;
  struct tm ti;
  if (getLocalTime(&ti, 50)) {
    char buf[40];
    strftime(buf, sizeof buf, "%A %H:%M", &ti);
    ctx += String("Local time: ") + buf + ". ";
  }
  if (wx.valid) {
    ctx += String("Weather: ") + String(dispTemp(wx.tempC), 0) + " " + unitChar() +
           ", feels like " + String(dispTemp(wx.feelsC), 0) + " " + unitChar() +
           ", wind " + String(wx.windKmh, 0) + " km/h, precipitation " +
           String(wx.precipMm, 1) + " mm, " + wmoText(wx.code) + ". ";
  } else {
    ctx += "Weather data is unavailable, so say that and give general advice. ";
  }
  String system =
    "You are a clothing advisor on a tiny 240x135 pixel screen. "
    "Based on the conditions, say exactly what to wear: top, bottom, outerwear and shoes, "
    "plus any accessory like an umbrella, hat, gloves or scarf if needed. "
    "Quote temperatures in degrees ";
  system += cfg.useF ? "Fahrenheit. " : "Celsius. ";
  system += "Reply in at most 3 short sentences, plain text only, no markdown, no lists, no emojis. " + ctx;

  JsonDocument req;
  req["model"] = GROQ_MODEL;
  req["max_tokens"] = 600;
  req["reasoning_effort"] = "low";
  req["messages"][0]["role"] = "system";
  req["messages"][0]["content"] = system;
  req["messages"][1]["role"] = "user";
  req["messages"][1]["content"] = userMsg;

  String body;
  serializeJson(req, body);

  int code = http.POST(body);
  String resp = http.getString();
  http.end();

  if (code != 200) return String("API error ") + code;

  JsonDocument doc;
  if (deserializeJson(doc, resp)) return "Bad response from API.";
  const char* text = doc["choices"][0]["message"]["content"];
  if (!text || strlen(text) == 0) return "Empty reply. Press A to try again.";
  return cleanText(text);
}

// ---------- Drawing ----------
void drawDash() {
  auto& d = M5.Display;
  d.setTextWrap(false);

  struct tm ti;
  d.setTextColor(WHITE, BLACK);
  if (getLocalTime(&ti, 50)) {
    char hm[12], date[24];
    if (cfg.h24) {
      snprintf(hm, sizeof hm, "%02d:%02d", ti.tm_hour, ti.tm_min);
    } else {
      int h = ti.tm_hour % 12;
      if (h == 0) h = 12;
      snprintf(hm, sizeof hm, "%2d:%02d", h, ti.tm_min);
    }
    strftime(date, sizeof date, "%a %b %d", &ti);
    d.setTextSize(4);
    d.setCursor(6, 14);
    d.print(hm);
    d.setTextSize(1);
    d.setCursor(130, 38);
    d.print(cfg.h24 ? "  " : (ti.tm_hour >= 12 ? "PM" : "AM"));
    d.setTextSize(2);
    d.setCursor(6, 54);
    d.print(date);
  } else {
    d.setTextSize(2);
    d.setCursor(6, 20);
    d.print("Syncing...");
  }

  d.setTextColor(WHITE, BLACK);
  if (wx.valid) {
    char raw[20], pad[24];

    snprintf(raw, sizeof raw, "%.0f%s", dispTemp(wx.tempC), unitChar());
    snprintf(pad, sizeof pad, "%-4s", raw);
    d.setTextSize(3);
    d.setCursor(150, 14);
    d.print(pad);

    snprintf(raw, sizeof raw, "feels %.0f%s", dispTemp(wx.feelsC), unitChar());
    snprintf(pad, sizeof pad, "%-12s", raw);
    d.setTextSize(1);
    d.setCursor(150, 42);
    d.print(pad);

    snprintf(pad, sizeof pad, "%-13s", wmoText(wx.code));
    d.setTextSize(2);
    d.setCursor(6, 76);
    d.print(pad);
  } else {
    char pad[24];
    d.setTextSize(2);
    d.setCursor(150, 14);
    d.print("No wx");
    d.setTextSize(1);
    d.setTextColor(RED, BLACK);
    snprintf(pad, sizeof pad, "%-14s", wxErr.length() ? wxErr.c_str() : "waiting...");
    d.setCursor(150, 42);
    d.print(pad);
  }

  // Footer: WiFi status, battery, button hints
  d.setTextSize(1);
  d.setTextColor(DARKGREY, BLACK);
  d.setCursor(6, 118);
  d.print(WiFi.status() == WL_CONNECTED ? "WiFi OK" : "No WiFi");

  char bat[16];
  if (batLevel >= 0 && batLevel <= 100) {
    snprintf(bat, sizeof bat, "BAT %d%%%s", batLevel, batChg ? "+" : "");
    d.setTextColor(batChg ? GREEN : (batLevel <= 15 ? RED : DARKGREY), BLACK);
  } else {
    snprintf(bat, sizeof bat, " ");
  }
  char batPad[20];
  snprintf(batPad, sizeof batPad, "%-9s", bat);
  d.setCursor(60, 118);
  d.print(batPad);

  d.setTextColor(DARKGREY, BLACK);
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
  d.print("OUTFIT ADVISOR");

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
  auto mc = M5.config();
  M5.begin(mc);
  M5.Display.setRotation(1);
  M5.Display.setBrightness(128);   // fixed brightness, no dimming and no sleep
  M5.BtnA.setHoldThresh(3000);
  Serial.begin(115200);
  loadConfig();
  updateBattery();

  M5.Display.fillScreen(BLACK);
  M5.Display.setTextColor(WHITE, BLACK);
  M5.Display.setTextSize(2);
  M5.Display.setCursor(6, 30);
  M5.Display.print("Starting...");
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(DARKGREY, BLACK);
  M5.Display.setCursor(6, 70);
  M5.Display.print("Hold A for setup");

  // Setup is mandatory until all five values are saved
  bool wantSetup = false;
  unsigned long t0 = millis();
  while (millis() - t0 < 2500) {
    M5.update();
    if (M5.BtnA.isPressed()) wantSetup = true;
    delay(10);
  }
  if (wantSetup || !configComplete()) runSetupPortal();

  M5.Display.fillScreen(BLACK);
  M5.Display.setTextColor(WHITE, BLACK);
  M5.Display.setTextSize(2);
  M5.Display.setCursor(6, 40);
  M5.Display.print("Connecting...");

  if (connectWifi()) {
    fetchWeather();
    if (lastOffset == -99999) {
      configTime(0, 0, "pool.ntp.org", "time.nist.gov");
      lastOffset = 0;
    }
  } else {
    M5.Display.fillScreen(BLACK);
    M5.Display.setTextColor(WHITE, BLACK);
    M5.Display.setTextSize(2);
    M5.Display.setCursor(6, 20);
    M5.Display.print("WiFi failed");
    M5.Display.setTextSize(1);
    M5.Display.setTextColor(YELLOW, BLACK);
    M5.Display.setCursor(6, 52);
    M5.Display.print(wifiWhy);
    M5.Display.setTextColor(DARKGREY, BLACK);
    M5.Display.setCursor(6, 80);
    M5.Display.print("Hold A for 3 sec to open setup");
    unsigned long t1 = millis();
    while (millis() - t1 < 8000) {
      M5.update();
      if (M5.BtnA.wasHold()) runSetupPortal();
      delay(10);
    }
  }
  M5.Display.fillScreen(BLACK);
  drawDash();
}

void loop() {
  M5.update();

  // Hold A for 3 seconds anywhere: open setup
  if (M5.BtnA.wasHold()) runSetupPortal();

  // Button A: refresh (dash) or ask the assistant (chat)
  if (M5.BtnA.wasClicked()) {
    if (screen == SCR_DASH) {
      fetchWeather();
      M5.Display.fillScreen(BLACK);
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

  // Battery reading every 5 seconds
  if (millis() - lastBatMs > 5000) {
    lastBatMs = millis();
    updateBattery();
  }

  // Redraw the dashboard once a second
  if (screen == SCR_DASH && millis() - lastDashDraw > 1000) {
    lastDashDraw = millis();
    drawDash();
  }

  // Weather: every 15 min, or every minute while it is failing
  unsigned long wxGap = wx.valid ? WEATHER_EVERY_MS : 60000UL;
  if (millis() - lastWeatherMs > wxGap && WiFi.status() == WL_CONNECTED) {
    bool ok = fetchWeather();
    if (ok && screen == SCR_DASH) {
      M5.Display.fillScreen(BLACK);
      drawDash();
    }
  }

  // Reconnect if WiFi drops
  if (WiFi.status() != WL_CONNECTED) {
    static unsigned long lastRetry = 0;
    if (millis() - lastRetry > 30000) {
      lastRetry = millis();
      WiFi.reconnect();
    }
  }

  delay(10);
}
