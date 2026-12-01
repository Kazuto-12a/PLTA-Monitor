# PLTA ESP32 DevKit V1 Monitoring

ESP32 DevKit V1 firmware and web dashboard for monitoring a DB-268 hydroelectric generator with an INA219 current/voltage sensor.

The included `PLTA_ESP32S3_OLED_INA219_Code_Spec.md` describes the earlier
ESP32-S3/OLED design. The current firmware and wiring below target the classic
ESP32 DevKit V1 with a 16x2 I2C LCD.

## Features

- Generator voltage, current, and power monitoring
- 16x2 I2C character LCD
- ESP32 Wi-Fi access point
- Responsive dark web dashboard
- Live voltage, current, and power chart
- Session statistics and estimated energy
- CSV measurement export
- PNG chart export
- INA219 zero-calibration controls
- Onboard status LED alarm
- ESP32 restart control
- Free heap, Wi-Fi client, and firmware status
- 10-minute reliability test with 2-minute interval records
- Single CSV export for the reliability test
- Three-point INA219 calibration comparison card
- CSV export for multimeter calibration results
- Combined dashboard, reliability, and calibration report CSV
- Gzip-compressed embedded web assets

## Repository Structure

```text
ESP32S3Monitoring/
  HO_Tugas_Rancang_PLTA.md
  PLTA_ESP32S3_OLED_INA219_Code_Spec.md
  PLTA_Monitor/
    PLTA_Monitor.ino
    lcd_display.h
    webpage.h
    style.h
    app.h
    web_assets_gz.h
    preview/
      gen-gzip.js
      server.js
```

## Hardware

- ESP32 DevKit V1 (classic ESP32, not ESP32-S3)
- DB-268 micro-hydro DC generator
- INA219 GY-219 current sensor
- 16x2 LCD with I2C backpack
- DC-DC Step-Up converter
- Independent regulated power supply for the ESP32

## Default Pins and I2C Wiring

The LCD backpack and INA219 share the ESP32's I2C bus:

| Connection | ESP32 DevKit V1 |
|---|---:|
| LCD SDA and INA219 SDA | GPIO21 |
| LCD SCL and INA219 SCL | GPIO22 |
| Status LED | GPIO2 (common onboard LED) |

The firmware scans common PCF8574 LCD backpack addresses (0x20-0x27 and
0x38-0x3F) and INA219 address 0x40 at startup. The LCD layout assumes a 16x2
module. Confirm the exact board pinout; onboard LED wiring can vary by board.

## Required Arduino Libraries

- LiquidCrystal I2C (Frank de Brabander-compatible `init()` API)
- Adafruit INA219
- ESPAsyncWebServer
- ArduinoJson

The firmware also uses the ESP32 Arduino libraries for Wi-Fi, mDNS, I2C, FFat, and the Arduino framework.

## Build and Upload

1. Open `ESP32S3Monitoring/PLTA_Monitor/PLTA_Monitor.ino` in Arduino IDE.
2. Select an ESP32 Dev Module board target and the correct USB port.
3. Install the required libraries.
4. Change `WIFI_AP_SSID` and `WIFI_AP_PASSWORD` near the top of the sketch.
5. Upload the firmware.

Default access point:

- SSID: `PLTA-Monitor`
- Dashboard: `http://192.168.4.1/`
- mDNS: `http://plta-monitor.local/`

Change `WIFI_AP_PASSWORD` before deployment. The checked-in placeholder is not a secure credential.

## Dashboard Preview

```powershell
cd ESP32S3Monitoring/PLTA_Monitor
node preview/server.js
```

Open `http://localhost:3000`. The preview uses simulated measurement endpoints.

## Web Assets

Readable HTML, CSS, and JavaScript are stored in `webpage.h`, `style.h`, and `app.h`.

After editing an asset, regenerate compressed firmware assets:

```powershell
cd ESP32S3Monitoring/PLTA_Monitor
node preview/gen-gzip.js
```

The generated `web_assets_gz.h` file is embedded in the Arduino firmware.

## API Routes

- `GET /api/data` - latest measurements and device data
- `GET /api/status` - hardware, network, firmware, and calibration status
- `POST /api/calibrate` - recalculate INA219 zero offsets
- `POST /api/restart` - restart the ESP32

## Alarm Thresholds

Defaults in `PLTA_Monitor.ino`:

- Low voltage: 1.5 V
- High current: 1000 mA
- Low power: 50 mW

The GPIO2 status LED is on when an alarm threshold is reached or the INA219
reading is unavailable/invalid. It is off when readings are within thresholds.
Some DevKit V1 variants use different onboard LED wiring.

## Electrical Safety

- Never connect the DB-268 generator positive output directly to an ESP32 power pin or GPIO.
- Power the ESP32 independently.
- Verify the actual generator open-circuit voltage before connection.
- Confirm the INA219 shunt resistor and calibration range.
- Use a shared ground for the INA219 measurement circuit and ESP32.
- Shared ground is not galvanic isolation.
- Check the LCD backpack's I2C pull-up voltage. ESP32 GPIOs are not 5 V tolerant;
  common 5 V LCD backpacks should be powered at 5 V through a bidirectional I2C
  level shifter. Put the ESP32 and INA219 on the 3.3 V side, the LCD backpack
  on the 5 V side, and connect the grounds together. Do not connect a 5 V I2C
  pull-up directly to an ESP32 pin. Power the backpack at 3.3 V only if its
  specification supports 3.3 V operation.
- Do not use an SS34 diode as an overvoltage regulator.

## Project Scope

This repository contains the firmware, compressed dashboard assets, preview tooling, specification, and the PLTA practicum handout.

Physical measurements and the 10-minute reliability test require hardware testing and should be documented separately.
