#include <Arduino.h>
#include <esp_system.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Adafruit_INA219.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <ESPAsyncWebServer.h>
#include <FFat.h>
#include <ArduinoJson.h>
#include "web_assets_gz.h"
#include "lcd_display.h"

#define LCD_I2C_SDA_PIN 21
#define LCD_I2C_SCL_PIN 22
#define INA219_I2C_SDA_PIN LCD_I2C_SDA_PIN
#define INA219_I2C_SCL_PIN LCD_I2C_SCL_PIN
#define LCD_COLUMNS 16
#define LCD_ROWS 2

#define INA219_DEFAULT_ADDRESS 0x40

#define WIFI_AP_SSID "PLTA-Monitor"
#define WIFI_AP_PASSWORD "ChangeThisPassword"
#define WIFI_AP_CHANNEL 1
#define WIFI_AP_MAX_CONNECTIONS 4
#define MDNS_HOSTNAME "plta-monitor"
#define STATUS_LED_PIN 2
#define ALARM_LOW_VOLTAGE_V 1.5f
#define ALARM_HIGH_CURRENT_MA 1000.0f
#define ALARM_LOW_POWER_MW 50.0f

static const uint32_t I2C_CLOCK_HZ = 100000;
static const uint32_t SENSOR_INTERVAL_MS = 100;
static const uint32_t LCD_INTERVAL_MS = 1000;
static const uint32_t SERIAL_INTERVAL_MS = 2000;
static const uint32_t WIFI_RECONNECT_INTERVAL_MS = 5000;
static const uint32_t STATUS_LED_UPDATE_INTERVAL_MS = 500;
static const float CURRENT_ZERO_THRESHOLD_MA = 1.0f;
static const float VOLTAGE_ZERO_THRESHOLD_V = 0.05f;
static const float SHUNT_ZERO_THRESHOLD_MV = 0.10f;

Adafruit_INA219 ina219(INA219_DEFAULT_ADDRESS);
LiquidCrystal_I2C *lcd = nullptr;

uint8_t lcdAddress = 0;
bool lcdOk = false;
bool ina219Ok = false;
bool sensorOk = false;

float generatorVoltage_V = 0.0f;
float current_mA = 0.0f;
float shuntVoltage_mV = 0.0f;
float busVoltage_V = 0.0f;
float generatorPower_mW = 0.0f;
float currentZeroOffset_mA = 0.0f;
float busVoltageZeroOffset_V = 0.0f;
float generatorVoltageZeroOffset_V = 0.0f;

uint32_t lastSensorReadMs = 0;
uint32_t lastLcdUpdateMs = 0;
uint32_t lastSerialReportMs = 0;
uint32_t lastWifiReconnectMs = 0;
uint32_t lastStatusLedUpdateMs = 0;
bool mdnsStarted = false;
bool restartPending = false;
uint32_t restartAtMs = 0;

AsyncWebServer server(80);

struct MeasurementSnapshot {
  float voltageV;
  float currentMA;
  float powerMW;
  float busVoltageV;
  float shuntVoltageMV;
  bool sensorOk;
};

MeasurementSnapshot measurementSnapshot = {
  0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false
};

portMUX_TYPE measurementMux = portMUX_INITIALIZER_UNLOCKED;

void updateMeasurementSnapshot() {
  portENTER_CRITICAL(&measurementMux);
  measurementSnapshot.voltageV = generatorVoltage_V;
  measurementSnapshot.currentMA = current_mA;
  measurementSnapshot.powerMW = generatorPower_mW;
  measurementSnapshot.busVoltageV = busVoltage_V;
  measurementSnapshot.shuntVoltageMV = shuntVoltage_mV;
  measurementSnapshot.sensorOk = sensorOk;
  portEXIT_CRITICAL(&measurementMux);
}

