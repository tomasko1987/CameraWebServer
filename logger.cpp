#include "logger.h"
#include <stdarg.h>

// ===========================
// Globálne premenné
// ===========================
bool sdCardAvailable = false;
bool mqttConnected = false;
unsigned long lastMqttReconnectAttempt = 0;

// Ring buffer
char logBuffer[LOG_BUFFER_SIZE][LOG_ENTRY_MAX_LEN];
int logBufferHead = 0;
int logBufferCount = 0;

// MQTT klient
WiFiClient espClient;
PubSubClient mqttClient(espClient);

// ===========================
// Inicializácia SD karty
// ===========================
void loggerInitSD() {
  Serial.println("[LOGGER] Inicializujem SD kartu...");

  // ESP32-CAM používa SD_MMC (4-bit mód)
  // GPIO 2, 4, 12, 13, 14, 15 sú použité pre SD kartu
  if (SD_MMC.begin("/sdcard", true)) {  // true = 1-bit mód (stabilnejší)
    sdCardAvailable = true;

    uint8_t cardType = SD_MMC.cardType();
    if (cardType == CARD_NONE) {
      Serial.println("[LOGGER] Žiadna SD karta nie je vložená");
      sdCardAvailable = false;
      return;
    }

    String cardTypeStr = "UNKNOWN";
    if (cardType == CARD_MMC) cardTypeStr = "MMC";
    else if (cardType == CARD_SD) cardTypeStr = "SD";
    else if (cardType == CARD_SDHC) cardTypeStr = "SDHC";

    uint64_t cardSize = SD_MMC.cardSize() / (1024 * 1024);
    Serial.printf("[LOGGER] SD karta: %s, %lluMB\n", cardTypeStr.c_str(), cardSize);

    // Vytvorenie priečinka pre logy ak neexistuje
    if (!SD_MMC.exists(LOG_SD_FOLDER)) {
      if (SD_MMC.mkdir(LOG_SD_FOLDER)) {
        Serial.println("[LOGGER] Vytvorený priečinok /logs");
      } else {
        Serial.println("[LOGGER] Nepodarilo sa vytvoriť priečinok /logs");
      }
    }

    Serial.println("[LOGGER] SD karta pripravená");
  } else {
    sdCardAvailable = false;
    Serial.println("[LOGGER] SD karta nenájdená - logujem len do RAM a MQTT");
  }
}

// ===========================
// Inicializácia MQTT
// ===========================
void loggerInitMQTT() {
  Serial.println("[LOGGER] Inicializujem MQTT...");
  mqttClient.setServer(MQTT_SERVER, MQTT_PORT);
  mqttClient.setBufferSize(512);  // Väčší buffer pre dlhšie správy
  Serial.printf("[LOGGER] MQTT server: %s:%d\n", MQTT_SERVER, MQTT_PORT);
}

// ===========================
// Kompletná inicializácia
// ===========================
void loggerInit() {
  loggerInitSD();
  loggerInitMQTT();

  // Prvý log
  logInfo("Logger inicializovaný");
  logInfof("SD karta: %s", sdCardAvailable ? "OK" : "Nedostupná");
}

// ===========================
// MQTT pripojenie
// ===========================
bool mqttConnect() {
  if (mqttClient.connected()) {
    return true;
  }

  Serial.print("[MQTT] Pripájam sa na broker...");

  // Pokus o pripojenie s autentifikáciou
  if (mqttClient.connect(MQTT_CLIENT_ID, MQTT_USER, MQTT_PASSWORD)) {
    Serial.println(" pripojené!");
    mqttConnected = true;

    // Oznámenie o pripojení
    String msg = "{\"status\":\"online\",\"ip\":\"" + WiFi.localIP().toString() + "\"}";
    mqttClient.publish("esp32cam/status", msg.c_str(), true);  // retained

    return true;
  } else {
    Serial.printf(" zlyhalo, rc=%d\n", mqttClient.state());
    mqttConnected = false;
    return false;
  }
}

// ===========================
// MQTT loop s auto-reconnect
// ===========================
void mqttLoop() {
  if (!mqttClient.connected()) {
    mqttConnected = false;
    unsigned long now = millis();

    // Pokus o reconnect každých 5 sekúnd
    if (now - lastMqttReconnectAttempt > 5000) {
      lastMqttReconnectAttempt = now;
      mqttConnect();
    }
  } else {
    mqttClient.loop();
  }
}

