#include "esp_camera.h"
#include <WiFi.h>
#include "esp_task_wdt.h"  // Watchdog timer pre automatický reštart pri zamrznutí
#include "logger.h"        // Logovací systém (SD + Web + MQTT)

// ===========================
// Select camera model in board_config.h
// ===========================
#include "board_config.h"

// ===========================
// Enter your WiFi credentials 
// ===========================
const char *ssid = "oriesok_kotolna"; //  RPT
const char *password = "deX9hud6";

// ===========================
// Konfigurácia stability
// ===========================
const unsigned long WATCHDOG_TIMEOUT_S = 30;        // Watchdog timeout v sekundách
const unsigned long WIFI_CHECK_INTERVAL_MS = 10000; // Kontrola WiFi každých 10 sekúnd
const unsigned long RESTART_INTERVAL_MS = 86400000; // Reštart každých 24 hodín (v ms)
const int WIFI_RECONNECT_ATTEMPTS = 20;             // Počet pokusov o reconnect

// ===========================
// Premenné pre sledovanie stavu
// ===========================
unsigned long lastWiFiCheck = 0;      // Čas poslednej kontroly WiFi
unsigned long deviceStartTime = 0;    // Čas spustenia zariadenia
int reconnectCount = 0;               // Počítadlo reconnectov (pre diagnostiku)

void startCameraServer();
void setupLedFlash();

// ===========================
// Funkcia pre opätovné pripojenie WiFi
// ===========================
bool reconnectWiFi() {
  logWarning("WiFi spojenie stratené, pokúšam sa znova pripojiť...");

  // Odpojenie a vyčistenie
  WiFi.disconnect(true);
  delay(200);

  // Nastavenie režimu a IP
  WiFi.mode(WIFI_STA);
  IPAddress local_IP(192, 168, 50, 96);
  IPAddress gateway(192, 168, 50, 1);
  IPAddress subnet(255, 255, 255, 0);
  WiFi.config(local_IP, gateway, subnet);

  // Pokus o pripojenie
  WiFi.begin(ssid, password);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < WIFI_RECONNECT_ATTEMPTS) {
    delay(100);
    Serial.print(".");
    esp_task_wdt_reset();  // Kŕmime watchdog počas čakania
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    reconnectCount++;
    logInfof("WiFi znova pripojené! IP: %s, reconnect #%d",
             WiFi.localIP().toString().c_str(), reconnectCount);

    // Reconnect MQTT po obnovení WiFi
    mqttConnect();
    return true;
  } else {
    logError("WiFi reconnect zlyhal!");
    return false;
  }
}

void setup() {
  Serial.begin(115200);
  Serial.setDebugOutput(true);
  Serial.println();

  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.frame_size = FRAMESIZE_UXGA;
  config.pixel_format = PIXFORMAT_JPEG;  // for streaming
  //config.pixel_format = PIXFORMAT_RGB565; // for face detection/recognition
  config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.jpeg_quality = 12;
  config.fb_count = 1;

  // if PSRAM IC present, init with UXGA resolution and higher JPEG quality
  //                      for larger pre-allocated frame buffer.
  if (config.pixel_format == PIXFORMAT_JPEG) {
    if (psramFound()) {
      config.jpeg_quality = 10;
      config.fb_count = 2;
      config.grab_mode = CAMERA_GRAB_LATEST;
    } else {
      // Limit the frame size when PSRAM is not available
      config.frame_size = FRAMESIZE_SVGA;
      config.fb_location = CAMERA_FB_IN_DRAM;
    }
  } else {
    // Best option for face detection/recognition
    config.frame_size = FRAMESIZE_240X240;
#if CONFIG_IDF_TARGET_ESP32S3
    config.fb_count = 2;
#endif
  }

#if defined(CAMERA_MODEL_ESP_EYE)
  pinMode(13, INPUT_PULLUP);
  pinMode(14, INPUT_PULLUP);
#endif

  // camera init
  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed with error 0x%x", err);
    return;
  }

  sensor_t *s = esp_camera_sensor_get();
  // initial sensors are flipped vertically and colors are a bit saturated
  if (s->id.PID == OV3660_PID) {
    s->set_vflip(s, 1);        // flip it back
    s->set_brightness(s, 1);   // up the brightness just a bit
    s->set_saturation(s, -2);  // lower the saturation
  }
  // drop down frame size for higher initial frame rate
  if (config.pixel_format == PIXFORMAT_JPEG) {
    s->set_framesize(s, FRAMESIZE_QVGA);
  }

#if defined(CAMERA_MODEL_M5STACK_WIDE) || defined(CAMERA_MODEL_M5STACK_ESP32CAM)
  s->set_vflip(s, 1);
  s->set_hmirror(s, 1);
#endif

#if defined(CAMERA_MODEL_ESP32S3_EYE)
  s->set_vflip(s, 1);