void scanI2cBus() {
  Serial.println("I2C scan:");
  uint8_t count = 0;

  for (uint8_t address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0) {
      Serial.printf("  0x%02X", address);

      if (address == INA219_DEFAULT_ADDRESS) {
        Serial.print(" INA219");
      }
      if ((address >= 0x20 && address <= 0x27) ||
          (address >= 0x38 && address <= 0x3F)) {
        Serial.print(" LCD backpack");
        if (lcdAddress == 0) {
          lcdAddress = address;
        }
      }

      Serial.println();
      count++;
    }
  }

  if (count == 0) {
    Serial.println("  No I2C devices found.");
  }
  Serial.printf("I2C devices found: %u\n", count);
  if (lcdAddress == 0) {
    Serial.println("LCD backpack not detected at a common PCF8574 address");
  }
}

bool ina219AddressFound() {
  Wire.beginTransmission(INA219_DEFAULT_ADDRESS);
  return Wire.endTransmission() == 0;
}

void calibrateZeroOffsets() {
  if (!ina219Ok) {
    currentZeroOffset_mA = 0.0f;
    busVoltageZeroOffset_V = 0.0f;
    generatorVoltageZeroOffset_V = 0.0f;
    return;
  }

  constexpr uint8_t SAMPLE_COUNT = 20;
  float currentOffsetSum = 0.0f;
  float busOffsetSum = 0.0f;
  float generatorOffsetSum = 0.0f;
  uint8_t validSamples = 0;

  for (uint8_t i = 0; i < SAMPLE_COUNT; i++) {
    const float rawCurrentMA = ina219.getCurrent_mA();
    const float rawBusV = ina219.getBusVoltage_V();
    const float rawShuntMV = ina219.getShuntVoltage_mV();
    const float rawGeneratorV = rawBusV + (rawShuntMV / 1000.0f);

    if (!isnan(rawCurrentMA) && !isinf(rawCurrentMA) &&
        rawCurrentMA > -100.0f && rawCurrentMA < 100.0f &&
        !isnan(rawBusV) && !isinf(rawBusV) && rawBusV >= 0.0f &&
        rawBusV <= 26.0f &&
        !isnan(rawShuntMV) && !isinf(rawShuntMV)) {
      currentOffsetSum += rawCurrentMA;
      busOffsetSum += rawBusV;
      generatorOffsetSum += rawGeneratorV;
      validSamples++;
    }
    delay(20);
  }

  if (validSamples > 0) {
    currentZeroOffset_mA = currentOffsetSum / validSamples;
    busVoltageZeroOffset_V = busOffsetSum / validSamples;
    generatorVoltageZeroOffset_V = generatorOffsetSum / validSamples;
  } else {
    currentZeroOffset_mA = 0.0f;
    busVoltageZeroOffset_V = 0.0f;
    generatorVoltageZeroOffset_V = 0.0f;
  }

  Serial.printf(
    "Zero calibration: bus %.3f V | generator %.3f V | current %.3f mA (%u samples)\n",
    busVoltageZeroOffset_V,
    generatorVoltageZeroOffset_V,
    currentZeroOffset_mA,
    validSamples
  );
}

bool measurementsAreValid(float busV, float shuntMV, float currentMA) {
  if (isnan(busV) || isnan(shuntMV) || isnan(currentMA)) {
    return false;
  }
  if (isinf(busV) || isinf(shuntMV) || isinf(currentMA)) {
    return false;
  }
  if (busV < 0.0f || busV > 26.0f) {
    return false;
  }

  const float shuntVoltageEstimate = busV + (shuntMV / 1000.0f);
  if (shuntVoltageEstimate < 0.0f || shuntVoltageEstimate > 26.5f) {
    return false;
  }
  if (currentMA < -10000.0f || currentMA > 10000.0f) {
    return false;
  }

  return true;
}

