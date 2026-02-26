// SportsCYD - ESPN Sports Scoreboard for CYD (Cheap Yellow Display)
// Mode 0: Score Feed — your teams, one game per screen, tap to page
// Mode 1: Live Scoreboard — colored block layout for in-progress games
// Mode 2: Today's Board — all games today across selected sports

#include <Arduino.h>
#include <WiFi.h>
#include <time.h>

#include <Arduino_GFX_Library.h>
#include <XPT2046_Touchscreen.h>
#include "Portal.h"
#include "ESPN.h"

/*******************************************************************************
 * Display — CYD ILI9341 320x240 landscape
 ******************************************************************************/
#define GFX_BL 21
Arduino_DataBus *bus = new Arduino_HWSPI(2/*DC*/, 15/*CS*/, 14/*SCK*/, 13/*MOSI*/, 12/*MISO*/);
Arduino_GFX    *gfx = new Arduino_ILI9341(bus, GFX_NOT_DEFINED, 1/*landscape*/);

/*******************************************************************************
 * Touch — XPT2046 on VSPI
 ******************************************************************************/
#define XPT2046_IRQ  36
#define XPT2046_MOSI 32
#define XPT2046_MISO 39
#define XPT2046_CLK  25
#define XPT2046_CS   33
#define TOUCH_DEBOUNCE 300

SPIClass touchSPI(VSPI);
XPT2046_Touchscreen ts(XPT2046_CS, XPT2046_IRQ);
static unsigned long lastTouchTime = 0;

/*******************************************************************************
 * App state
 ******************************************************************************/
#define MODE_FEED       0
#define MODE_SCOREBOARD 1
#define MODE_TODAY      2
#define MODE_UPCOMING   3
#define NUM_MODES       4

#define UPDATE_INTERVAL       (5UL * 60UL * 1000UL)   // 5 min when no live games
#define UPDATE_INTERVAL_LIVE  (30UL * 1000UL)          // 30 s during live games
#define BOOT_LONG_MS     800UL

static int          sc_mode     = 0;
static int          sc_gameIdx  = 0;   // current game in feed / scoreboard
static int          sc_todayPg  = 0;   // page index in today board
static int          sc_upcPg    = 0;   // page index in upcoming board
static bool         sc_fetched  = false;
static unsigned long last_update = 0;

/*******************************************************************************
 * Status bar
 ******************************************************************************/
void showStatus(const char *msg) {
  gfx->fillRect(0, 0, gfx->width(), 20, RGB565_BLACK);
  gfx->setTextColor(RGB565_WHITE);
  gfx->setTextSize(1);
  gfx->setCursor(4, 6);
  gfx->print(msg);
  Serial.println(msg);
}

void showModeBar() {
  // Right side of status shows current mode
  const char* modeNames[] = {"FEED", "LIVE", "TODAY", "UPC"};
  gfx->setTextSize(1);
  gfx->setTextColor(0xFD20);  // orange
  int tw = strlen(modeNames[sc_mode]) * 6;
  gfx->setCursor(gfx->width() - tw - 4, 6);
  gfx->print(modeNames[sc_mode]);
}

void showHint(const char* left, const char* right) {
  gfx->fillRect(0, gfx->height()-12, gfx->width(), 12, RGB565_BLACK);
  gfx->setTextSize(1);
  gfx->setTextColor(0x7BEF);
  gfx->setCursor(4, gfx->height()-10);
  gfx->print(left);
  int tw = strlen(right) * 6;
  gfx->setCursor(gfx->width() - tw - 4, gfx->height()-10);
  gfx->print(right);
}

/*******************************************************************************
 * Fetch both sports
 ******************************************************************************/
