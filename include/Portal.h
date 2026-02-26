#pragma once

#include <Arduino_GFX_Library.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include "ESPN.h"

extern Arduino_GFX *gfx;

// ---------------------------------------------------------------------------
// Persisted settings
// ---------------------------------------------------------------------------
static char sc_wifi_ssid[64] = "";
static char sc_wifi_pass[64] = "";
static int  sc_sport1        = 2;   // default NBA
static char sc_team1[64]     = "";  // empty = all games for sport1
static int  sc_sport2        = 0;   // 0 = None
static char sc_team2[64]     = "";
static bool sc_has_settings  = false;

// ---------------------------------------------------------------------------
// Portal state
// ---------------------------------------------------------------------------
static WebServer *portalServer = nullptr;
static DNSServer *portalDNS    = nullptr;
static bool       portalDone   = false;

// ---------------------------------------------------------------------------
// NVS
// ---------------------------------------------------------------------------
static void scLoadSettings() {
  Preferences prefs;
  prefs.begin("sportscyd", true);
  String ssid  = prefs.getString("ssid",  "");
  String pass  = prefs.getString("pass",  "");
  String team1 = prefs.getString("team1", "");
  String team2 = prefs.getString("team2", "");
  sc_sport1    = prefs.getInt("sport1", 2);
  sc_sport2    = prefs.getInt("sport2", 0);
  prefs.end();

  ssid.toCharArray(sc_wifi_ssid, sizeof(sc_wifi_ssid));
  pass.toCharArray(sc_wifi_pass, sizeof(sc_wifi_pass));
  team1.toCharArray(sc_team1,    sizeof(sc_team1));
  team2.toCharArray(sc_team2,    sizeof(sc_team2));
  sc_sport1       = constrain(sc_sport1, 1, 6);
  sc_sport2       = constrain(sc_sport2, 0, 6);
  sc_has_settings = (ssid.length() > 0);
}

static void scSaveSettings(const char *ssid, const char *pass,
                            int sport1, const char *team1,
                            int sport2, const char *team2) {
  Preferences prefs;
  prefs.begin("sportscyd", false);
  prefs.putString("ssid",  ssid);
  prefs.putString("pass",  pass);
  prefs.putString("team1", team1);
  prefs.putString("team2", team2);
  prefs.putInt("sport1", sport1);
  prefs.putInt("sport2", sport2);
  prefs.end();

  strncpy(sc_wifi_ssid, ssid,  sizeof(sc_wifi_ssid)-1);
  strncpy(sc_wifi_pass, pass,  sizeof(sc_wifi_pass)-1);
  strncpy(sc_team1,     team1, sizeof(sc_team1)-1);
  strncpy(sc_team2,     team2, sizeof(sc_team2)-1);
  sc_sport1       = constrain(sport1, 1, 6);
  sc_sport2       = constrain(sport2, 0, 6);
  sc_has_settings = true;
}

// ---------------------------------------------------------------------------
// On-screen portal instructions
// ---------------------------------------------------------------------------
static void scShowPortalScreen() {
  gfx->fillScreen(RGB565_BLACK);

  gfx->setTextColor(0xFD20);  // orange
  gfx->setTextSize(2);
  gfx->setCursor(30, 5);
  gfx->print("SportsCYD Setup");

  gfx->setTextColor(RGB565_WHITE);
  gfx->setTextSize(1);
  gfx->setCursor(60, 28);
  gfx->print("ESPN Scoreboard for CYD");

  gfx->setTextColor(0xFFE0);  // yellow
  gfx->setCursor(4, 48);
  gfx->print("1. Connect to WiFi:");
  gfx->setTextColor(0xFD20);
  gfx->setTextSize(2);
  gfx->setCursor(14, 60);
  gfx->print("SportsCYD_Setup");

  gfx->setTextColor(0xFFE0);
  gfx->setTextSize(1);
  gfx->setCursor(4, 84);
  gfx->print("2. Open browser:");
  gfx->setTextColor(0xFD20);
  gfx->setTextSize(2);
  gfx->setCursor(50, 96);
  gfx->print("192.168.4.1");

  gfx->setTextColor(0xFFE0);
  gfx->setTextSize(1);
  gfx->setCursor(4, 120);
  gfx->print("3. Select sports & teams,");
  gfx->setCursor(4, 132);
  gfx->print("   then tap Save.");

  if (sc_has_settings) {
    gfx->setTextColor(0x07E0);
    gfx->setCursor(4, 154);
    gfx->print("Existing settings found.");
    gfx->setCursor(4, 166);
    gfx->print("Tap 'No Changes' to keep.");
  }
}