void readMeasurements() {
  if (!ina219Ok) {
    sensorOk = false;
    updateMeasurementSnapshot();
    return;
  }

  const float newBusV = ina219.getBusVoltage_V();
  const float newShuntMV = ina219.getShuntVoltage_mV();
  const float newCurrentMA = ina219.getCurrent_mA();

  if (!measurementsAreValid(newBusV, newShuntMV, newCurrentMA)) {
    sensorOk = false;
    Serial.println("INA219: invalid or implausible reading");
    updateMeasurementSnapshot();
    return;
  }

  const float calibratedBusV = newBusV - busVoltageZeroOffset_V;
  if (fabs(calibratedBusV) < VOLTAGE_ZERO_THRESHOLD_V) {
    busVoltage_V = 0.0f;
  } else {
    busVoltage_V = calibratedBusV;
  }

  if (fabs(newShuntMV) < SHUNT_ZERO_THRESHOLD_MV) {
    shuntVoltage_mV = 0.0f;
  } else {
    shuntVoltage_mV = newShuntMV;
  }

  const float calibratedCurrentMA = newCurrentMA - currentZeroOffset_mA;

  if (fabs(calibratedCurrentMA) < CURRENT_ZERO_THRESHOLD_MA) {
    current_mA = 0.0f;
  } else {
    current_mA = calibratedCurrentMA;
  }
  const float rawGeneratorV = newBusV + (newShuntMV / 1000.0f);
  const float calibratedGeneratorV =
    rawGeneratorV - generatorVoltageZeroOffset_V;
  if (fabs(calibratedGeneratorV) < VOLTAGE_ZERO_THRESHOLD_V) {
    generatorVoltage_V = 0.0f;
  } else {
    generatorVoltage_V = calibratedGeneratorV;
  }
  generatorPower_mW = generatorVoltage_V * current_mA;
  sensorOk = true;
  updateMeasurementSnapshot();
}

void setupFFat() {
  Serial.println(
    "FFat: not mounted (dashboard uses embedded gzip assets)"
  );
}

void setStatusLed(bool on) {
  digitalWrite(STATUS_LED_PIN, on ? HIGH : LOW);
}

void updateStatusLed() {
  const bool alarm = !sensorOk || !ina219Ok ||
    generatorVoltage_V < ALARM_LOW_VOLTAGE_V ||
    current_mA > ALARM_HIGH_CURRENT_MA ||
    generatorPower_mW < ALARM_LOW_POWER_MW;
  setStatusLed(alarm);
}

void sendGzipAsset(
  AsyncWebServerRequest *request,
  const uint8_t *asset,
  unsigned int length,
  const char *contentType,
  const char *cacheControl
) {
  AsyncWebServerResponse *response =
    request->beginResponse_P(200, contentType, asset, length);
  response->addHeader("Content-Encoding", "gzip");
  response->addHeader("Cache-Control", cacheControl);
  response->addHeader("X-Content-Type-Options", "nosniff");
  request->send(response);
}