void fetchAll() {
  showStatus("Fetching scores...");
  espnGameCount = 0;

  // Build date range today→+6 days if NTP has synced (time > year 2000)
  char dateRange[20] = "";  // "YYYYMMDD-YYYYMMDD"
  char todayDate[11] = "";  // "YYYY-MM-DD" for isFuture comparison
  time_t now = time(nullptr);
  if (now > 946684800UL) {  // sanity: past Jan 1 2000
    struct tm tmNow, tmEnd;
    time_t etNow = now - 5 * 3600UL;  // shift UTC→EST so evening games land on the right date
    gmtime_r(&etNow, &tmNow);
    time_t endTime = etNow + 6 * 86400UL;
    gmtime_r(&endTime, &tmEnd);
    char startStr[9], endStr[9];
    strftime(startStr,  sizeof(startStr),  "%Y%m%d", &tmNow);
    strftime(endStr,    sizeof(endStr),    "%Y%m%d", &tmEnd);
    strftime(todayDate, sizeof(todayDate), "%Y-%m-%d", &tmNow);
    snprintf(dateRange, sizeof(dateRange), "%s-%s", startStr, endStr);
  }

  int r1 = espnFetch(sc_sport1, sc_team1, dateRange, todayDate);
  int r2 = (sc_sport2 > 0) ? espnFetch(sc_sport2, sc_team2, dateRange, todayDate) : 0;

  sc_gameIdx  = 0;
  sc_todayPg  = 0;
  sc_upcPg    = 0;
  sc_fetched  = true;
  last_update = millis();

  char msg[48];
  if (r1 < 0 || r2 < 0) {
    if (espnLastErr[0])
      snprintf(msg, sizeof(msg), "H%d %s", espnLastHttpCode, espnLastErr);
    else
      snprintf(msg, sizeof(msg), "ESPN err HTTP %d", espnLastHttpCode);
  } else {
    snprintf(msg, sizeof(msg), "Loaded %d game%s", espnGameCount, espnGameCount == 1 ? "" : "s");
  }
  showStatus(msg);
  delay(r1 < 0 || r2 < 0 ? 4000 : 600);  // linger longer on error so it's readable
}

/*******************************************************************************
 * MODE 0 — Score Feed
 * One game per screen: team names, scores, status. Tap right/left to page.
 ******************************************************************************/
void renderFeed() {
  gfx->fillRect(0, 20, gfx->width(), gfx->height()-20, RGB565_BLACK);

  if (espnGameCount == 0) {
    gfx->setTextColor(0x7BEF);
    gfx->setTextSize(2);
    gfx->setCursor(60, 100);
    gfx->print("No games found");
    gfx->setTextSize(1);
    gfx->setCursor(70, 125);
    gfx->print("Try different teams");
    showHint("hold=refetch", "mode>>");
    return;
  }

  if (sc_gameIdx >= espnGameCount) sc_gameIdx = 0;
  const Game &g = espnGames[sc_gameIdx];

  // Game counter
  char counter[16];
  snprintf(counter, sizeof(counter), "%d / %d  %s", sc_gameIdx+1, espnGameCount, g.sport);
  gfx->setTextColor(0x7BEF);
  gfx->setTextSize(1);
  gfx->setCursor(4, 22);
  gfx->print(counter);

  // Status pill (colored)
  uint16_t statusColor = g.isLive ? 0x07E0 : (g.isFinal ? 0x7BEF : 0xFFE0);
  gfx->setTextColor(statusColor);
  gfx->setCursor(4, 34);
  gfx->print(g.statusDetail);

  // Away team row
  gfx->fillRect(0, 54, gfx->width(), 60, 0x1082);  // dark gray bg
  gfx->setTextColor(0xFFFF);
  gfx->setTextSize(2);
  gfx->setCursor(8, 60);
  gfx->print(g.awayAbbr);
  gfx->setTextSize(1);
  gfx->setTextColor(0xBDF7);
  gfx->setCursor(8, 80);
  // Truncate long names
  char awayShort[20];
  strncpy(awayShort, g.awayName, 19); awayShort[19] = 0;
  gfx->print(awayShort);
  // Score right-aligned
  gfx->setTextSize(3);
  gfx->setTextColor(0xFFFF);
  int sw = strlen(g.awayScore) * 18;
  gfx->setCursor(gfx->width() - sw - 8, 58);
  gfx->print(g.awayScore);

  // Divider
  gfx->fillRect(0, 114, gfx->width(), 2, 0x4208);
  gfx->setTextSize(1);
  gfx->setTextColor(0x7BEF);
  gfx->setCursor(gfx->width()/2 - 10, 108);
  gfx->print("vs");

  // Home team row
  gfx->fillRect(0, 116, gfx->width(), 60, 0x1082);
  gfx->setTextColor(0xFFFF);
  gfx->setTextSize(2);
  gfx->setCursor(8, 122);
  gfx->print(g.homeAbbr);
  gfx->setTextSize(1);
  gfx->setTextColor(0xBDF7);
  gfx->setCursor(8, 142);
  char homeShort[20];
  strncpy(homeShort, g.homeName, 19); homeShort[19] = 0;
  gfx->print(homeShort);
  gfx->setTextSize(3);
  gfx->setTextColor(0xFFFF);
  sw = strlen(g.homeScore) * 18;
  gfx->setCursor(gfx->width() - sw - 8, 120);
  gfx->print(g.homeScore);

  showHint("< prev  next >", "hold=refetch mode>>");
}