// ===========================
// MQTT status správa
// ===========================
void mqttPublishStatus(unsigned long uptime, int freeHeap, int rssi, int reconnects) {
  if (!mqttClient.connected()) return;

  char json[256];
  snprintf(json, sizeof(json),
    "{\"uptime_min\":%lu,\"free_heap\":%d,\"rssi\":%d,\"wifi_reconnects\":%d,\"sd_card\":\"%s\"}",
    uptime, freeHeap, rssi, reconnects, sdCardAvailable ? "OK" : "N/A"
  );

  mqttClient.publish(MQTT_TOPIC_STATUS, json);
}

// ===========================
// Získanie časovej značky
// ===========================
String getTimestamp() {
  unsigned long ms = millis();
  unsigned long seconds = ms / 1000;
  unsigned long minutes = seconds / 60;
  unsigned long hours = minutes / 60;
  unsigned long days = hours / 24;

  char timestamp[32];
  snprintf(timestamp, sizeof(timestamp), "%lud %02lu:%02lu:%02lu",
    days, hours % 24, minutes % 60, seconds % 60);

  return String(timestamp);
}

// ===========================
// Získanie aktuálneho dátumu pre názov súboru
// ===========================
String getCurrentDate() {
  // Keďže nemáme RTC, použijeme uptime v dňoch
  // V reálnej aplikácii by si mohol použiť NTP
  unsigned long days = millis() / 86400000UL;

  char date[16];
  snprintf(date, sizeof(date), "day_%04lu", days);
  return String(date);
}

// ===========================
// Konverzia log úrovne na string
// ===========================
const char* getLevelString(LogLevel level) {
  switch (level) {
    case LOG_DEBUG:   return "DEBUG";
    case LOG_INFO:    return "INFO";
    case LOG_WARNING: return "WARN";
    case LOG_ERROR:   return "ERROR";
    default:          return "UNKNOWN";
  }
}

// ===========================
// Pridanie do ring bufferu
// ===========================
void addToBuffer(const char* entry) {
  strncpy(logBuffer[logBufferHead], entry, LOG_ENTRY_MAX_LEN - 1);
  logBuffer[logBufferHead][LOG_ENTRY_MAX_LEN - 1] = '\0';

  logBufferHead = (logBufferHead + 1) % LOG_BUFFER_SIZE;
  if (logBufferCount < LOG_BUFFER_SIZE) {
    logBufferCount++;
  }
}

// ===========================
// Zápis na SD kartu
// ===========================
void writeToSD(const char* entry) {
  if (!sdCardAvailable) return;

  String filename = String(LOG_SD_FOLDER) + "/" + getCurrentDate() + ".log";

  File file = SD_MMC.open(filename.c_str(), FILE_APPEND);
  if (file) {
    file.println(entry);
    file.close();
  } else {
    Serial.println("[LOGGER] Chyba pri zápise na SD kartu");
    // Skúsime znova inicializovať SD kartu
    sdCardAvailable = false;
  }
}

// ===========================
// Odoslanie na MQTT
// ===========================
void writeToMQTT(LogLevel level, const char* entry) {
  if (!mqttClient.connected()) return;

  // Všetky logy na hlavný topic
  mqttClient.publish(MQTT_TOPIC_LOGS, entry);

  // WARNING a ERROR aj na alerts topic
  if (level >= LOG_WARNING) {
    mqttClient.publish(MQTT_TOPIC_ALERTS, entry);
  }
}

// ===========================
// Hlavná zapisovacia funkcia
// ===========================
void writeLog(LogLevel level, const char* message) {
  // Kontrola minimálnej úrovne
  if (level < MIN_LOG_LEVEL) return;

  // Vytvorenie záznamu s časovou značkou
  char entry[LOG_ENTRY_MAX_LEN];
  snprintf(entry, sizeof(entry), "[%s] [%s] %s",
    getTimestamp().c_str(),
    getLevelString(level),
    message
  );

  // 1. Serial výstup
  #if LOG_TO_SERIAL
    Serial.println(entry);
  #endif

  // 2. Ring buffer (vždy)
  addToBuffer(entry);

  // 3. SD karta (ak dostupná)
  writeToSD(entry);

  // 4. MQTT (ak pripojené)
  writeToMQTT(level, entry);
}

// ===========================
// Verejné logovacie funkcie
// ===========================
void logDebug(const char* message) {
  writeLog(LOG_DEBUG, message);
}

void logInfo(const char* message) {
  writeLog(LOG_INFO, message);
}

void logWarning(const char* message) {
  writeLog(LOG_WARNING, message);
}

void logError(const char* message) {
  writeLog(LOG_ERROR, message);
}

// ===========================
// Formátované logovacie funkcie
// ===========================
void logDebugf(const char* format, ...) {
  char buffer[LOG_ENTRY_MAX_LEN];
  va_list args;
  va_start(args, format);
  vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  writeLog(LOG_DEBUG, buffer);
}

