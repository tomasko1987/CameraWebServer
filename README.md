> [!WARNING]
> ## Základ tohoto kódu pochádza z Arduino IDE Examples
> Otvor Arduino IDE → **File → Examples → ESP32 → Camera → CameraWebServer**
> Tento projekt je rozšírená verzia toho príkladu. Ak chceš začať od nuly, použi pôvodný príklad z Arduino IDE.

---

# CameraWebServer — ESP32-CAM Firmware

Upravený firmware pre ESP32-CAM kameru. Základ je oficiálny príklad od Espressif,
rozšírený o logovací systém, automatický WiFi reconnect, watchdog timer, MQTT integráciu
a stabilizačné opravy.

## Čo bolo doplnené oproti BASE verzii

| Oblasť | BASE verzia | Táto verzia |
|--------|-------------|-------------|
| Logovací systém | Len Serial.print() | SD karta + MQTT + RAM buffer + Web UI |
| WiFi reconnect | Žiadny | Automatický reconnect |
| Statická IP | Dynamická (DHCP) | Pevná IP 192.168.50.96 |
| Watchdog timer | Žiadny | 30s timeout |
| Preventívny reštart | Žiadny | Každých 24 hodín |
| Diagnostika | Žiadna | Každých 5 minút (heap, RSSI, uptime) |
| MQTT | Žiadne | Logy, status, alerts |
| Web /logs | Neexistuje | HTML + JSON rozhranie |
| loop() | `delay(10000)` — nič | Plná logika monitorovania |

---

## Nové súbory

### logger.h + logger.cpp
Kompletný logovací systém. Každý záznam ide súčasne do 4 kanálov:

| Kanál | Kde | Použitie |
|-------|-----|----------|
| Serial | USB port | Ladenie cez Arduino IDE |
| RAM buffer | 50 záznamov v pamäti | Web rozhranie `/logs` |
| SD karta | `/logs/day_XXXX.log` | Trvalé uloženie |
| MQTT | Broker 192.168.50.67 | Real-time monitoring |

**Log úrovne:** `DEBUG` / `INFO` / `WARNING` / `ERROR`

**MQTT topics:**
- `esp32cam/logs` — všetky logy
- `esp32cam/status` — JSON status každých 5 minút
- `esp32cam/alerts` — len WARNING a ERROR

**Web rozhranie:**
```
http://192.168.50.96/logs            → HTML stránka (auto-refresh 10s)
http://192.168.50.96/logs?format=json → JSON API
```

---

## Zmeny v CameraWebServer.ino

- **Statická IP** `192.168.50.96` — kamera má vždy rovnakú adresu
- **Watchdog timer** — reštartuje ESP32 ak loop() zamrzne na viac ako 30s
- **reconnectWiFi()** — automatický reconnect pri výpadku WiFi, po obnovení sa reconnectne aj MQTT
- **Preventívny reštart** každých 24 hodín — rieši dlhodobé úniky pamäte
- **Diagnostika** každých 5 minút — loguje uptime, voľnú pamäť (heap), silu WiFi signálu (RSSI)

---

## Zmeny 2026-05-22 — opravy nestability streamu

Analýzou logov bolo zistené 36 výpadkov za deň (najdlhší 56 minút). Opravené 4 chyby v `app_httpd.cpp`:

| # | Zmena | Efekt |
|---|-------|-------|
| 1 | `esp_task_wdt_reset()` v stream handleri | Eliminácia reštartov ESP32 počas streamovania |
| 2 | `break` pri zlyhaní JPEG konverzie | Stabilnejší heap, menej reštartov |
| 3 | HTTP timeouty 10s + `lru_purge_enable` | Rýchlejší reconnect po nečistom odpojení |
| 4 | WiFi reconnect delay z 11s na 2.2s | Kratšie výpadky streamu |

---

## Konfigurácia (board_config.h, logger.h)

Pred nahratím uprav:
- `ssid` a `password` v `CameraWebServer.ino`
- `local_IP` ak chceš inú IP ako `192.168.50.96`
- `MQTT_SERVER`, `MQTT_USER`, `MQTT_PASSWORD` v `logger.h`