/*******************************************************************************
 * MODE 1 — Live Scoreboard (colored block layout)
 * Skips to live games. If none, shows nearest scheduled.
 ******************************************************************************/
void renderScoreboard() {
  gfx->fillRect(0, 20, gfx->width(), gfx->height()-20, RGB565_BLACK);

  // Find a live game starting from sc_gameIdx
  int target = -1;
  for (int i = 0; i < espnGameCount; i++) {
    int idx = (sc_gameIdx + i) % espnGameCount;
    if (espnGames[idx].isLive) { target = idx; break; }
  }

  if (target == -1) {
    // No live games — show next scheduled
    gfx->setTextColor(0x7BEF);
    gfx->setTextSize(1);
    gfx->setCursor(4, 30);
    gfx->print("No live games right now.");
    // Show first non-final game
    for (int i = 0; i < espnGameCount; i++) {
      if (!espnGames[i].isFinal) {
        gfx->setTextColor(0xFFE0);
        gfx->setTextSize(1);
        gfx->setCursor(4, 50);
        gfx->print("Next:");
        gfx->setCursor(4, 64);
        gfx->printf("%s  vs  %s", espnGames[i].awayAbbr, espnGames[i].homeAbbr);
        gfx->setTextColor(0x07FF);
        gfx->setCursor(4, 80);
        gfx->print(espnGames[i].statusDetail);
        break;
      }
    }
    if (espnGameCount == 0) {
      gfx->setTextSize(2);
      gfx->setCursor(60, 100);
      gfx->print("No games found");
    }
    showHint("hold=refetch", "mode>>");
    return;
  }

  const Game &g = espnGames[target];

  // Sport label top-right
  gfx->setTextColor(0xFD20);
  gfx->setTextSize(1);
  int lw = strlen(g.sport)*6;
  gfx->setCursor(gfx->width()-lw-4, 6);
  gfx->print(g.sport);

  // AWAY block (top)  Y=20..110
  uint16_t awayBg = g.awayColor ? g.awayColor : 0x2945;
  gfx->fillRect(0, 20, gfx->width(), 90, awayBg);
  // Team name
  gfx->setTextColor(0xFFFF);
  gfx->setTextSize(2);
  gfx->setCursor(8, 26);
  char awayShort[16]; strncpy(awayShort, g.awayName, 15); awayShort[15]=0;
  gfx->print(awayShort);
  // Sub label (AWAY)
  gfx->setTextSize(1);
  gfx->setTextColor(0xDEDB);
  gfx->setCursor(8, 44);
  gfx->print("AWAY");
  // Big score
  gfx->setTextSize(4);
  gfx->setTextColor(0xFFFF);
  int sw = strlen(g.awayScore) * 24;
  gfx->setCursor(gfx->width()/2 - sw/2, 52);
  gfx->print(g.awayScore);

  // DIVIDER  Y=110..130
  gfx->fillRect(0, 110, gfx->width(), 20, 0x2104);
  gfx->setTextColor(g.isLive ? 0x07E0 : 0x7BEF);
  gfx->setTextSize(1);
  // Status centered
  int dw = strlen(g.statusDetail)*6;
  gfx->setCursor(gfx->width()/2 - dw/2, 115);
  gfx->print(g.statusDetail);

  // HOME block (bottom) Y=130..220
  uint16_t homeBg = g.homeColor ? g.homeColor : 0x8800;
  gfx->fillRect(0, 130, gfx->width(), 90, homeBg);
  gfx->setTextColor(0xFFFF);
  gfx->setTextSize(2);
  gfx->setCursor(8, 136);
  char homeShort[16]; strncpy(homeShort, g.homeName, 15); homeShort[15]=0;
  gfx->print(homeShort);
  gfx->setTextSize(1);
  gfx->setTextColor(0xDEDB);
  gfx->setCursor(8, 154);
  gfx->print("HOME");
  gfx->setTextSize(4);
  gfx->setTextColor(0xFFFF);
  sw = strlen(g.homeScore) * 24;
  gfx->setCursor(gfx->width()/2 - sw/2, 162);
  gfx->print(g.homeScore);

  showHint("< prev live  next >", "hold=refetch mode>>");
}

