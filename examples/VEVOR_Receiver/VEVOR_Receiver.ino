
#include <WiFi.h>
#include <PubSubClient.h>
#include "secrets.h"
#include <ArduinoJson.h>
#include <ArduinoLog.h>
#include <rtl_433_ESP.h>
#include <ArduinoOTA.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ======================================================
// RF CONFIGURATION
// ======================================================

#ifndef RF_MODULE_FREQUENCY
  #define RF_MODULE_FREQUENCY 868.35
#endif

#ifndef LOG_LEVEL
  #define LOG_LEVEL LOG_LEVEL_NOTICE
#endif

#define JSON_MSG_BUFFER 512

char messageBuffer[JSON_MSG_BUFFER];

rtl_433_ESP rf;

// ======================================================
// WIFI & MQTT CONFIGURATION
// ======================================================

WiFiClient espClient;
PubSubClient mqttClient(espClient);

char lastMsg[512];
char lastTopic[64];

volatile bool mqttPending = false;

unsigned long lastMqttTry = 0;
unsigned long lastWifiTry = 0;

#define MQTT_RECONNECT_MS 2000
#define WIFI_RECONNECT_MS 15000

int count = 0;

// ======================================================
// OLED CONFIGURATION
// ======================================================

#define OLED_SDA 21
#define OLED_SCL 22
#define OLED_ADDR 0x3C

#define OLED_WIDTH 128
#define OLED_HEIGHT 64

#define OLED_REFRESH_MS 50
#define MQTT_BLINK_MS 500
#define OTA_BLINK_MS 250

Adafruit_SSD1306 display(
    OLED_WIDTH,
    OLED_HEIGHT,
    &Wire,
    -1
);

bool oledReady = false;
bool mqttBlinkActive = false;

unsigned long lastOledUpdate = 0;
unsigned long lastMqttTx = 0;

int previousWifiState = -1;
int previousMqttState = -1;

// ======================================================
// OTA CONFIGURATION
// ======================================================

bool otaStarted = false;
bool otaInProgress = false;

// ======================================================
// OLED INITIALIZATION
// ======================================================

void initOLED() {

    Wire.begin(OLED_SDA, OLED_SCL);
    Wire.setClock(400000);

    // Check if OLED is present
    Wire.beginTransmission(OLED_ADDR);

    if (Wire.endTransmission() != 0) {
        Serial.println("OLED not detected");
        return;
    }

    oledReady = display.begin(
        SSD1306_SWITCHCAPVCC,
        OLED_ADDR,
        true,
        false
    );

    if (!oledReady) {
        Serial.println("OLED initialization failed");
        return;
    }

    display.clearDisplay();

    // Maximum brightness
    display.dim(false);

    display.ssd1306_command(SSD1306_SETCONTRAST);
    display.ssd1306_command(0xFF);

    display.display();

    Serial.println("OLED initialized");
}

// ======================================================
// OLED STATUS DISPLAY
// ======================================================

void updateOLED() {

    if (!oledReady) return;

    unsigned long now = millis();

    if (now - lastOledUpdate < OLED_REFRESH_MS) {
        return;
    }

    lastOledUpdate = now;

    bool leftOn = false;
    bool rightOn = false;

    // OTA mode: alternate both halves
    if (otaInProgress) {

        bool phase = (now / OTA_BLINK_MS) % 2;

        leftOn = phase;
        rightOn = !phase;

    } else {

        bool wifiOK = WiFi.status() == WL_CONNECTED;

        bool mqttOK =
            wifiOK && mqttClient.connected();

        // End MQTT transmission blink
        if (mqttBlinkActive &&
            now - lastMqttTx >= MQTT_BLINK_MS) {

            mqttBlinkActive = false;
        }

        // Left half: WiFi status
        leftOn = wifiOK;

        // Right half: MQTT status and TX activity
        rightOn = mqttOK && !mqttBlinkActive;
    }

    // Refresh only when the state changes
    if (leftOn == previousWifiState &&
        rightOn == previousMqttState) {

        return;
    }

    previousWifiState = leftOn;
    previousMqttState = rightOn;

    display.clearDisplay();

    // LEFT HALF - WIFI
    if (leftOn) {

        display.fillRect(
            0,
            0,
            63,
            64,
            SSD1306_WHITE
        );
    }

    // RIGHT HALF - MQTT
    if (rightOn) {

        display.fillRect(
            65,
            0,
            63,
            64,
            SSD1306_WHITE
        );
    }

    display.display();
}

// ======================================================
// WIFI RECONNECTION
// ======================================================