#endif

// Setup LED FLash if LED pin is defined in camera_pins.h
#if defined(LED_GPIO_NUM)
  setupLedFlash();
#endif
  // 1) Vypnúť AP a zrušiť staré nastavenia
  WiFi.softAPdisconnect(true);      // vypne prípadný AP mód
  WiFi.disconnect(true, true);      // zabudne staré WiFi nastavenia
  WiFi.mode(WIFI_STA);              // len WiFi klient (žiadne AP)

  // 2) (dobrovoľné, ale odporúčané) – daj ESP32 pevnú IP, NIE 192.168.50.1!
  
  IPAddress local_IP(192, 168, 50, 96);   // IP pre ESP32
  IPAddress gateway(192, 168, 50, 1);     // tvoj router
  IPAddress subnet(255, 255, 255, 0);
  WiFi.config(local_IP, gateway, subnet);
  
  // 3) Pripojenie na WiFi
  WiFi.begin(ssid, password);
  WiFi.setSleep(false);

  Serial.print("WiFi connecting");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("");
  Serial.println("WiFi connected");

  // ===========================
  // Inicializácia loggera (SD karta + MQTT)
  // ===========================
  loggerInit();

  // Pripojenie na MQTT broker
  mqttConnect();

  // Spustenie kamerového servera
  startCameraServer();

  logInfof("Kamera pripravená! http://%s", WiFi.localIP().toString().c_str());

  // ===========================
  // Inicializácia watchdogu a časovačov
  // ===========================
  deviceStartTime = millis();
  lastWiFiCheck = millis();

  // Inicializácia watchdog timera (ESP-IDF v5.x API)
  esp_task_wdt_config_t wdt_config = {
    .timeout_ms = WATCHDOG_TIMEOUT_S * 1000,  // timeout v milisekundách
    .idle_core_mask = (1 << portNUM_PROCESSORS) - 1,  // všetky jadrá
    .trigger_panic = true  // reštart pri timeout
  };
  esp_task_wdt_init(&wdt_config);
  esp_task_wdt_add(NULL);  // Pridanie aktuálnej úlohy pod watchdog

  logInfof("Watchdog inicializovaný (timeout: %d s)", WATCHDOG_TIMEOUT_S);
  logInfof("Plánovaný reštart každých %lu hodín", RESTART_INTERVAL_MS / 3600000);
}

void loop() {
  // === 1. KŔMENIE WATCHDOGU ===
  // Toto musí byť na začiatku - hovorí watchdogu, že sme "živí"
  esp_task_wdt_reset();

  // === 2. MQTT LOOP ===
  // Udržiava MQTT spojenie a spracováva správy
  mqttLoop();

  unsigned long currentTime = millis();

  // === 3. PREVENTÍVNY REŠTART (každých 24 hodín) ===
  // Rieši úniky pamäte a iné dlhodobé problémy
  if (currentTime - deviceStartTime > RESTART_INTERVAL_MS) {
    unsigned long uptimeHours = (currentTime - deviceStartTime) / 3600000;
    logWarningf("Plánovaný preventívny reštart po %lu hodinách, reconnecty: %d",
                uptimeHours, reconnectCount);
    delay(1000);  // Čas na odoslanie logu
    ESP.restart();
  }

  // === 4. KONTROLA WIFI SPOJENIA ===
  if (currentTime - lastWiFiCheck > WIFI_CHECK_INTERVAL_MS) {
    lastWiFiCheck = currentTime;

    if (WiFi.status() != WL_CONNECTED) {
      logWarning("WiFi odpojenie zistené!");

      // Pokus o reconnect
      if (!reconnectWiFi()) {
        // Reconnect zlyhal - reštartujeme celé zariadenie
        logError("WiFi reconnect zlyhal, reštartujem zariadenie...");
        delay(1000);
        ESP.restart();
      }
    }
  }

  // === 5. DIAGNOSTICKÝ VÝPIS A MQTT STATUS (každých 5 minút) ===
  static unsigned long lastStatusPrint = 0;
  if (currentTime - lastStatusPrint > 300000) {  // 5 minút
    lastStatusPrint = currentTime;

    unsigned long uptimeMin = (currentTime - deviceStartTime) / 60000;
    int freeHeap = ESP.getFreeHeap();
    int rssi = WiFi.RSSI();

    // Log do všetkých kanálov
    logInfof("STATUS: Uptime=%lu min, Heap=%d B, RSSI=%d dBm, Reconnects=%d",
             uptimeMin, freeHeap, rssi, reconnectCount);

    // MQTT status správa (JSON formát pre Home Assistant)
    mqttPublishStatus(uptimeMin, freeHeap, rssi, reconnectCount);
  }

  // Krátka pauza - nechceme zahltiť procesor
  delay(1000);
}
