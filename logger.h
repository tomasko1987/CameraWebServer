#ifndef LOGGER_H
#define LOGGER_H

#include <Arduino.h>
#include "SD_MMC.h"
#include <PubSubClient.h>
#include <WiFi.h>

// ===========================
// MQTT Konfigurácia - UPRAV PODĽA POTREBY
// ===========================
#define MQTT_SERVER "192.168.50.67"
#define MQTT_PORT 1883
#define MQTT_USER "esp32cam"
#define MQTT_PASSWORD "deX9hud6"
#define MQTT_CLIENT_ID "esp32cam"

// MQTT Topics
#define MQTT_TOPIC_LOGS "esp32cam/logs"
#define MQTT_TOPIC_STATUS "esp32cam/status"
#define MQTT_TOPIC_ALERTS "esp32cam/alerts"

// ===========================
// Konfigurácia logovania
// ===========================
#define LOG_BUFFER_SIZE 50          // Počet záznamov v RAM bufferi
#define LOG_ENTRY_MAX_LEN 256       // Max dĺžka jedného záznamu
#define LOG_TO_SERIAL true          // Vypisovať aj na Serial?
#define LOG_SD_FOLDER "/logs"       // Priečinok na SD karte

// ===========================
// Log úrovne
// ===========================
enum LogLevel {
  LOG_DEBUG = 0,
  LOG_INFO = 1,
  LOG_WARNING = 2,
  LOG_ERROR = 3
};

// Minimálna úroveň pre logovanie (DEBUG = všetko, ERROR = len chyby)
#define MIN_LOG_LEVEL LOG_INFO

// ===========================
// Stavové premenné
// ===========================
extern bool sdCardAvailable;
extern bool mqttConnected;
extern unsigned long lastMqttReconnectAttempt;

// ===========================
// Ring buffer pre web rozhranie
// ===========================
extern char logBuffer[LOG_BUFFER_SIZE][LOG_ENTRY_MAX_LEN];
extern int logBufferHead;
extern int logBufferCount;

// ===========================
// MQTT klient
// ===========================
extern WiFiClient espClient;
extern PubSubClient mqttClient;

// ===========================
// Funkcie - Inicializácia
// ===========================

// Inicializácia SD karty (volať v setup)
void loggerInitSD();

// Inicializácia MQTT (volať po WiFi pripojení)
void loggerInitMQTT();

// Kompletná inicializácia (volá obe funkcie vyššie)
void loggerInit();

// ===========================
// Funkcie - MQTT
// ===========================

// Pripojenie na MQTT broker
bool mqttConnect();

// MQTT loop - volať v hlavnom loop()
void mqttLoop();

// Odoslanie status správy na MQTT
void mqttPublishStatus(unsigned long uptime, int freeHeap, int rssi, int reconnects);

// ===========================
// Funkcie - Logovanie
// ===========================

// Základné logovacie funkcie
void logDebug(const char* message);
void logInfo(const char* message);
void logWarning(const char* message);
void logError(const char* message);

// Formátované logovanie (ako printf)
void logDebugf(const char* format, ...);
void logInfof(const char* format, ...);
void logWarningf(const char* format, ...);
void logErrorf(const char* format, ...);

// ===========================
// Funkcie - Interné
// ===========================

// Hlavná zapisovacia funkcia
void writeLog(LogLevel level, const char* message);

// Zápis na SD kartu
void writeToSD(const char* entry);

// Odoslanie na MQTT
void writeToMQTT(LogLevel level, const char* entry);

// Pridanie do ring bufferu
void addToBuffer(const char* entry);

// Pomocné funkcie
String getTimestamp();
String getCurrentDate();
const char* getLevelString(LogLevel level);

// ===========================
// Funkcie - Web rozhranie
// ===========================

// Získanie logov ako HTML stránka
String getLogsAsHTML();

// Získanie logov ako JSON
String getLogsAsJSON();

// Získanie počtu záznamov v bufferi
int getLogCount();

#endif // LOGGER_H