/*******************************************************************************
 * MODE 2 — Today's Board (all games, list view, paginated)
 * ~5 games per page. Tap right/left to page.
 ******************************************************************************/
#define TODAY_ROWS_PER_PAGE 5
#define TODAY_ROW_H         40

void renderTodayBoard() {
  gfx->fillRect(0, 20, gfx->width(), gfx->height()-20, RGB565_BLACK);

  // Only show today's games (not future dates)
  int todayIdx[MAX_GAMES];
  int todayCount = 0;
  for (int i = 0; i < espnGameCount; i++)
    if (!espnGames[i].isFuture) todayIdx[todayCount++] = i;

  if (todayCount == 0) {
    gfx->setTextColor(0x7BEF);
    gfx->setTextSize(2);
    gfx->setCursor(60, 100);
    gfx->print("No games found");
    showHint("hold=refetch", "mode>>");
    return;
  }

  int totalPages = (todayCount + TODAY_ROWS_PER_PAGE - 1) / TODAY_ROWS_PER_PAGE;
  if (sc_todayPg >= totalPages) sc_todayPg = 0;

  char counter[20];
  snprintf(counter, sizeof(counter), "pg %d/%d", sc_todayPg+1, totalPages);
  gfx->setTextColor(0x7BEF);
  gfx->setTextSize(1);
  gfx->setCursor(4, 22);
  gfx->print(counter);

  int startIdx = sc_todayPg * TODAY_ROWS_PER_PAGE;
  int y = 32;

  for (int i = startIdx; i < todayCount && i < startIdx + TODAY_ROWS_PER_PAGE; i++) {
    const Game &g = espnGames[todayIdx[i]];

    gfx->setTextColor(0xFD20);
    gfx->setTextSize(1);
    gfx->setCursor(4, y);
    gfx->print(g.sport);

    gfx->setTextColor(0xFFFF);
    gfx->setCursor(36, y);
    gfx->printf("%s @ %s", g.awayAbbr, g.homeAbbr);

    uint16_t sc = g.isLive ? 0x07E0 : (g.isFinal ? 0x7BEF : 0xFFE0);
    gfx->setTextColor(sc);
    char right[24];
    if (g.isFinal || g.isLive)
      snprintf(right, sizeof(right), "%s-%s %s", g.awayScore, g.homeScore, g.statusDetail);
    else
      snprintf(right, sizeof(right), "%s", g.statusDetail);
    int rw = strlen(right)*6;
    if (rw > 180) { right[29] = 0; rw = strlen(right)*6; }
    gfx->setCursor(gfx->width() - rw - 4, y);
    gfx->print(right);

    y += 14;
    gfx->fillRect(4, y, gfx->width()-8, 1, 0x2104);
    y += 3;
  }

  showHint("< prev  next >", "hold=refetch mode>>");
}

/*******************************************************************************
 * MODE 3 — Upcoming Games (scheduled, not yet started)
 ******************************************************************************/
