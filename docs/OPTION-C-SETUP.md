# Option C Setup Guide: WiFi Display + DerbyNet

This fork supports three display/integration options:

| Option | How | Best for |
|--------|-----|----------|
| A | OLED only, no laptop | Standalone use |
| B | USB serial → GPRM software | Windows + GrandPrix Race Manager |
| **C** | **USB serial → DerbyNet + WiFi → phones** | **Girl Scout events — free software, any phone** |

This guide covers **Option C**.

---

## Architecture

```
                      ┌─────────────────────────────────────┐
                      │           ESP32 Timer               │
                      │                                     │
  Start gate ────────▶│ GPIO 2                              │
  Lane sensors ──────▶│ GPIO 33/32/39/36                    │
  OLED screen ◀───────│ GPIO 21/22 (I2C)                    │
                      │                                     │
                      │  WiFi AP: GirlScoutDerby ──────────▶│── phones/tablets
                      │  (192.168.4.1)                      │   see live results
                      └──────────┬──────────────────────────┘
                                 │ USB (9600 baud)
                                 ▼
                      ┌─────────────────────┐
                      │  Laptop / DerbyNet  │
                      │  derby-timer.jar    │
                      │  auto-detects as    │
                      │  "MiscJunk PDT"     │
                      └─────────────────────┘
```

---

## Quick Start

### 1. Flash the firmware