void setupWebServer() {
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
    sendGzipAsset(
      request,
      index_html_gz,
      index_html_gz_len,
      "text/html",
      "max-age=60"
    );
  });

  server.on("/style.css", HTTP_GET, [](AsyncWebServerRequest *request) {
    sendGzipAsset(
      request,
      style_css_gz,
      style_css_gz_len,
      "text/css",
      "max-age=604800, public"
    );
  });

  server.on("/app.js", HTTP_GET, [](AsyncWebServerRequest *request) {
    sendGzipAsset(
      request,
      app_js_gz,
      app_js_gz_len,
      "application/javascript",
      "max-age=604800, public"
    );
  });

  server.on("/api/data", HTTP_GET, [](AsyncWebServerRequest *request) {
    MeasurementSnapshot snapshot;
    portENTER_CRITICAL(&measurementMux);
    snapshot = measurementSnapshot;
    portEXIT_CRITICAL(&measurementMux);

    StaticJsonDocument<256> json;
    json["voltage_v"] = snapshot.voltageV;
    json["current_ma"] = snapshot.currentMA;
    json["power_mw"] = snapshot.powerMW;
    json["bus_voltage_v"] = snapshot.busVoltageV;
    json["shunt_voltage_mv"] = snapshot.shuntVoltageMV;
    json["sensor_ok"] = snapshot.sensorOk;
    json["wifi_connected"] = WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA;
    json["uptime_ms"] = millis();
    json["free_heap_bytes"] = ESP.getFreeHeap();
    json["wifi_clients"] = WiFi.softAPgetStationNum();
    json["status_led_pin"] = STATUS_LED_PIN;
    json["firmware_version"] = "2.0.0";

    AsyncResponseStream *response =
      request->beginResponseStream("application/json");
    response->addHeader("Cache-Control", "no-store");
    response->addHeader("X-Content-Type-Options", "nosniff");
    serializeJson(json, *response);
    request->send(response);
  });

  server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest *request) {
    MeasurementSnapshot snapshot;
    portENTER_CRITICAL(&measurementMux);
    snapshot = measurementSnapshot;
    portEXIT_CRITICAL(&measurementMux);

    StaticJsonDocument<512> json;
    json["sensor_ok"] = snapshot.sensorOk;
    json["ina219_ok"] = ina219Ok;
    json["lcd_ok"] = lcdOk;
    json["wifi_connected"] =
      WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA;
    json["wifi_ssid"] = WiFi.softAPSSID();
    json["ip_address"] = WiFi.softAPIP().toString();
    json["zero_voltage_v"] =
      generatorVoltageZeroOffset_V;
    json["zero_bus_voltage_v"] =
      busVoltageZeroOffset_V;
    json["zero_current_ma"] =
      currentZeroOffset_mA;
    json["uptime_ms"] = millis();
    json["free_heap_bytes"] = ESP.getFreeHeap();
    json["wifi_clients"] = WiFi.softAPgetStationNum();
    json["status_led_pin"] = STATUS_LED_PIN;
    json["alarm_low_voltage_v"] = ALARM_LOW_VOLTAGE_V;
    json["alarm_high_current_ma"] = ALARM_HIGH_CURRENT_MA;
    json["alarm_low_power_mw"] = ALARM_LOW_POWER_MW;
    json["firmware_version"] = "2.0.0";

    AsyncResponseStream *response =
      request->beginResponseStream("application/json");
    response->addHeader("Cache-Control", "no-store");
    response->addHeader("X-Content-Type-Options", "nosniff");
    serializeJson(json, *response);
    request->send(response);
  });

  server.on("/api/calibrate", HTTP_POST, [](AsyncWebServerRequest *request) {
    if (!ina219Ok) {
      request->send(503, "application/json",
                    "{\"calibrated\":false,\"error\":\"INA219 unavailable\"}");
      return;
    }

    calibrateZeroOffsets();
    request->send(200, "application/json",
                  "{\"calibrated\":true}");
  });

  server.on("/api/restart", HTTP_POST, [](AsyncWebServerRequest *request) {
    Serial.println("Restart requested from Web dashboard");
    restartPending = true;
    restartAtMs = millis() + 500;
    AsyncResponseStream *response =
      request->beginResponseStream("application/json");
    response->addHeader("Cache-Control", "no-store");
    StaticJsonDocument<64> json;
    json["restart_scheduled"] = true;
    serializeJson(json, *response);
    request->send(response);
  });

  server.onNotFound([](AsyncWebServerRequest *request) {
    request->send(404, "text/plain", "Not found");
  });

  server.begin();
  Serial.println("Async web server: started on port 80");
}

void drawStartupScreen(const char *statusLine) {
  if (!lcdOk) {
    return;
  }
  PltaLcd::drawStartup(*lcd, statusLine);
}

void drawLcdStatus() {
  if (!lcdOk) {
    return;
  }
  PltaLcd::drawLive(
    *lcd,
    generatorVoltage_V,
    current_mA,
    generatorPower_mW,
    sensorOk,
    ina219Ok,
    millis()
  );
}

