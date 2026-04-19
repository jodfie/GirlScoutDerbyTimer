# Wiring Reference

Hardware target: **ESP32 WeMos LOLIN D32** (ESP-WROOM-32)

Pinout reference: https://www.mischianti.org/2021/07/30/esp32-wemos-lolin32-lite-high-resolution-pinout-and-specs/

---

## Pin Assignments

| Function | GPIO | Notes |
|----------|------|-------|
| Lane 1 sensor | 33 | Analog input, 12-bit ADC |
| Lane 2 sensor | 32 | Analog input, 12-bit ADC |
| Lane 3 sensor | 39 | Analog input (input-only pin) |
| Lane 4 sensor | 36 | Analog input (input-only pin) |
| Start gate switch | 2 | Digital input, internal pullup, connect to GND when gate closes |
| Racing status LED | 17 | PWM output, cathode to GND |
| Gate status LED | 16 | PWM output, cathode to GND |
| Mode button | 12 | Digital input, internal pullup, connect to GND when pressed |
| Extra button (future) | 14 | Digital input, internal pullup, connect to GND when pressed |
| OLED SDA | 21 | I2C data (SSD1306) |
| OLED SCL | 22 | I2C clock (SSD1306) |

> **Note:** GPIO 34, 35, 25, 26 are defined for lanes 5–8 in the code array but are not wired or tested in this 4-lane build.

---

## Sensor Circuit

Each lane uses a light-break sensor: an IR LED shines down through a hole in the track; a phototransistor below reads the light level.

```
  Track surface
  ─────────────────────────────
         │   (hole)   │
         ▼            │
    [IR LED]          │      ← mounted overhead, facing down
         │            │
  ───────┴────────────┴───────
         │
    [Phototransistor] ← mounted below track, facing up
         │
         ├──── to GPIO pin (lane input)
         │
        [10kΩ] pullup to 3.3V
         │
        GND
```

### Sensing logic

| Condition | ADC reading | Lane status |
|-----------|-------------|-------------|
| LED shining, no car | ~4095 (max) | Lane open / racing |
| Car breaks beam | < 3500 (threshold) | Lane finished |

The threshold `SENSOR_THRESHOLD 3500` can be adjusted in `src/main.cpp`. Lower values = less sensitive (car must block more light). Check actual values using the OLED sensor diagnostic mode (button press to mode 2).

---

## Gate Switch

The start gate uses a normally-open momentary switch (or a micro-switch mounted on the gate hinge/drop pin):

```
GPIO 2 ──┬── [Internal pullup to 3.3V]
          │
         [SW] (gate switch — opens when gate drops)
          │
         GND
```

- **Gate closed / ready:** switch closes → GPIO 2 reads LOW → `ReadyToRelease`
- **Gate open / race started:** switch opens → GPIO 2 reads HIGH → `Released`

The Girl Scout track uses a **drop gate with metal spikes** at the bottom. Mount the switch so it reads LOW (closed) when the gate is upright and held, and HIGH (open) the moment it drops.

---

## Indicator LEDs

```
3.3V ──[220Ω]──[LED anode]──[LED cathode]── GPIO (PWM)
```

Both LEDs are driven by PWM channels for dimming:

| LED | GPIO | Channel | Meaning |
|-----|------|---------|---------|
| Gate status | 16 | 0 | On (dim) = gate is closed and ready |
| Racing | 17 | 1 | On (dim) = race in progress |

---

## OLED Screen

128×32 SSD1306 monochrome I2C display. I2C address: **0x3C** (default).

```
OLED VCC  → 3.3V
OLED GND  → GND
OLED SDA  → GPIO 21
OLED SCL  → GPIO 22
```

---

## Parts List

| Part | Source | Approx. cost |
|------|--------|-------------|
| ESP32 WeMos LOLIN D32 | AliExpress | $4–6 |
| 128×32 SSD1306 OLED | AliExpress | $2–3 |
| IR light-break sensors (set of 4+) | eBay / AliExpress (NewBold-compatible) | $10–20 |
| 10kΩ resistors (×4) | Any supplier | $1 |
| 220Ω resistors (×2) | Any supplier | $1 |
| Small LEDs (×2) | Any supplier | $1 |
| Gate micro-switch | Hardware store | $2–3 |
| Tactile push buttons (×2) | AliExpress | $1–2 |
| USB cable + power bank | Any | $10–15 |
| 3D printed enclosure | Print yourself (Fusion 360 file in docs/3D/) | ~$2–5 filament |

**Estimated total: $34–57** (less if you have components on hand)

---

## Girl Scout Track Notes

The track used for this build has these characteristics:

- **Raised center grooves** — cars ride in channels, sensors must be centered on each lane groove
- **Drop gate with metal spikes** — gravity-released; install gate switch on the pivot or top latch
- **4-lane configuration** — lanes 1–4 wired to GPIO 33, 32, 39, 36

Sensor mounting tips:
- Drill small holes through the track surface above each groove
- Recess the IR LEDs flush with the track surface (cars should clear them)
- Mount phototransistors in a channel underneath, one per lane, centered on the holes
- Test alignment using the raw sensor readout screen mode before race day