void renderUpcoming() {
  gfx->fillRect(0, 20, gfx->width(), gfx->height()-20, RGB565_BLACK);

  // Collect indices of upcoming games
  int upcIdx[MAX_GAMES];
  int upcCount = 0;
  for (int i = 0; i < espnGameCount; i++) {
    if (!espnGames[i].isLive && !espnGames[i].isFinal) upcIdx[upcCount++] = i;
  }

  if (upcCount == 0) {
    gfx->setTextColor(0x7BEF);
    gfx->setTextSize(2);
    gfx->setCursor(30, 90);
    gfx->print("No upcoming");
    gfx->setCursor(50, 115);
    gfx->print("games");
    showHint("hold=refetch", "mode>>");
    return;
  }

  int totalPages = (upcCount + TODAY_ROWS_PER_PAGE - 1) / TODAY_ROWS_PER_PAGE;
  if (sc_upcPg >= totalPages) sc_upcPg = 0;

  char counter[20];
  snprintf(counter, sizeof(counter), "upcoming %d/%d", sc_upcPg+1, totalPages);
  gfx->setTextColor(0x07FF);  // cyan
  gfx->setTextSize(1);
  gfx->setCursor(4, 22);
  gfx->print(counter);

  int startIdx = sc_upcPg * TODAY_ROWS_PER_PAGE;
  int y = 32;

  for (int i = startIdx; i < upcCount && i < startIdx + TODAY_ROWS_PER_PAGE; i++) {
    const Game &g = espnGames[upcIdx[i]];

    // Sport tag
    gfx->setTextColor(0xFD20);
    gfx->setTextSize(1);
    gfx->setCursor(4, y);
    gfx->print(g.sport);

    // Matchup
    gfx->setTextColor(0xFFFF);
    gfx->setCursor(36, y);
    gfx->printf("%s @ %s", g.awayAbbr, g.homeAbbr);

    // Tip-off time right-aligned (yellow = scheduled)
    gfx->setTextColor(0xFFE0);
    int rw = strlen(g.statusDetail) * 6;
    gfx->setCursor(gfx->width() - rw - 4, y);
    gfx->print(g.statusDetail);

    y += 14;
    gfx->fillRect(4, y, gfx->width()-8, 1, 0x2104);
    y += 3;
  }

  showHint("< prev  next >", "hold=refetch mode>>");
}

/*******************************************************************************
 * Render current mode
 ******************************************************************************/
void renderCurrentMode() {
  showStatus("");
  // Sport label in status
  char label[48];
  if (sc_sport2 > 0)
    snprintf(label, sizeof(label), "%s / %s", SPORT_LABELS[sc_sport1], SPORT_LABELS[sc_sport2]);
  else
    snprintf(label, sizeof(label), "%s", SPORT_LABELS[sc_sport1]);
  gfx->setTextColor(0xBDF7);
  gfx->setTextSize(1);
  gfx->setCursor(4, 6);
  gfx->print(label);
  showModeBar();

  switch (sc_mode) {
    case MODE_FEED:       renderFeed();       break;
    case MODE_SCOREBOARD: renderScoreboard(); break;
    case MODE_TODAY:      renderTodayBoard(); break;
    case MODE_UPCOMING:   renderUpcoming();   break;
  }
}

/*******************************************************************************
 * Navigation helpers
 ******************************************************************************/
void goNext() {
  switch (sc_mode) {
    case MODE_FEED:
      if (espnGameCount > 0) sc_gameIdx = (sc_gameIdx + 1) % espnGameCount;
      break;
    case MODE_SCOREBOARD: {
      // Advance to next live game
      int start = (sc_gameIdx + 1) % max(espnGameCount, 1);
      sc_gameIdx = start;
      break;
    }
    case MODE_TODAY: {
      int pages = (espnGameCount + TODAY_ROWS_PER_PAGE - 1) / max(TODAY_ROWS_PER_PAGE, 1);
      if (pages > 0) sc_todayPg = (sc_todayPg + 1) % pages;
      break;
    }
    case MODE_UPCOMING: {
      // count upcoming games to determine pages
      int upc = 0;
      for (int i = 0; i < espnGameCount; i++) if (!espnGames[i].isLive && !espnGames[i].isFinal) upc++;
      int pages = (upc + TODAY_ROWS_PER_PAGE - 1) / max(TODAY_ROWS_PER_PAGE, 1);
      if (pages > 0) sc_upcPg = (sc_upcPg + 1) % pages;
      break;
    }
  }
  renderCurrentMode();
}

void goPrev() {
  switch (sc_mode) {
    case MODE_FEED:
      if (espnGameCount > 0) sc_gameIdx = (sc_gameIdx - 1 + espnGameCount) % espnGameCount;
      break;
    case MODE_SCOREBOARD:
      if (espnGameCount > 0) sc_gameIdx = (sc_gameIdx - 1 + espnGameCount) % espnGameCount;
      break;
    case MODE_TODAY: {
      int pages = (espnGameCount + TODAY_ROWS_PER_PAGE - 1) / max(TODAY_ROWS_PER_PAGE, 1);
      if (pages > 0) sc_todayPg = (sc_todayPg - 1 + pages) % pages;
      break;
    }
    case MODE_UPCOMING: {
      int upc = 0;
      for (int i = 0; i < espnGameCount; i++) if (!espnGames[i].isLive && !espnGames[i].isFinal) upc++;
      int pages = (upc + TODAY_ROWS_PER_PAGE - 1) / max(TODAY_ROWS_PER_PAGE, 1);
      if (pages > 0) sc_upcPg = (sc_upcPg - 1 + pages) % pages;
      break;
    }
  }
  renderCurrentMode();
}

