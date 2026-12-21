# ESP8266 Water Heater Controller

An ESP8266 (NodeMCU) project that monitors a water heater with a PZEM-004T v3 energy meter and switches it with a relay. It creates its own Wi-Fi network and serves a phone-friendly dashboard. No internet is needed.

> **Warning:** this project switches mains voltage. Wiring must be done by a qualified person. Software is not a substitute for a hardware thermostat with a thermal cut-out and a correctly rated breaker.

## Features
- Live voltage, current, power and energy
- Heater on/off from the web page
- Daily on/off timer, saved to flash (survives power loss)
- Time synced from the phone (no RTC), timer waits until the clock is set
- Safety: over-current, over-voltage, under-voltage, sensor-loss cutoff, stuck-relay detection, manual auto-off (4 h), max run time (12 h)
- Optional web login
- Wi-Fi updates (Arduino IDE port `heater`, or browser page `/ota`)
- Optional 16x2 I2C LCD (`USE_LCD`)

## Hardware
| Part | Connection |
|---|---|
| PZEM-004T v3 TX | D6 |
| PZEM-004T v3 RX | D5 |
| Relay IN (active LOW) | D1 |
| I2C LCD SDA (optional) | D2 |
| I2C LCD SCL (optional) | D7 |

## Software setup
1. Install Arduino IDE and the **ESP8266** board package.
2. Install libraries: `PZEM004Tv30` and (only if using the LCD) `LiquidCrystal I2C` by Frank de Brabander.
3. Open `heater_controller/heater_controller.ino`.
4. Set **Flash Size** to `4MB (FS:2MB OTA:~1019KB)`.
5. Change the settings at the top of the file: `password`, `OTA_PASSWORD`, `MAX_CURRENT_A`.
6. Upload over USB the first time.

## Use
1. Connect your phone to Wi-Fi `PZEM_Monitor`.
2. Open `http://192.168.4.1`.
3. The clock syncs from the phone. Set the timer and use the heater switch.

## Updating over Wi-Fi
- **Arduino IDE:** join the heater Wi-Fi, then pick the network port `heater`.
- **Browser:** open `http://192.168.4.1/ota` (user `admin`, password = `OTA_PASSWORD`) and upload a compiled `.bin`.

The heater is switched off before an update starts.

## Files
- `heater_controller/` main firmware
- `lcd_i2c_test/` small test sketch for the I2C LCD
- `docs/preview.html` dashboard preview with simulated data

## Status
Not fully tested on hardware. Use at your own risk.