void reconnectWiFi() {

    if (WiFi.status() == WL_CONNECTED) {
        return;
    }

    unsigned long now = millis();

    if (now - lastWifiTry < WIFI_RECONNECT_MS) {
        return;
    }

    lastWifiTry = now;

    Serial.println("WiFi disconnected. Reconnecting...");

    WiFi.reconnect();
}

// ======================================================
// OTA INITIALIZATION
// ======================================================

void initOTA() {

    if (otaStarted) return;

    if (WiFi.status() != WL_CONNECTED) {
        return;
    }

    ArduinoOTA.setHostname("rtl433-vevor");
    ArduinoOTA.setPassword(OTA_PASSWORD);

    ArduinoOTA.onStart([]() {

        otaInProgress = true;

        Serial.println("OTA update started");

        updateOLED();
    });

    ArduinoOTA.onProgress(
        [](unsigned int progress, unsigned int total) {

            updateOLED();
        }
    );

    ArduinoOTA.onEnd([]() {

        otaInProgress = false;

        Serial.println("OTA update completed");

        if (oledReady) {

            display.clearDisplay();

            display.fillRect(
                0,
                0,
                OLED_WIDTH,
                OLED_HEIGHT,
                SSD1306_WHITE
            );

            display.display();
        }

        previousWifiState = -1;
        previousMqttState = -1;
    });

    ArduinoOTA.onError([](ota_error_t error) {

        otaInProgress = false;

        previousWifiState = -1;
        previousMqttState = -1;

        Serial.printf("OTA error: %u\n", error);
    });

    ArduinoOTA.begin();

    otaStarted = true;

    Serial.print("OTA IP address: ");
    Serial.println(WiFi.localIP());
}

// ======================================================
// MQTT RECONNECTION
// ======================================================

void reconnectMQTT() {

    if (WiFi.status() != WL_CONNECTED) {
        return;
    }

    if (mqttClient.connected()) {
        return;
    }

    unsigned long now = millis();

    if (now - lastMqttTry < MQTT_RECONNECT_MS) {
        return;
    }

    lastMqttTry = now;

    Serial.print("MQTT connecting to ");
    Serial.print(MQTT_HOST);
    Serial.print(":");
    Serial.println(MQTT_PORT);

    bool ok = mqttClient.connect(
        "rtl433-vevor",
        MQTT_USER,
        MQTT_PASS,
        MQTT_TOPIC_STAT,
        0,
        true,
        "offline"
    );

    if (ok) {

        Serial.println("MQTT connected");

        mqttClient.publish(
            MQTT_TOPIC_STAT,
            "online",
            true
        );

        mqttClient.publish(
            "rtl_433/vevor/boot",
            "1",
            true
        );

    } else {

        Serial.print("MQTT connection failed. State: ");
        Serial.println(mqttClient.state());
    }
}

// ======================================================
// RTL_433 CALLBACK
// ======================================================

void rtl_433_Callback(char *message) {

    JsonDocument doc;

    if (deserializeJson(doc, message)) {
        return;
    }

    const char* model = doc["model"] | "";
    const char* protocol = doc["protocol"] | "";

    bool isBad = (
        !strcmp(model, "undecoded signal") ||
        !strcmp(protocol, "signal parsing failed")
    );

    const char* topic =
        isBad ? MQTT_TOPIC_RAW : MQTT_TOPIC_OK;

    strncpy(
        lastMsg,
        message,
        sizeof(lastMsg) - 1
    );

    lastMsg[sizeof(lastMsg) - 1] = '\0';

    strncpy(
        lastTopic,
        topic,
        sizeof(lastTopic) - 1
    );

    lastTopic[sizeof(lastTopic) - 1] = '\0';

    mqttPending = true;
}

// ======================================================
// JSON LOGGING
// ======================================================

void logJson(JsonDocument jsondata) {

#if defined(ESP8266) || defined(ESP32) || \
    defined(__AVR_ATmega2560__) || defined(__AVR_ATmega1280__)

    char JSONmessageBuffer[measureJson(jsondata) + 1];

    serializeJson(
        jsondata,
        JSONmessageBuffer,
        measureJson(jsondata) + 1
    );

#else

    char JSONmessageBuffer[JSON_MSG_BUFFER];

    serializeJson(
        jsondata,
        JSONmessageBuffer,
        JSON_MSG_BUFFER
    );

#endif

#if defined(setBitrate) || defined(setFreqDev) || defined(setRxBW)

    Log.setShowLevel(false);
    Log.notice(F("."));
    Log.setShowLevel(true);

#else

    Log.notice(
        F("Received message : %s" CR),
        JSONmessageBuffer
    );

#endif
}