void cycleMode() {
  sc_mode = (sc_mode + 1) % NUM_MODES;
  sc_gameIdx = 0;
  sc_todayPg = 0;
  sc_upcPg   = 0;
  renderCurrentMode();
}

/*******************************************************************************
 * Touch handler
 ******************************************************************************/
void handleTouch() {
  if (ts.tirqTouched() && ts.touched()) {
    if (millis() - lastTouchTime > TOUCH_DEBOUNCE) {
      lastTouchTime = millis();
      TS_Point p = ts.getPoint();
      int x = map(p.x, 200, 3700, 0, gfx->width());
      int y = map(p.y, 240, 3800, 0, gfx->height());

      // Bottom strip (last 30px) = cycle mode
      if (y > gfx->height() - 30) {
        cycleMode();
      } else if (x >= gfx->width() / 2) {
        goNext();
      } else {
        goPrev();
      }
    }
  }
}

/*******************************************************************************
 * Setup
 ******************************************************************************/
void setup() {
  Serial.begin(115200);
  Serial.println("SportsCYD - ESPN Scoreboard (CYD)");

  if (!gfx->begin()) Serial.println("gfx->begin() failed!");
  gfx->fillScreen(RGB565_BLACK);

  pinMode(GFX_BL, OUTPUT);
  digitalWrite(GFX_BL, HIGH);

  touchSPI.begin(XPT2046_CLK, XPT2046_MISO, XPT2046_MOSI, XPT2046_CS);
  ts.begin(touchSPI);
  ts.setRotation(1);

  pinMode(0, INPUT_PULLUP);  // BOOT button

  scLoadSettings();

  bool showPortal = !sc_has_settings;
  if (!showPortal) {
    showStatus("Hold BOOT for setup...");
    for (int i = 0; i < 30 && !showPortal; i++) {
      if (digitalRead(0) == LOW) showPortal = true;
      delay(100);
    }
  }

  if (showPortal) {
    scInitPortal();
    while (!portalDone) { scRunPortal(); delay(5); }
    scClosePortal();
  }

  gfx->fillScreen(RGB565_BLACK);
  WiFi.mode(WIFI_STA);
  WiFi.begin(sc_wifi_ssid, sc_wifi_pass);

  int dots = 0;
  unsigned long wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - wifiStart > 30000) {
      char err[60];
      snprintf(err, sizeof(err), "WiFi failed: \"%s\"", sc_wifi_ssid);
      showStatus(err);
      while (true) delay(1000);
    }
    delay(500);
    char msg[48];
    snprintf(msg, sizeof(msg), "Connecting to WiFi%.*s", (dots % 4)+1, "....");
    showStatus(msg);
    dots++;
  }
  showStatus("WiFi connected!");
  configTime(0, 0, "pool.ntp.org");
  // Wait up to 5 s for NTP sync so date-range fetches work on first load
  showStatus("Syncing time...");
  unsigned long ntpStart = millis();
  while (time(nullptr) < 946684800UL && millis() - ntpStart < 5000) delay(100);
}

/*******************************************************************************
 * Loop
 ******************************************************************************/
unsigned long last_clock = 0;

void loop() {
  handleTouch();

  // BOOT: short = cycle mode, hold = re-fetch
  if (digitalRead(0) == LOW) {
    delay(50);
    if (digitalRead(0) == LOW) {
      unsigned long t = millis();
      while (digitalRead(0) == LOW) delay(10);
      if (millis() - t >= BOOT_LONG_MS) {
        last_update = 0;  // force re-fetch
      } else {
        cycleMode();
      }
    }
  }

  // Auto-fetch — 30 s during live games, 5 min otherwise
  bool anyLive = false;
  for (int i = 0; i < espnGameCount; i++) { if (espnGames[i].isLive) { anyLive = true; break; } }
  unsigned long interval = anyLive ? UPDATE_INTERVAL_LIVE : UPDATE_INTERVAL;
  if (last_update == 0 || millis() - last_update > interval) {
    fetchAll();
    renderCurrentMode();
  }

  delay(50);
}
