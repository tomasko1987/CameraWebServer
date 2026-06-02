> [!WARNING]
> ## Základ tohoto kódu pochádza z Arduino IDE Examples
> Otvor Arduino IDE → **File → Examples → ESP32 → Camera → CameraWebServer**
> Tento projekt je rozšírená verzia toho príkladu. Ak chceš začať od nuly, použi pôvodný príklad z Arduino IDE.

---

# CameraWebServer — ESP32-CAM Firmware

Upravený firmware pre ESP32-CAM kameru. Základ je oficiálny príklad od Espressif,
rozšírený o logovací systém, automatický WiFi reconnect, watchdog timer, MQTT integráciu
a stabilizačné opravy.

📄 **Podrobná dokumentácia: [Document.html](Document.html)**

---

## Differences — BASE vs. upravená verzia

BASE verzia je oficiálny príklad od Espressif — minimálny funkčný firmware bez akéhokoľvek monitorovania, logovania alebo stability mechanizmov.

| Oblasť | BASE verzia | Táto verzia |
|--------|-------------|-------------|
| Logovací systém | Len Serial.print() | SD karta + MQTT + RAM buffer + Web UI |
| WiFi reconnect | Žiadny — po výpadku nefunguje | Automatický reconnect s backoff |
| Statická IP | Dynamická (DHCP) | Pevná IP 192.168.50.96 |
| Watchdog timer | Žiadny | 30s timeout s kŕmením v loop() |
| Preventívny reštart | Žiadny | Každých 24 hodín |
| Diagnostika | Žiadna | Každých 5 minút (heap, RSSI, uptime) |
| MQTT | Žiadne | Plná integrácia (logy, status, alerts) |
| Web endpoint /logs | Neexistuje | HTML + JSON rozhranie pre logy |
| loop() | `delay(10000)` — nič nerobí | Plná logika monitorovania |

---

## 1. CameraWebServer.ino — kompletný prepis

**BASE verzia obsahovala:**
```cpp
// setup() — len základné veci
WiFi.begin(ssid, password);
while (WiFi.status() != WL_CONNECTED) { delay(500); }
startCameraServer();

// loop() — nič nerobí
void loop() {
  delay(10000);
}
```
Po štarte sa WiFi pripojilo raz. Ak spojenie vypadlo, kamera prestala fungovať navždy až do manuálneho reštartu. Žiadne logovanie, žiadne monitorovanie, žiadna diagnostika.

### a) Nové knižnice
```cpp
#include "esp_task_wdt.h"  // Watchdog timer
#include "logger.h"        // Vlastný logovací systém
```

### b) Statická IP adresa
```cpp
WiFi.softAPdisconnect(true);
WiFi.disconnect(true, true);
WiFi.mode(WIFI_STA);
IPAddress local_IP(192, 168, 50, 96);
IPAddress gateway(192, 168, 50, 1);
IPAddress subnet(255, 255, 255, 0);
WiFi.config(local_IP, gateway, subnet);
```
**Funkcionalita:** Kamera má vždy tú istú IP `192.168.50.96`. GUIVideoProcessing.Web má URL napevno v konfigurácii — ak by sa IP zmenila (DHCP), stream by prestal fungovať. `softAPdisconnect` a `disconnect` pred pripojením zabraňujú konfliktom so starými nastaveniami uloženými v pamäti ESP32.

### c) Watchdog timer
```cpp
esp_task_wdt_config_t wdt_config = {
  .timeout_ms = 30 * 1000,
  .idle_core_mask = (1 << portNUM_PROCESSORS) - 1,
  .trigger_panic = true
};
esp_task_wdt_init(&wdt_config);
esp_task_wdt_add(NULL);
```
**Funkcionalita:** Ak `loop()` zamrzne (deadlock, nekonečné čakanie), watchdog po 30 sekundách automaticky reštartuje ESP32.

### d) Nový loop() — plná logika monitorovania
```cpp
void loop() {
  esp_task_wdt_reset();        // kŕmenie watchdogu

  mqttLoop();                  // udržiavanie MQTT spojenia

  // Preventívny reštart každých 24 hodín
  if (currentTime - deviceStartTime > RESTART_INTERVAL_MS)
    ESP.restart();

  // Kontrola WiFi každých 10 sekúnd
  if (WiFi.status() != WL_CONNECTED)
    if (!reconnectWiFi()) ESP.restart();

  // Diagnostika každých 5 minút
  logInfof("STATUS: Uptime=%lu min, Heap=%d B, RSSI=%d dBm",
           uptimeMin, freeHeap, rssi);
  mqttPublishStatus(uptimeMin, freeHeap, rssi, reconnectCount);

  delay(1000);
}
```
**Funkcionalita:** Loop každú sekundu kontroluje stav systému, kŕmi watchdog, udržiava MQTT a zbiera diagnostické dáta.

