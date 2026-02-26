#pragma once

#include <WiFiClientSecure.h>
#include <ArduinoJson.h>

// ---------------------------------------------------------------------------
// Minimal HTTP/1.1 chunked-transfer decoder.
// ESPN always responds with Transfer-Encoding: chunked over HTTP/1.1.
// getStreamPtr() returns the raw SSL socket (chunk headers included), so we
// must strip the "<hex-size>\r\n … \r\n" framing before feeding ArduinoJson.
// ---------------------------------------------------------------------------
class ChunkedDecoder : public Stream {
  WiFiClient *_s;
  size_t      _left = 0;
  bool        _done = false;

  bool _wait(uint32_t ms = 3000) {
    uint32_t t = millis();
    while (!_s->available()) {
      if (millis() - t > ms) return false;
      delay(1);
    }
    return true;
  }

  String _readLine() {
    String line;
    while (_wait(2000)) {
      char c = (char)_s->read();
      if (c == '\n') break;
      if (c != '\r') line += c;
    }
    return line;
  }

  void _nextChunk() {
    String hex = _readLine();
    int semi = hex.indexOf(';');          // ignore chunk-extensions
    if (semi >= 0) hex = hex.substring(0, semi);
    hex.trim();
    long sz = strtol(hex.c_str(), nullptr, 16);
    if (sz <= 0) _done = true;
    else         _left = (size_t)sz;
  }

public:
  explicit ChunkedDecoder(WiFiClient *s) : _s(s) { _nextChunk(); }

  int available() override { return (!_done && _left > 0 && _s->available()) ? 1 : 0; }

  int read() override {
    if (_done || _left == 0) return -1;
    if (!_wait())             return -1;
    int b = _s->read();
    if (b < 0) return -1;
    if (--_left == 0) {
      _readLine();   // consume trailing \r\n after chunk body
      _nextChunk();  // load next chunk-size line
    }
    return b;
  }

  int peek() override { return _s->peek(); }
  size_t write(uint8_t) override { return 0; }
};

// ---------------------------------------------------------------------------
// Sport definitions  (index 0 = None, 1-6 = real sports)
// ---------------------------------------------------------------------------
#define NUM_SPORTS 7
static const char* SPORT_PATHS[] = {
  "",
  "football/nfl",
  "basketball/nba",
  "baseball/mlb",
  "hockey/nhl",
  "football/college-football",
  "basketball/mens-college-basketball"
};
static const char* SPORT_LABELS[] = {
  "None", "NFL", "NBA", "MLB", "NHL", "CFB", "CBB"
};

// ---------------------------------------------------------------------------
// Game data structure
// ---------------------------------------------------------------------------
#define MAX_GAMES 80

struct Game {
  char     awayName[24];
  char     homeName[24];
  char     awayAbbr[6];
  char     homeAbbr[6];
  char     awayScore[6];
  char     homeScore[6];
  char     statusDetail[36]; // "Final", "Q3 2:45", "Sat, March 1st at 7:30 PM EST"
  char     sport[6];         // "NFL", "NBA", etc.
  uint16_t awayColor;        // RGB565
  uint16_t homeColor;        // RGB565
  bool     isLive;
  bool     isFinal;
  bool     isFuture;         // true = game is on a future date (not today)
};

static Game espnGames[MAX_GAMES];
static int  espnGameCount    = 0;
static int  espnLastHttpCode = 0;
static char espnLastErr[20]  = "";   // ArduinoJson error code string for diagnostics

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
static uint16_t hexToRGB565(const char* hex) {
  if (!hex || strlen(hex) < 6) return 0x4208;  // dark gray default
  unsigned long rgb = strtoul(hex, nullptr, 16);
  uint8_t r = (rgb >> 16) & 0xFF;
  uint8_t g = (rgb >> 8)  & 0xFF;
  uint8_t b =  rgb        & 0xFF;
  return ((uint16_t)(r >> 3) << 11) | ((uint16_t)(g >> 2) << 5) | (uint16_t)(b >> 3);
}

