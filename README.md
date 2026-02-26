# SportsCYD 🏀🏈⚾🏒

A live ESPN sports scoreboard for the **CYD (Cheap Yellow Display)** — an ESP32 with a built-in 320×240 ILI9341 touchscreen. Pulls real scores, live updates, and a full week of upcoming games directly from ESPN's API over WiFi. No account, no API key, no subscription required.

---

## Photos

| TODAY Mode — Nightly Scores | FEED Mode — One Game at a Time |
|:---:|:---:|
| ![TODAY mode showing NBA final scores](IMG_20260225_235840.jpg) | ![FEED mode showing SAC vs HOU](IMG_20260225_235924.jpg) |

---

## Features

- **Live scores** from ESPN with automatic fast refresh (every 30 seconds during live games, every 5 minutes otherwise)
- **4 display modes** cycled by touch — FEED, LIVE, TODAY, UPC
- **6 supported sports** — NFL, NBA, MLB, NHL, College Football (CFB), College Basketball (CBB)
- **Up to 2 sports** tracked simultaneously (primary + secondary)
- **Optional team filter** — follow a specific team or see all games
- **Full week of upcoming games** shown with scheduled tip-off times
- **Captive portal setup** — configure WiFi and sport preferences from any phone or browser, no USB required after first flash
- **Settings saved to NVS** — survives reboots and power cycles
- **Hold BOOT to re-enter setup** at any time

---

## Hardware

| Part | Notes |
|---|---|
| ESP32 CYD (Cheap Yellow Display) | ILI9341 320×240 display + XPT2046 touch, sold under various names |
| USB-C or micro-USB cable | For initial flashing only |
| 2.4 GHz WiFi network | ESP32 does not support 5 GHz |

The CYD is widely available on AliExpress and Amazon. Search for **"ESP32 2432S028"** or **"ESP32 cheap yellow display"**.

---

## Display Modes

Tap the **bottom strip** of the screen at any time to cycle through modes. The current mode is shown in orange in the top-right corner.

### FEED
One game per screen. Shows team abbreviations, full team names, scores, and game status. Tap the **right half** to go to the next game, **left half** to go to the previous one.

> *Example: SAC 97 — HOU 128 — Final*

### LIVE
Jumps directly to in-progress games with a bold two-color block layout using each team's official colors. Status bar shows the current quarter and clock in green. If no games are live, shows the next scheduled game. Tap left/right to cycle through live games.

### TODAY
Paginated list of all completed and in-progress games from today. Shows sport tag, matchup abbreviations, and final score with status. Green = live, gray/white = final. Tap left/right to page.

### UPC (Upcoming)
All unplayed games for the **next 6 days** from the current date, in a paginated list. Each game shows the sport, matchup, and full scheduled date/time (e.g. `Sat, March 1st at 7:30 PM EST`). Great for planning what to watch this week.

---

## First-Time Setup

1. Flash the firmware (see below)
2. On first boot, the ESP32 starts a WiFi access point called **`SportsCYD_Setup`**
3. Connect your phone or computer to that network
4. Open a browser to **`192.168.4.1`**
5. Fill in your WiFi credentials, select your primary sport and optional second sport, and enter a team name to follow (or leave blank for all games)
6. Tap **Save & Connect**
7. The device reboots and connects — you're done

**To change settings later:** hold the BOOT button (GPIO 0) while the device is running until it re-enters setup mode.

---

## Team Filter

In the setup portal, the team name field accepts partial names or abbreviations, case-insensitive:

- `Lakers` or `lak` or `LAL` — follows the Los Angeles Lakers
- `chiefs` — follows the Kansas City Chiefs
- Leave blank — shows **all games** for the selected sport

---

## Building & Flashing

This project uses [PlatformIO](https://platformio.org/).

```bash
# Clone or download the project
cd SportsCYD

# Build
pio run

# Flash (connect CYD via USB first)
pio run --target upload

# Monitor serial output
pio device monitor
```

All dependencies are declared in `platformio.ini` and installed automatically by PlatformIO:

| Library | Purpose |
|---|---|
| `GFX Library for Arduino` | ILI9341 display driver |
| `XPT2046_Touchscreen` | Resistive touch input |
| `ArduinoJson` | ESPN JSON parsing with filter |

---

## How It Works

### WiFi & Setup
On first boot (or when BOOT is held), the ESP32 broadcasts a soft-AP and serves a captive portal web page. Settings (SSID, password, sport selections, team filter) are saved to the ESP32's non-volatile storage (NVS via Arduino `Preferences`) so they survive power cycles.

### ESPN API
Scores are fetched from ESPN's undocumented but publicly accessible scoreboard API:
```
https://site.api.espn.com/apis/site/v2/sports/<sport>/scoreboard?dates=YYYYMMDD-YYYYMMDD
```
No API key is required. The date range covers today through 6 days ahead, giving a full week of data in a single request per sport.

### Parsing
The raw response is ~128 KB of JSON. Because the ESP32 only has ~320 KB of RAM and chunked transfer encoding prevents direct streaming, the firmware sends a raw **HTTP/1.0** request via `WiFiClientSecure`, which causes the ESPN server to respond without chunked encoding. The response then streams directly into [ArduinoJson](https://arduinojson.org/) with a field filter, so only the data actually displayed (~3–10 KB) is ever stored in RAM.

### Refresh Logic
- Games for the next 6 days are loaded on each refresh
- Refresh interval is **5 minutes** when no games are live
- Refresh interval drops to **30 seconds** automatically when any game is in progress
- Hold the BOOT button briefly (< 800 ms) to cycle modes; hold longer (> 800 ms) to force an immediate re-fetch

### NTP Time
After connecting to WiFi, the device syncs with `pool.ntp.org` to get the current date. This is used to build the `?dates=` query range so the upcoming game list always starts from today. Game dates from ESPN are compared in Eastern Time (UTC−5) so evening NBA/NFL games are correctly classified as "today" rather than "tomorrow".

---

## File Structure

```
SportsCYD/
├── src/
│   └── main.cpp          # Display modes, touch handling, fetch loop
├── include/
│   ├── ESPN.h            # HTTP/1.0 fetch, ArduinoJson parse, Game struct
│   ├── Portal.h          # Captive portal web server and NVS settings
│   └── HTTPS.h           # Simple HTTPS GET helper (utility)
└── platformio.ini
```

---

## Supported Sports

| Label | Sport |
|---|---|
| NFL | Pro Football |
| NBA | Pro Basketball |
| MLB | Baseball |
| NHL | Hockey |
| CFB | College Football |
| CBB | College Basketball (Men's) |

---

## Notes

- The ESP32 only supports **2.4 GHz** WiFi
- `setInsecure()` is used for the TLS connection — certificate validation is skipped, which is fine for a read-only public API on a local device
- The ESPN API is undocumented and unofficial — it has been stable for years but could change without notice
- `MAX_GAMES` is set to 80, which comfortably handles a full week of any sport
EXTRA NOTE: I don't watch sports and only tested all teams and the NBA. So. I don't know if everything works, or if it shows info  people who watch sports want to see. If you flash this and want to make any suggestions feel free to do so. 
---

## License

MIT — do whatever you want with it.
