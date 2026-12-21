# Home Assistant — VEVOR 7-in-1

![Weather dashboard](screenshots/weather-dashboard.webp)

The files in this directory contain only the weather station integration, not the rest of the author's Home Assistant configuration. They are intended as an example for one station and one receiver.

## 1. Prerequisites

- A working MQTT broker and the [MQTT integration](https://www.home-assistant.io/integrations/mqtt/) in Home Assistant.
- The VEVOR receiver publishing decoded measurements to `rtl_433/vevor` and availability to `rtl_433/vevor/status`. See the [firmware guide](../README.md).
- Home Assistant's Sun integration (`sun.sun`) for the light and UV filters. Set the correct home location locally.
- Recorder history (at least 48 hours) for the weather charts.

Listen to `rtl_433/vevor` and identify your station's actual `id` in its JSON payload. These files use **1234 only as an example**. Replace all occurrences of `1234` in both `mqtt.yaml` and `templates.yaml` with that ID before installing. The model is expected to be `Vevor-7in1`. If you change the MQTT topic in the firmware, also update it in both YAML files.

## 2. Install the backend configuration

Copy `mqtt.yaml`, `templates.yaml`, `helpers.yaml` and `automations.yaml` into a directory named `vevor` under the Home Assistant configuration directory (usually `/config`).

For a fresh YAML setup, these are the relevant entries in `configuration.yaml`:

```yaml
mqtt: !include vevor/mqtt.yaml
template: !include vevor/templates.yaml
input_boolean: !include vevor/helpers.yaml
automation: !include vevor/automations.yaml
```

**Do not replace an existing configuration or add a duplicate integration key.** If you already have files for these integrations:

- Merge the `sensor:` and `binary_sensor:` entries from this MQTT file into your existing MQTT configuration. If it uses a list of blocks (for example `- sensor:`), adapt to that layout rather than inserting the mapping unchanged.
- Append the VEVOR template blocks to your existing template list.
- Add the two automation entries to your existing `automations.yaml` (or create them individually in the UI). Do not remove any unrelated automations.
- Add `vevor_restart_bypass` to your existing `input_boolean:` section, or create a Toggle helper with entity ID `input_boolean.vevor_restart_bypass`.
- If upgrading an earlier copy of this configuration, remove the old duplicate MQTT definitions of `Vevor Station MQTT` and `Vevor Last Update`. The latter is a timestamp sensor, not a binary sensor. The MQTT-connected receiver now uses `binary_sensor.vevor_receiver_mqtt`; packet freshness is represented by `binary_sensor.vevor_station_mqtt` from the template integration. Keep existing unique IDs where applicable so that historical data and entity identities are preserved.

Back up your Home Assistant configuration, check it under Developer Tools → YAML (or using your installation's configuration-check command), and restart Home Assistant.

See [Splitting the configuration](https://www.home-assistant.io/docs/configuration/splitting_configuration/) and the [Template integration](https://www.home-assistant.io/integrations/template/) for alternative configuration layouts.

## 3. What the templates do

- **Last update / freshness watchdog:** updates the timestamp only for the selected VEVOR model and ID; the station is considered stale after 180 seconds without a matching packet. Receiver MQTT connectivity and station packet freshness are independent.
- **Wind average and gust:** validate both readings together; exclude impossible pairs (average above gust) and require repeated similar readings for large changes.
- **Temperature, humidity and RF RSSI:** retain the last accepted reading when a sudden implausible jump is detected. Similar candidate readings can confirm a new value.
- **Direction:** validates the 0–360° range.
- **Light and UV:** validate the range and apply the existing solar-elevation/night constraints. Values are set to zero at night (solar elevation below −6°); this is a filtering assumption, not a direct measurement of artificial light.
- **Rain:** validates cumulative rainfall and derives a positive delta from consecutive accepted values. The delta resets periodically for the rain-event chart; it is not a daily total. Counter resets are handled conservatively.
- **Restart bypass:** one automation enables the helper when Home Assistant starts. The other disables it shortly after the first matching packet timestamp changes, even if temperature has not changed. The bypass relaxes jump confirmation but does not disable all validity checks.

The provided thresholds are the original station-specific filtering choices. They are heuristics, not certified meteorological accuracy limits; review them for your hardware and local conditions. In particular, large genuine changes may initially be held back. The raw `battery_ok` flag is exposed as 100%/0% solely as a healthy/low indicator, not a measured battery state of charge. RSSI is the received RF signal strength, not the ESP32's Wi-Fi RSSI.

## 4. Install the dashboard

Install these frontend components through [HACS](https://www.hacs.xyz/):

- [Mushroom](https://github.com/piitaya/lovelace-mushroom)
- [ApexCharts Card](https://github.com/RomRider/apexcharts-card)
- [Wind Rose Card](https://github.com/aukedejong/lovelace-windrose-card)
- [Layout Card](https://github.com/thomasloven/lovelace-layout-card)
- [card-mod](https://github.com/thomasloven/lovelace-card-mod)

Refresh the browser and verify that the custom card resources are loaded. The dashboard file is a **single Sections view**, not a complete dashboard YAML configuration. Create a new view and paste the contents into its YAML configuration editor. Alternatively, in the dashboard raw configuration editor insert it as an indented item under `views:`; do not overwrite existing views.

The supplied view contains nine weather/status cards, a wind rose with Beaufort colors and 48-hour graphs for temperature, humidity, rainfall, UV, light, average wind and gusts. Card styles react to the measured values. Charts will populate as Recorder gathers history.

The view expects entity IDs such as `sensor.vevor_temperature_filtered`, `sensor.vevor_wind_avg_filtered`, `sensor.vevor_wind_direction_filtered`, `sensor.vevor_last_update` and `binary_sensor.vevor_station_mqtt`. If Home Assistant assigns a suffix because a name is already in use, reconcile the entity IDs and all references before using the view.

## 5. Verify the installation

1. Confirm the receiver status and matching station packets in the MQTT integration.
2. Check raw and filtered sensor states in Developer Tools → States.
3. Restart Home Assistant: verify the bypass helper turns on and turns off after the next matching packet (with a short delay).
4. Confirm the dashboard updates and the packet freshness watchdog goes stale when packets stop for approximately three minutes.
5. Verify wind direction, rain delta and chart history against your station display.

The YAML was extracted from the author's configuration and prepared for sharing. Review and test it on your Home Assistant version before use.