// Returns true if teamQuery matches displayName or abbreviation (case-insensitive).
// Empty query = match everything.
static bool nameMatches(const char* displayName, const char* abbr, const char* query) {
  if (!query || strlen(query) == 0) return true;
  String dn(displayName); dn.toLowerCase();
  String ab(abbr);        ab.toLowerCase();
  String q(query);        q.toLowerCase(); q.trim();
  if (q.length() == 0) return true;
  return dn.indexOf(q) >= 0 || ab.indexOf(q) >= 0;
}

// ---------------------------------------------------------------------------
// Fetch ESPN scoreboard for one sport, append matching games to espnGames[].
// Call espnGameCount = 0 before the first fetch to clear.
// Returns number of games added.
// ---------------------------------------------------------------------------
// dateRange: "YYYYMMDD-YYYYMMDD" to span multiple days, "" = today only
// todayDate: "YYYY-MM-DD" UTC used to mark isFuture; "" = don't mark
static int espnFetch(int sportIdx, const char* teamQuery,
                     const char* dateRange = "", const char* todayDate = "") {
  if (sportIdx < 1 || sportIdx > 6) return 0;

  String path = "/apis/site/v2/sports/";
  path += SPORT_PATHS[sportIdx];
  path += "/scoreboard";
  if (dateRange && strlen(dateRange) > 0) {
    path += "?dates=";
    path += dateRange;
  }

  Serial.printf("[ESPN] GET site.api.espn.com%s\n", path.c_str());

  // Use raw WiFiClientSecure + HTTP/1.0 — the server responds without
  // chunked transfer encoding, so ArduinoJson can stream directly.
  // HTTPClient + getStreamPtr() gives a raw chunked stream (parse fails).
  // HTTPClient + getString()   needs ~128 KB contiguous heap (unavailable
  //   after WiFi+SSL fragmentation on a 320 KB ESP32).
  WiFiClientSecure client;
  client.setInsecure();

  if (!client.connect("site.api.espn.com", 443, 15000)) {
    Serial.println("[ESPN] connect failed");
    espnLastHttpCode = -1;
    return -1;
  }

  // Extend Stream read timeout so timedRead() doesn't give up between TCP packets
  // (default is 1 s; ArduinoJson uses readBytes() → timedRead() under the hood)
  client.setTimeout(15000);

  client.print("GET ");
  client.print(path);
  client.print(" HTTP/1.0\r\n"
               "Host: site.api.espn.com\r\n"
               "User-Agent: SportsCYD/1.0 ESP32\r\n"
               "Connection: close\r\n"
               "\r\n");

  // Read status line
  String statusLine = client.readStringUntil('\n');
  statusLine.trim();
  Serial.printf("[ESPN] %s\n", statusLine.c_str());

  espnLastHttpCode = 0;
  if (statusLine.startsWith("HTTP/")) {
    int sp = statusLine.indexOf(' ');
    if (sp > 0) espnLastHttpCode = statusLine.substring(sp + 1, sp + 4).toInt();
  }
  if (espnLastHttpCode != 200) {
    client.stop();
    return -1;
  }

  // Discard headers until blank line
  while (client.connected() || client.available()) {
    String line = client.readStringUntil('\n');
    line.trim();
    if (line.length() == 0) break;
  }

  // Minimal filter — only pull fields we display
  DynamicJsonDocument filter(2048);
  filter["events"][0]["date"]                                                          = true;
  filter["events"][0]["status"]["type"]["shortDetail"] = true;
  filter["events"][0]["status"]["type"]["name"]        = true;
  filter["events"][0]["competitions"][0]["competitors"][0]["team"]["displayName"]  = true;
  filter["events"][0]["competitions"][0]["competitors"][0]["team"]["abbreviation"] = true;
  filter["events"][0]["competitions"][0]["competitors"][0]["team"]["color"]        = true;
  filter["events"][0]["competitions"][0]["competitors"][0]["score"]                = true;
  filter["events"][0]["competitions"][0]["competitors"][0]["homeAway"]             = true;
  filter["events"][0]["competitions"][0]["competitors"][1]["team"]["displayName"]  = true;
  filter["events"][0]["competitions"][0]["competitors"][1]["team"]["abbreviation"] = true;
  filter["events"][0]["competitions"][0]["competitors"][1]["team"]["color"]        = true;
  filter["events"][0]["competitions"][0]["competitors"][1]["score"]                = true;
  filter["events"][0]["competitions"][0]["competitors"][1]["homeAway"]             = true;

  // Body streams until connection close — no chunked framing, no large allocation
  DynamicJsonDocument doc(32768);  // larger: up to a week of games
  DeserializationError err = deserializeJson(doc, client,
                               DeserializationOption::Filter(filter),
                               DeserializationOption::NestingLimit(100));
  client.stop();

  if (err) {
    strncpy(espnLastErr, err.c_str(), sizeof(espnLastErr) - 1);
    Serial.printf("[ESPN] JSON error: %s\n", err.c_str());
    return -2;
  }
  espnLastErr[0] = '\0';

  int added = 0;
  for (JsonObject ev : doc["events"].as<JsonArray>()) {
    if (espnGameCount >= MAX_GAMES) break;

    JsonArray comps = ev["competitions"][0]["competitors"].as<JsonArray>();
    if (comps.size() < 2) continue;

    // Separate home and away
    JsonObject away, home;
    for (JsonObject c : comps) {
      if (strcmp(c["homeAway"] | "home", "away") == 0) away = c;
      else                                               home = c;
    }
    if (away.isNull() || home.isNull()) continue;

    const char* awayName = away["team"]["displayName"] | "Unknown";
    const char* awayAbbr = away["team"]["abbreviation"] | "???";
    const char* homeName = home["team"]["displayName"] | "Unknown";
    const char* homeAbbr = home["team"]["abbreviation"] | "???";

    if (!nameMatches(awayName, awayAbbr, teamQuery) &&
        !nameMatches(homeName, homeAbbr, teamQuery)) continue;

    const char* statusName   = ev["status"]["type"]["name"]        | "STATUS_SCHEDULED";
    const char* statusDetail = ev["status"]["type"]["shortDetail"] | "TBD";
    const char* awayScoreStr = away["score"] | "-";
    const char* homeScoreStr = home["score"] | "-";

    Game &g = espnGames[espnGameCount];
    memset(&g, 0, sizeof(g));
    strncpy(g.awayName,     awayName,    sizeof(g.awayName)-1);
    strncpy(g.homeName,     homeName,    sizeof(g.homeName)-1);
    strncpy(g.awayAbbr,     awayAbbr,    sizeof(g.awayAbbr)-1);
    strncpy(g.homeAbbr,     homeAbbr,    sizeof(g.homeAbbr)-1);
    strncpy(g.awayScore,    awayScoreStr, sizeof(g.awayScore)-1);
    strncpy(g.homeScore,    homeScoreStr, sizeof(g.homeScore)-1);
    strncpy(g.statusDetail, statusDetail, sizeof(g.statusDetail)-1);
    strncpy(g.sport,        SPORT_LABELS[sportIdx], sizeof(g.sport)-1);
    g.awayColor = hexToRGB565(away["team"]["color"] | "333333");
    g.homeColor = hexToRGB565(home["team"]["color"] | "333333");
    g.isLive    = strstr(statusName, "IN_PROGRESS") != nullptr;
    g.isFinal   = strstr(statusName, "FINAL")       != nullptr;
    // isFuture: true if event date doesn't match today (todayDate = "YYYY-MM-DD")
    const char* evDate = ev["date"] | "";
    g.isFuture  = (todayDate[0] != '\0' && strncmp(evDate, todayDate, 10) != 0);

    espnGameCount++;
    added++;
  }

  Serial.printf("[ESPN] %d games added for %s\n", added, SPORT_LABELS[sportIdx]);
  return added;
}