1. Install [VS Code](https://code.visualstudio.com) and the [PlatformIO extension](https://platformio.org/install/ide?install=vscode).
2. Open this project folder in VS Code.
3. Edit `platformio.ini` — uncomment `upload_port` and set it to your serial port:
   - Windows: `COM3` (check Device Manager)
   - Linux: `/dev/ttyUSB0` or `/dev/ttyACM0`
   - Mac: `/dev/cu.usbserial-*`
4. Click **PlatformIO: Upload** (→ arrow in bottom toolbar).
5. The OLED should show **"Booted…"** then **"Detected N Lanes"** then the WiFi SSID.

### 2. Configure WiFi and protocol (optional)

Edit the top of `src/main.cpp`:

```cpp
#define WIFI_ENABLED    true           // false = disable WiFi entirely
#define WIFI_AP_SSID    "GirlScoutDerby"
#define WIFI_AP_PASS    "raceday2026"
#define WIFI_AP_CHANNEL 6
#define WIFI_MAX_CLIENTS 8

#define DERBYNET_MODE   true           // false = use GPRM protocol instead
```

Re-flash after any change.

### 3. Test WiFi

1. On a phone, connect to WiFi: **GirlScoutDerby** / password: **raceday2026**
2. Browse to **http://192.168.4.1**
3. You should see the dark-themed race results page showing "Waiting for race…"
4. Trigger a test race (open and close the gate) — results appear automatically.

### 4. Set up DerbyNet (laptop)

See [DerbyNet Setup](#derbynet-setup) below.

---

## Configuration Reference

| Define | Default | Description |
|--------|---------|-------------|
| `WIFI_ENABLED` | `true` | Compile in WiFi support |
| `WIFI_AP_SSID` | `"GirlScoutDerby"` | Access point network name |
| `WIFI_AP_PASS` | `"raceday2026"` | Access point password |
| `WIFI_AP_CHANNEL` | `6` | WiFi channel (1–13) |
| `WIFI_MAX_CLIENTS` | `8` | Max simultaneous connections |
| `DERBYNET_MODE` | `true` | Use DerbyNet PDT protocol; false = GPRM |
| `SENSOR_THRESHOLD` | `3500` | ADC value below which lane is triggered |
| `MAX_RACE_TIME_IN_SECONDS` | `9.9999` | Auto-abort if race exceeds this |

---

## WiFi Display Features

### Web Interface (http://192.168.4.1)

- Dark theme, works on any phone browser
- Status banner: **Waiting** (gray) → **RACING!** (pulsing red) → **FINISHED** (green)
- 4 lanes sorted by finish time with place medals (#1 gold, #2 silver, #3 bronze)
- Times shown in monospace to 4 decimal places
- Auto-polls every 1.5 seconds — no app install needed

### JSON API Endpoints

**GET /api/results** — lane results array:
```json
[
  {"lane": 1, "place": 1, "time": 3.1247, "status": "finished"},
  {"lane": 3, "place": 2, "time": 3.2891, "status": "finished"},
  {"lane": 2, "place": 3, "time": 3.4102, "status": "finished"},
  {"lane": 4, "place": 4, "time": 9.9999, "status": "tooslow"}
]
```

**GET /api/status** — race state:
```json
{"status": "done", "heat": 5, "updatedMs": 42371}
```

`status` values: `idle` | `racing` | `done`

---

## DerbyNet Setup

[DerbyNet](https://jeffpiazza.github.io/derbynet/) is free, open-source derby management software that runs on any platform with Java.

### Install

1. Download the latest `derby-timer.jar` from the [DerbyNet releases page](https://github.com/jeffpiazza/derbynet/releases).
2. Java 11+ required — install [Adoptium](https://adoptium.net) if needed.
3. Run: `java -jar derby-timer.jar`

### Connect the timer

1. Plug the ESP32 into the laptop via USB.
2. In `derby-timer.jar`, click **Connect** → **Scan for timer**.
3. It will detect the ESP32 as **"MiscJunk PDT"** (this is correct — the PDT protocol is what we implement).
4. Select it and click **Connect**.
5. The status should show **Gate: Closed** if the start gate is down.

### Serial port settings

The timer communicates at **9600 baud, 8N1** (no hardware flow control). DerbyNet sets this automatically.

---

## Serial Protocol Reference

### DerbyNet / MiscJunk PDT Mode (`DERBYNET_MODE true`)

| Direction | Byte | Meaning |
|-----------|------|---------|
| ← Timer | `K` | Timer ready (sent after reset command) |
| ← Timer | `O` | Gate opened / race started |
| ← Timer | `B` | Heat started |
| ← Timer | `1=3.1247` | Lane result (lane`=`time) |
| → Software | `R` | Reset timer |
| → Software | `G` | Check gate status |
| → Software | `F` | Force data send |

Gate closed is indicated by **silence** in PDT protocol — no response to `G` when gate is closed.

### GPRM Mode (`DERBYNET_MODE false`)

| Direction | Message | Meaning |
|-----------|---------|---------|
| ← Timer | `READY` | Timer ready |
| ← Timer | `GATE OPEN` | Gate opened |
| ← Timer | `GATE CLOSED` | Gate is closed (response to `G`) |
| ← Timer | `RACING` | Heat started |
| ← Timer | `1 3.1247` | Lane result (lane`space`time) |

---

## Troubleshooting

### WiFi network not appearing

- Wait 10–15 seconds after power-on (WiFi starts after lane detection + 2s display)
- Check OLED — it should show the SSID and IP address briefly after boot
- Verify `WIFI_ENABLED true` in the code
- Try a different WiFi channel if there's interference (change `WIFI_AP_CHANNEL`)

### DerbyNet not detecting the timer

- Ensure `DERBYNET_MODE true` in the code (re-flash if changed)
- In `derby-timer.jar`, try **Manual connect** and select the correct COM port
- Confirm baud rate is 9600
- Open Arduino Serial Monitor at 9600 baud — you should see boot messages

### Sensor not triggering

- Adjust `SENSOR_THRESHOLD` — lower = less sensitive (try 3000 or 2500)
- In sensor diagnostic mode (button press to mode 2), watch raw ADC values
- Ensure the IR LED overhead is on and aligned with the phototransistor below the track
- Values: ~4095 = lit (no car), <threshold = car blocking sensor

### OLED not showing anything

- Check I2C wiring: SDA → GPIO 21, SCL → GPIO 22
- I2C address: the SSD1306 should be at `0x3C` (default in library)

---

## Race Day Checklist

- [ ] Charge/power the ESP32 (USB power bank works well)
- [ ] Flash firmware with correct port set in `platformio.ini`
- [ ] Confirm all lane sensors detect: boot OLED shows "Detected N Lanes"
- [ ] Test WiFi: phone connects to GirlScoutDerby and sees results page
- [ ] Test gate: open/close gate manually, confirm OLED and web page update
- [ ] (DerbyNet) Confirm laptop sees timer as "MiscJunk PDT"
- [ ] (DerbyNet) Do a test heat and verify times appear in both DerbyNet and web page
- [ ] Share WiFi password with parents/spectators at start of event
