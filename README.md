# VEVOR 7-in-1 Weather Station — ESP32, MQTT & Home Assistant

[![rtl_433_ESP](https://img.shields.io/badge/rtl__433__ESP-v0.7.0-blue)](README_UPSTREAM.md)

This project is a fork of [NorthernMan54/rtl_433_ESP](https://github.com/NorthernMan54/rtl_433_ESP), with a dedicated receiver for the VEVOR 7-in-1 weather station and an integration with Home Assistant over MQTT. Many thanks to NorthernMan54 and the rtl_433 contributors.

![Home Assistant weather dashboard](homeassistant/screenshots/weather-dashboard.webp)

## Features

- Receive VEVOR 7-in-1 data at 868.35 MHz using FSK modulation.
- Publish decoded messages and receiver status over MQTT.
- Wi-Fi and MQTT reconnection, including when Wi-Fi is not available at boot.
- Password-protected Arduino OTA updates over the local Wi-Fi network.
- Automatic OTA address and password configuration from a private header.
- OLED connection and MQTT transmission indicators.
- Home Assistant sensors, outlier filtering, a packet freshness watchdog, restart handling and a dashboard with dynamic colors and 48-hour history.

The upstream library is currently based on v0.7.0. See [the upstream documentation](README_UPSTREAM.md) for additional supported protocols and hardware.

## Hardware

The project was developed for the VEVOR 7-in-1 station purchased from [AliExpress](https://www.aliexpress.com/item/1005007557396913.html).

The configured and firmware-tested receiver is the LILYGO TTGO LoRa32 ESP32 V2.1 (PlatformIO board `ttgo-lora32-v21`), with a radio suitable for 868 MHz reception and a 128 × 64 I²C OLED. Check your board revision and antenna before use. Other LILYGO LoRa32 868/915 MHz variants may require changes to the board or pin settings; the included environment is for V2.1.

## Requirements

- [Git](https://git-scm.com/install/windows)
- [Visual Studio Code](https://code.visualstudio.com/) with the [PlatformIO IDE extension](https://platformio.org/platformio-ide)
- A USB **data** cable and the board's USB serial driver, if needed: [WCH CH34x/CH910x](https://www.wch.cn/downloads/CH343SER_ZIP.html) or [Silicon Labs CP210x](https://www.silabs.com/software-and-tools/usb-to-uart-bridge-vcp-drivers)
- A 2.4 GHz Wi-Fi network and an MQTT broker
- Home Assistant (optional for receiving MQTT messages; required for the supplied dashboard)

## Getting started

Clone this fork and open the receiver's project directory in PlatformIO:

```bash
git clone https://github.com/nabrog87/rtl_433_ESP.git
cd rtl_433_ESP/examples/VEVOR_Receiver
```

Copy [the example configuration](examples/VEVOR_Receiver/include/secrets.h.example) to `include/secrets.h`. On PowerShell:

```powershell
Copy-Item include/secrets.h.example include/secrets.h
```

Edit your private file:

```cpp
#define WIFI_SSID       "YOUR_WIFI_SSID"
#define WIFI_PASS       "YOUR_WIFI_PASSWORD"

#define MQTT_HOST       "192.168.1.100"  // Example MQTT broker address
#define MQTT_PORT       1883
#define MQTT_USER       "YOUR_MQTT_USERNAME"
#define MQTT_PASS       "YOUR_MQTT_PASSWORD"

#define MQTT_TOPIC_OK   "rtl_433/vevor"
#define MQTT_TOPIC_RAW  "rtl_433/vevor/raw"
#define MQTT_TOPIC_STAT "rtl_433/vevor/status"

#define OTA_HOST        "192.168.1.101"  // Example receiver address; not the broker
#define OTA_PASSWORD    "YOUR_OTA_PASSWORD"
```

Use a strong, unique OTA password. Keep `include/secrets.h` out of Git; it is ignored by the included `.gitignore`. Do not publish firmware binaries built with real credentials or raw OTA debug logs, which may contain the OTA password.

## PlatformIO environments

The [receiver configuration](examples/VEVOR_Receiver/platformio.ini) provides two environments:

| Environment | Upload method |
| --- | --- |
| `lilygo_lora32_v21new_868_fsk` | USB / serial |
| `lilygo_lora32_v21new_868_fsk_ota` | Wi-Fi / espota |

Both use the same source, an ESP32 Arduino framework and the `min_spiffs.csv` partition table. This allocates two 1.875 MiB application slots for OTA on the 4 MB ESP32 flash.

The default radio settings are:

```ini
-DRF_MODULE_FREQUENCY=868.35
-DOOK_MODULATION=false
-DRF_MODULE_INIT_STATUS=true
-DRAW_SIGNAL_DEBUG=true
-DRTL_DEBUG=1
```

I obtained the best reception at 868.35 MHz rather than 868.30 MHz on my station. Adjust the build flag slightly if reception is poor. The frequency constant in `VEVOR_Receiver.ino` is a fallback if no build flag is defined. The antenna and radio variant must support the frequency selected.

## First installation — USB

From `examples/VEVOR_Receiver`:

```powershell
pio run -e lilygo_lora32_v21new_868_fsk
pio device list
pio run -e lilygo_lora32_v21new_868_fsk -t upload
pio device monitor -b 115200
```

Specify `--upload-port COM8` (using your actual serial port) if auto-detection selects the wrong device. Close serial monitors before uploading.

The first upload must be by USB to install the OTA-capable firmware and its partition table. Changing partitions later also requires USB.

Keep the receiver close to the weather station during the first test. Check the serial log for the OTA IP address, MQTT connection and received radio messages.

## Wireless updates — OTA

Reserve the receiver's IP address in your router's DHCP settings and set `OTA_HOST` in your private header to that IP. The upload script [ota_config.py](examples/VEVOR_Receiver/ota_config.py) reads both `OTA_HOST` and `OTA_PASSWORD` from the header automatically.

```powershell
pio run -e lilygo_lora32_v21new_868_fsk_ota -t upload
```

No extra environment variables are needed. The computer and ESP32 must be reachable over the local network. Keep the receiver powered until PlatformIO reports success. Do not expose OTA ports to the Internet. If you change the OTA password, authenticate with the password currently installed on the board when uploading a firmware that sets a new one, or use USB.

## OLED status indicators

The monochrome OLED is divided into two illuminated halves with a narrow dark separator. No text or icons are needed.

| Left half (Wi-Fi) | Right half (MQTT) | Meaning |
| --- | --- | --- |
| On | On | Wi-Fi and MQTT connected |
| On | Briefly off (500 ms) | A radio message was successfully submitted to MQTT |
| On | Off | MQTT disconnected |
| Off | Off | Wi-Fi disconnected |
| Alternating | Alternating | Animation during an OTA transfer |

The display updates when the status changes. If no compatible OLED is detected, the receiver is designed to continue operating without it. The MQTT blink indicates that the local publish call succeeded, not a confirmed delivery to Home Assistant. Extended full-brightness use can cause OLED wear.

## MQTT messages

| Topic | Purpose |
| --- | --- |
| `rtl_433/vevor` | Decoded JSON measurements |
| `rtl_433/vevor/raw` | Messages classified as undecoded/raw, when enabled |
| `rtl_433/vevor/status` | Retained online/offline receiver status (MQTT Last Will) |
| `rtl_433/vevor/boot` | Retained connection/boot marker; also published on reconnect |

Use Home Assistant's MQTT listener or [MQTT Explorer](https://mqtt-explorer.com/) to inspect the decoded messages. Find the `model` and `id` of your station; the default Home Assistant configuration selects `Vevor-7in1` and uses an example station ID that you must replace.

The updated decoder in rtl_433_ESP v0.7.0 changed wind-speed and gust conversion. Check any older calibration factors in Home Assistant before reusing them.

## Home Assistant integration

The complete weather-station-only configuration is included in [homeassistant/](homeassistant/):

| File | Purpose |
| --- | --- |
| [mqtt.yaml](homeassistant/mqtt.yaml) | Raw MQTT weather measurements and receiver connectivity |
| [templates.yaml](homeassistant/templates.yaml) | Filtered readings, rain delta, packet timestamp and freshness watchdog |
| [helpers.yaml](homeassistant/helpers.yaml) | Restart-bypass helper |
| [automations.yaml](homeassistant/automations.yaml) | Enable and disable filtering bypass around a Home Assistant restart |
| [dashboard.yaml](homeassistant/dashboard.yaml) | Full Sections view with dynamic styling and charts |

Follow the [Home Assistant installation guide](homeassistant/README.md), including the station ID and HACS dependencies.

## Tips and troubleshooting

- No radio messages: check the antenna and try 868.30, 868.35 or 868.40 MHz; confirm that FSK is enabled.
- USB upload fails: use a data cable, check the serial driver and select the correct port; close any serial monitor.
- OLED dark: check Wi-Fi, MQTT and the I²C wiring for your specific board revision. Check the serial log for OLED detection.
- OTA fails: use the actual receiver IP, verify the installed OTA password, and check local routing and the firewall. The ESP32 must be able to connect back to the computer during upload.
- For raw frame investigation, try `-DPUBLISH_UNPARSED=true` when supported by the library; use the local serial monitor for diagnostics.
- Before a hard-to-reach installation, test cold boot, broker and Wi-Fi outages, OTA recovery, and fresh measurements in Home Assistant.

## Acknowledgements

Thanks to [NorthernMan54](https://github.com/NorthernMan54/rtl_433_ESP), the [rtl_433 project](https://github.com/merbanan/rtl_433), and the open-source Home Assistant and frontend card contributors.

- [This fork](https://github.com/nabrog87/rtl_433_ESP)
- [Upstream library documentation](README_UPSTREAM.md)