// ======================================================
// SETUP
// ======================================================

void setup() {

    Serial.begin(115200);
    delay(1000);

    Log.begin(LOG_LEVEL, &Serial);

    // OLED
    initOLED();

    // WiFi
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);

    WiFi.begin(WIFI_SSID, WIFI_PASS);

    lastWifiTry = millis();

    Serial.println("Connecting to WiFi...");

    // MQTT
    mqttClient.setServer(
        MQTT_HOST,
        MQTT_PORT
    );

    mqttClient.setBufferSize(1024);

    // Limit MQTT socket timeout
    mqttClient.setSocketTimeout(2);

    // RF receiver
    Log.notice(F("****** setup ******" CR));

    rf.initReceiver(
        RF_MODULE_RECEIVER_GPIO,
        RF_MODULE_FREQUENCY
    );

    rf.setCallback(
        rtl_433_Callback,
        messageBuffer,
        JSON_MSG_BUFFER
    );

    rf.enableReceiver();

    Log.notice(F("****** setup complete ******" CR));

    rf.getModuleStatus();

    updateOLED();
}

// ======================================================
// UPTIME
// ======================================================

unsigned long uptime() {

    static unsigned long lastUptime = 0;
    static unsigned long uptimeAdd = 0;

    unsigned long uptime =
        millis() / 1000 + uptimeAdd;

    if (uptime < lastUptime) {

        uptime += 4294967;
        uptimeAdd += 4294967;
    }

    lastUptime = uptime;

    return uptime;
}

unsigned long next = uptime() + 30;

// ======================================================
// RF TUNING CONFIGURATION
// ======================================================

#if defined(setBitrate) || defined(setFreqDev) || defined(setRxBW)

  #ifdef setBitrate

    #define TEST "setBitrate"
    #define STEP 2
    #define stepMin 1
    #define stepMax 300

  #elif defined(setFreqDev)

    #define TEST "setFrequencyDeviation"
    #define STEP 1
    #define stepMin 5
    #define stepMax 200

  #elif defined(setRxBW)

    #define TEST "setRxBandwidth"

    #if defined(RF_SX1276) || defined(RF_SX1278)

      #define STEP 5
      #define stepMin 5
      #define stepMax 250

    #else

      #define STEP 1
      #define stepMin 58
      #define stepMax 812

    #endif

  #endif

  float step = stepMin;

#endif

// ======================================================
// MAIN LOOP
// ======================================================

void loop() {

    // WiFi recovery
    reconnectWiFi();

    // OLED status
    updateOLED();

    // OTA
    if (WiFi.status() == WL_CONNECTED) {

        initOTA();

        if (otaStarted) {
            ArduinoOTA.handle();
        }
    }

    // RF reception
    rf.loop();

    // MQTT
    if (WiFi.status() == WL_CONNECTED) {

        reconnectMQTT();

        mqttClient.loop();

        if (mqttPending && mqttClient.connected()) {

            mqttPending = false;

            bool ok = mqttClient.publish(
                lastTopic,
                lastMsg
            );

            if (ok) {

                // Blink MQTT half of the OLED
                lastMqttTx = millis();
                mqttBlinkActive = true;

                updateOLED();

            } else {

                Serial.println(
                    "MQTT publish FAILED"
                );
            }
        }
    }

    // Update display after network processing
    updateOLED();

    // RF tuning
#if defined(setBitrate) || defined(setFreqDev) || defined(setRxBW)

    char stepPrint[8];

    if (uptime() > next) {

        next = uptime() + 120;

        dtostrf(step, 7, 2, stepPrint);

        Log.notice(
            F(CR "Finished %s: %s, count: %d" CR),
            TEST,
            stepPrint,
            count
        );

        step += STEP;

        if (step > stepMax) {
            step = stepMin;
        }

        dtostrf(step, 7, 2, stepPrint);

        Log.notice(
            F("Starting %s with %s" CR),
            TEST,
            stepPrint
        );

        count = 0;

        int16_t state = 0;

#ifdef setBitrate

        state = rf.setBitRate(step);
        RADIOLIB_STATE(state, TEST);

#elif defined(setFreqDev)

        state = rf.setFrequencyDeviation(step);
        RADIOLIB_STATE(state, TEST);

#elif defined(setRxBW)

        state = rf.setRxBandwidth(step);

        if (state != RADIOLIB_ERR_NONE) {

            Log.notice(
                F(CR "Setting %s: to %s, failed" CR),
                TEST,
                stepPrint
            );

            next = uptime() - 1;
        }

#endif

        rf.receiveDirect();
    }

#endif
}