void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println();
  Serial.println("PLTA DB-268 monitoring firmware - ESP32 DevKit V1");
  Serial.println("MONITORING ONLY - no generator control outputs");
  Serial.printf(
    "LCD I2C: SDA GPIO%d, SCL GPIO%d\n",
    LCD_I2C_SDA_PIN,
    LCD_I2C_SCL_PIN
  );
  Serial.printf(
    "INA219 I2C: SDA GPIO%d, SCL GPIO%d (shared)\n",
    INA219_I2C_SDA_PIN,
    INA219_I2C_SCL_PIN
  );

  Wire.begin(LCD_I2C_SDA_PIN, LCD_I2C_SCL_PIN);
  Wire.setClock(I2C_CLOCK_HZ);

  scanI2cBus();

  if (lcdAddress != 0) {
    Serial.printf("Initializing %dx%d LCD at 0x%02X\n",
                  LCD_COLUMNS, LCD_ROWS, lcdAddress);
    lcd = new LiquidCrystal_I2C(lcdAddress, LCD_COLUMNS, LCD_ROWS);
    lcd->init();
    lcd->backlight();
    lcdOk = true;
  } else {
    Serial.println("LCD: not detected");
  }

  if (!lcdOk) {
    Serial.println("LCD: unavailable");
  } else {
    Serial.println("LCD: OK");
    drawStartupScreen("Initializing INA219...");
  }

  if (!ina219AddressFound()) {
    Serial.printf("INA219: not detected at 0x%02X\n", INA219_DEFAULT_ADDRESS);
  } else {
    ina219Ok = ina219.begin(&Wire);
    if (!ina219Ok) {
      Serial.println("INA219: detected but initialization failed");
    } else {
      ina219.setCalibration_32V_1A();
      Serial.printf(
        "INA219: OK at 0x%02X (32 V / 1 A calibration)\n",
        INA219_DEFAULT_ADDRESS
      );
      calibrateZeroOffsets();

      if (lcdOk) {
        drawStartupScreen("INA219 OK");
      }
    }
  }

  if (!ina219Ok && lcdOk) {
    drawStartupScreen("SENSOR ERROR");
  }

  setupFFat();

  pinMode(STATUS_LED_PIN, OUTPUT);
  setStatusLed(true);

  WiFi.mode(WIFI_AP);
  WiFi.softAP(
    WIFI_AP_SSID,
    WIFI_AP_PASSWORD,
    WIFI_AP_CHANNEL,
    false,
    WIFI_AP_MAX_CONNECTIONS
  );
  Serial.printf("Wi-Fi AP: %s\n", WIFI_AP_SSID);
  Serial.printf("Wi-Fi AP IP: %s\n", WiFi.softAPIP().toString().c_str());

  if (MDNS.begin(MDNS_HOSTNAME)) {
    MDNS.addService("http", "tcp", 80);
    Serial.printf("mDNS: http://%s.local/\n", MDNS_HOSTNAME);
    mdnsStarted = true;
  } else {
    Serial.println("mDNS: failed to start");
  }

  setupWebServer();

  lastSensorReadMs = millis();
  lastLcdUpdateMs = millis();
  lastSerialReportMs = millis();
  lastWifiReconnectMs = millis();
  lastStatusLedUpdateMs = millis();
  readMeasurements();
  drawLcdStatus();
}

void loop() {
  const uint32_t now = millis();

  if ((uint32_t)(now - lastSensorReadMs) >= SENSOR_INTERVAL_MS) {
    lastSensorReadMs = now;
    readMeasurements();
  }

  if ((uint32_t)(now - lastLcdUpdateMs) >= LCD_INTERVAL_MS) {
    lastLcdUpdateMs = now;
    drawLcdStatus();
  }

  if ((uint32_t)(now - lastStatusLedUpdateMs) >= STATUS_LED_UPDATE_INTERVAL_MS) {
    lastStatusLedUpdateMs = now;
    updateStatusLed();
  }

  if (restartPending &&
      (int32_t)(now - restartAtMs) >= 0) {
    setStatusLed(false);
    ESP.restart();
  }

  if ((uint32_t)(now - lastWifiReconnectMs) >= WIFI_RECONNECT_INTERVAL_MS) {
    lastWifiReconnectMs = now;

    if (!mdnsStarted) {
      if (MDNS.begin(MDNS_HOSTNAME)) {
        MDNS.addService("http", "tcp", 80);
        mdnsStarted = true;
        Serial.printf(
          "mDNS: http://%s.local/ at %s\n",
          MDNS_HOSTNAME,
          WiFi.softAPIP().toString().c_str()
        );
      }
    }
  }

  if ((uint32_t)(now - lastSerialReportMs) >= SERIAL_INTERVAL_MS) {
    lastSerialReportMs = now;

    if (!ina219Ok) {
      Serial.println("INA219: unavailable");
    } else if (!sensorOk) {
      Serial.println("INA219: invalid measurement");
    } else {
      Serial.printf(
        "Generator: %.3f V | %.3f mA | %.3f mW | bus %.3f V | shunt %.3f mV\n",
        generatorVoltage_V,
        current_mA,
        generatorPower_mW,
        busVoltage_V,
        shuntVoltage_mV
      );
    }
  }
}