// ---------------------------------------------------------------------------
// Web handlers
// ---------------------------------------------------------------------------
static void scHandleRoot() {
  String html = "<!DOCTYPE html><html><head>"
    "<meta charset='UTF-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>SportsCYD Setup</title>"
    "<style>"
    "body{background:#0d0d0d;color:#ff8c00;font-family:Arial,sans-serif;"
         "text-align:center;padding:20px;max-width:480px;margin:auto;}"
    "h1{color:#ffaa00;font-size:1.6em;margin-bottom:4px;}"
    "p{color:#886644;font-size:0.9em;}"
    "label{display:block;text-align:left;margin:14px 0 4px;color:#ffcc66;font-weight:bold;}"
    "input,select{width:100%;box-sizing:border-box;background:#1a1000;color:#ffaa00;"
                 "border:2px solid #884400;border-radius:6px;padding:10px;font-size:1em;}"
    "small{display:block;text-align:left;color:#554422;font-size:0.8em;margin:2px 0 6px;}"
    ".btn{display:block;width:100%;padding:14px;margin:10px 0;font-size:1.05em;"
         "border-radius:8px;border:none;cursor:pointer;font-weight:bold;}"
    ".btn-save{background:#332200;color:#ffaa00;border:2px solid #885500;}"
    ".btn-save:hover{background:#553300;}"
    ".btn-skip{background:#111;color:#555;border:2px solid #333;}"
    ".btn-skip:hover{background:#222;color:#888;}"
    ".note{color:#443322;font-size:0.82em;margin-top:16px;}"
    "hr{border:1px solid #332200;margin:20px 0;}"
    ".section{background:#1a0d00;border:1px solid #441100;border-radius:8px;"
             "padding:12px;margin:12px 0;text-align:left;}"
    ".section h3{color:#ffaa00;margin:0 0 8px;font-size:1em;}"
    "</style></head><body>"
    "<h1>&#127944; SportsCYD Setup</h1>"
    "<p>ESPN scores for NFL, NBA, MLB, NHL, CFB &amp; CBB on your CYD.</p>"
    "<form method='post' action='/save'>"
    "<label>WiFi Network (SSID):</label>"
    "<input type='text' name='ssid' value='";
  html += String(sc_wifi_ssid);
  html += "' placeholder='Your 2.4 GHz WiFi name' maxlength='63' required>"
    "<label>WiFi Password:</label>"
    "<input type='password' name='pass' value='";
  html += String(sc_wifi_pass);
  html += "' placeholder='Leave blank if open network' maxlength='63'>"
    "<div class='section'><h3>&#127944; Primary Sport &amp; Team</h3>"
    "<label>Sport:</label>"
    "<select name='sport1'>";
  for (int i = 1; i < NUM_SPORTS; i++) {
    html += "<option value='" + String(i) + "'";
    if (sc_sport1 == i) html += " selected";
    html += ">";
    html += SPORT_LABELS[i];
    html += "</option>";
  }
  html += "</select>"
    "<label>Team Name (optional):</label>"
    "<input type='text' name='team1' value='";
  html += String(sc_team1);
  html += "' placeholder='e.g. Lakers  — leave blank for all games' maxlength='63'>"
    "<small>Partial name or abbreviation works (e.g. \"lak\", \"LAL\")</small>"
    "</div>"
    "<div class='section'><h3>&#127944; Second Sport &amp; Team (optional)</h3>"
    "<label>Sport:</label>"
    "<select name='sport2'>"
    "<option value='0'";
  if (sc_sport2 == 0) html += " selected";
  html += ">None</option>";
  for (int i = 1; i < NUM_SPORTS; i++) {
    html += "<option value='" + String(i) + "'";
    if (sc_sport2 == i) html += " selected";
    html += ">";
    html += SPORT_LABELS[i];
    html += "</option>";
  }
  html += "</select>"
    "<label>Team Name (optional):</label>"
    "<input type='text' name='team2' value='";
  html += String(sc_team2);
  html += "' placeholder='e.g. Chiefs  — leave blank for all games' maxlength='63'>"
    "<small>Ignored if sport is None</small>"
    "</div>"
    "<br><button class='btn btn-save' type='submit'>&#128190; Save &amp; Connect</button>"
    "</form>";
  if (sc_has_settings) {
    html += "<hr>"
      "<form method='post' action='/nochange'>"
      "<button class='btn btn-skip' type='submit'>&#10006; No Changes &mdash; Use Current Settings</button>"
      "</form>";
  }
  html += "<p class='note'>&#9888; ESP32 supports 2.4 GHz WiFi only.</p>"
    "</body></html>";

  portalServer->send(200, "text/html", html);
}