void logInfof(const char* format, ...) {
  char buffer[LOG_ENTRY_MAX_LEN];
  va_list args;
  va_start(args, format);
  vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  writeLog(LOG_INFO, buffer);
}

void logWarningf(const char* format, ...) {
  char buffer[LOG_ENTRY_MAX_LEN];
  va_list args;
  va_start(args, format);
  vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  writeLog(LOG_WARNING, buffer);
}

void logErrorf(const char* format, ...) {
  char buffer[LOG_ENTRY_MAX_LEN];
  va_list args;
  va_start(args, format);
  vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  writeLog(LOG_ERROR, buffer);
}

// ===========================
// Získanie počtu logov
// ===========================
int getLogCount() {
  return logBufferCount;
}

// ===========================
// Logy ako HTML stránka
// ===========================
String getLogsAsHTML() {
  String html = "<!DOCTYPE html><html><head>";
  html += "<meta charset='UTF-8'>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1'>";
  html += "<meta http-equiv='refresh' content='10'>";  // Auto-refresh každých 10s
  html += "<title>ESP32-CAM Logs</title>";
  html += "<style>";
  html += "body{font-family:monospace;background:#1a1a1a;color:#fff;padding:20px;margin:0;}";
  html += "h1{color:#4CAF50;}";
  html += ".log-entry{padding:5px 10px;margin:2px 0;border-radius:3px;}";
  html += ".DEBUG{background:#333;color:#888;}";
  html += ".INFO{background:#1e3a5f;color:#7cb3d1;}";
  html += ".WARN{background:#5f4a1e;color:#d1a857;}";
  html += ".ERROR{background:#5f1e1e;color:#d15757;}";
  html += ".status{background:#333;padding:15px;border-radius:5px;margin-bottom:20px;}";
  html += ".status span{margin-right:20px;}";
  html += "a{color:#4CAF50;}";
  html += "</style></head><body>";

  html += "<h1>ESP32-CAM Logs</h1>";

  // Status bar
  html += "<div class='status'>";
  html += "<span>SD karta: <b>" + String(sdCardAvailable ? "OK" : "Nedostupná") + "</b></span>";
  html += "<span>MQTT: <b>" + String(mqttConnected ? "Pripojené" : "Odpojené") + "</b></span>";
  html += "<span>Záznamy: <b>" + String(logBufferCount) + "/" + String(LOG_BUFFER_SIZE) + "</b></span>";
  html += "<span><a href='/logs'>Obnoviť</a></span>";
  html += "<span><a href='/'>Späť</a></span>";
  html += "</div>";

  html += "<div class='logs'>";

  if (logBufferCount == 0) {
    html += "<p>Žiadne logy</p>";
  } else {
    // Výpis od najnovšieho po najstarší
    int start = (logBufferHead - 1 + LOG_BUFFER_SIZE) % LOG_BUFFER_SIZE;
    for (int i = 0; i < logBufferCount; i++) {
      int idx = (start - i + LOG_BUFFER_SIZE) % LOG_BUFFER_SIZE;

      // Určenie CSS triedy podľa úrovne
      String cssClass = "INFO";
      if (strstr(logBuffer[idx], "[DEBUG]")) cssClass = "DEBUG";
      else if (strstr(logBuffer[idx], "[WARN]")) cssClass = "WARN";
      else if (strstr(logBuffer[idx], "[ERROR]")) cssClass = "ERROR";

      html += "<div class='log-entry " + cssClass + "'>";
      html += String(logBuffer[idx]);
      html += "</div>";
    }
  }

  html += "</div></body></html>";
  return html;
}

// ===========================
// Logy ako JSON
// ===========================
String getLogsAsJSON() {
  String json = "{";
  json += "\"sd_card\":\"" + String(sdCardAvailable ? "OK" : "N/A") + "\",";
  json += "\"mqtt\":\"" + String(mqttConnected ? "connected" : "disconnected") + "\",";
  json += "\"count\":" + String(logBufferCount) + ",";
  json += "\"logs\":[";

  if (logBufferCount > 0) {
    int start = (logBufferHead - 1 + LOG_BUFFER_SIZE) % LOG_BUFFER_SIZE;
    for (int i = 0; i < logBufferCount; i++) {
      int idx = (start - i + LOG_BUFFER_SIZE) % LOG_BUFFER_SIZE;

      if (i > 0) json += ",";

      // Escapovanie úvodzoviek v logu
      String entry = String(logBuffer[idx]);
      entry.replace("\"", "\\\"");

      json += "\"" + entry + "\"";
    }
  }

  json += "]}";
  return json;
}