### e) Funkcia reconnectWiFi()
```cpp
bool reconnectWiFi() {
  WiFi.disconnect(true);
  delay(200);
  WiFi.begin(ssid, password);
  // max 20 pokusov × 100ms = 2 sekundy
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(100);
    esp_task_wdt_reset();
    attempts++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    mqttConnect();   // obnov MQTT
    return true;
  }
  return false;
}
```
**Funkcionalita:** Automatický reconnect pri výpadku WiFi. Po obnovení WiFi sa automaticky obnoví aj MQTT. Ak reconnect zlyhá, ESP32 sa reštartuje — čistý stav je lepší ako nefunkčný.

---

## 2. logger.h + logger.cpp — nové súbory

Tieto dva súbory neexistujú v BASE verzii. Ide o kompletný logovací systém.

### 4 kanály logovania

| Kanál | Kde | Použitie |
|-------|-----|----------|
| Serial | USB port | Ladenie cez Arduino IDE |
| RAM buffer | Kruhový buffer 50 záznamov | Web rozhranie `/logs` |
| SD karta | `/logs/day_XXXX.log` | Trvalé uloženie |
| MQTT | Broker 192.168.50.67 | Real-time monitoring |

### Log úrovne

| Úroveň | Funkcia | Kedy |
|--------|---------|------|
| DEBUG | `logDebug()` | Detailné ladenie (vypnuté v produkcii) |
| INFO | `logInfo()` | Bežné udalosti (štart, reconnect) |
| WARNING | `logWarning()` | Varovania (výpadok WiFi, SD chyba) |
| ERROR | `logError()` | Kritické chyby |

### Formátované logovacie funkcie
```cpp
logInfo("WiFi pripojené");
logInfof("Uptime=%lu min, Heap=%d B, RSSI=%d dBm", uptime, heap, rssi);
logWarningf("WiFi reconnect #%d zlyhal", attempt);
```

### MQTT topics
```
esp32cam/logs    → všetky logy
esp32cam/status  → JSON status každých 5 minút: {"uptime_min":120,"free_heap":180000,"rssi":-62,...}
esp32cam/alerts  → len WARNING + ERROR (pre push notifikácie v Home Assistant)
```

### Web rozhranie /logs
```
http://192.168.50.96/logs             → HTML stránka (auto-refresh 10s)
http://192.168.50.96/logs?format=json → JSON API
```
Posledných 50 log záznamov farebne rozlíšených podľa úrovne. Dostupné bez Serial monitora, priamo v prehliadači.

---

## 3. app_httpd.cpp — doplnenia

### Nový include
```cpp
#include "logger.h"
```
Umožňuje používať logovací systém v HTTP handler funkciách.

### Nový endpoint /logs
```cpp
static esp_err_t logs_handler(httpd_req_t *req) {
  // GET /logs             → HTML stránka s logmi
  // GET /logs?format=json → JSON
}
```
Web rozhranie pre zobrazenie logov priamo v prehliadači bez Serial monitora.

---

## Súhrn súborov

| Súbor | Stav | Popis |
|-------|------|-------|
| `CameraWebServer.ino` | Upravený | Watchdog, statická IP, WiFi reconnect, diagnostika, MQTT, preventívny reštart |
| `app_httpd.cpp` | Upravený | logger.h include, endpoint /logs |
| `logger.h` | **Nový súbor** | Hlavičkový súbor logovacieho systému |
| `logger.cpp` | **Nový súbor** | Implementácia: SD, MQTT, RAM buffer, Serial, Web UI |
| `board_config.h` | Nezmenený | Konfigurácia pinov kamery |
| `camera_pins.h` | Nezmenený | Definície GPIO pinov |
| `camera_index.h` | Nezmenený | Embedded web UI kamery |
| `partitions.csv` | Nezmenený | Rozdelenie flash pamäte |

---

## Konfigurácia pred nahratím

Uprav tieto hodnoty:
- `ssid` a `password` v `CameraWebServer.ino`
- `local_IP` ak chceš inú IP ako `192.168.50.96`
- `MQTT_SERVER`, `MQTT_USER`, `MQTT_PASSWORD` v `logger.h`