static void scHandleSave() {
  String ssid  = portalServer->hasArg("ssid")   ? portalServer->arg("ssid")          : "";
  String pass  = portalServer->hasArg("pass")   ? portalServer->arg("pass")          : "";
  int    sport1 = portalServer->hasArg("sport1") ? constrain(portalServer->arg("sport1").toInt(), 1, 6) : 2;
  String team1  = portalServer->hasArg("team1")  ? portalServer->arg("team1")         : "";
  int    sport2 = portalServer->hasArg("sport2") ? constrain(portalServer->arg("sport2").toInt(), 0, 6) : 0;
  String team2  = portalServer->hasArg("team2")  ? portalServer->arg("team2")         : "";

  if (ssid.length() == 0) {
    portalServer->send(400, "text/html",
      "<html><body style='background:#0d0d0d;color:#ff5555;font-family:Arial;"
      "text-align:center;padding:40px'>"
      "<h2>&#10060; SSID cannot be empty!</h2>"
      "<a href='/' style='color:#ffaa00'>&#8592; Go Back</a></body></html>");
    return;
  }

  scSaveSettings(ssid.c_str(), pass.c_str(), sport1, team1.c_str(), sport2, team2.c_str());

  String summary = String(SPORT_LABELS[sport1]);
  if (team1.length()) summary += ": " + team1;
  if (sport2 > 0) {
    summary += "  +  " + String(SPORT_LABELS[sport2]);
    if (team2.length()) summary += ": " + team2;
  }

  String html = "<html><head><meta charset='UTF-8'>"
    "<style>body{background:#0d0d0d;color:#ffaa00;font-family:Arial;"
    "text-align:center;padding:40px;}h2{color:#ffcc00;}"
    "p{color:#886644;}small{color:#443322;font-size:0.8em;}</style></head><body>"
    "<h2>&#9989; Settings Saved!</h2>"
    "<p>Connecting to <b>" + ssid + "</b>...</p>"
    "<p><small>" + summary + "</small></p>"
    "<p>You can close this page and disconnect from <b>SportsCYD_Setup</b>.</p>"
    "</body></html>";
  portalServer->send(200, "text/html", html);

  delay(1500);
  portalDone = true;
}

static void scHandleNoChange() {
  portalServer->send(200, "text/html",
    "<html><head><meta charset='UTF-8'>"
    "<style>body{background:#0d0d0d;color:#ffaa00;font-family:Arial;"
    "text-align:center;padding:40px;}h2{color:#ffcc00;}"
    "p{color:#886644;}</style></head><body>"
    "<h2>&#128077; No Changes</h2>"
    "<p>Using saved settings. Device connecting now.</p>"
    "<p>Disconnect from <b>SportsCYD_Setup</b>.</p>"
    "</body></html>");
  delay(1500);
  portalDone = true;
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
static void scInitPortal() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP("SportsCYD_Setup", "");
  delay(500);

  portalDNS    = new DNSServer();
  portalServer = new WebServer(80);

  portalDNS->start(53, "*", WiFi.softAPIP());
  portalServer->on("/",         scHandleRoot);
  portalServer->on("/save",     HTTP_POST, scHandleSave);
  portalServer->on("/nochange", HTTP_POST, scHandleNoChange);
  portalServer->onNotFound(scHandleRoot);
  portalServer->begin();

  portalDone = false;
  scShowPortalScreen();

  Serial.printf("[Portal] AP up — connect to SportsCYD_Setup, open %s\n",
                WiFi.softAPIP().toString().c_str());
}

static void scRunPortal()   { portalDNS->processNextRequest(); portalServer->handleClient(); }

static void scClosePortal() {
  portalServer->stop();
  portalDNS->stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  delay(300);
  delete portalServer; portalServer = nullptr;
  delete portalDNS;    portalDNS    = nullptr;
}
