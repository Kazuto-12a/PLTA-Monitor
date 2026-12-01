#pragma once

#include <Arduino.h>
#include <LiquidCrystal_I2C.h>
#include <string.h>

namespace PltaLcd {

constexpr uint8_t DISPLAY_COLUMNS = 16;
constexpr uint8_t DISPLAY_ROWS = 2;

inline void printLine(
  LiquidCrystal_I2C &display,
  uint8_t row,
  const char *text
) {
  if (row >= DISPLAY_ROWS) {
    return;
  }

  char formattedLine[DISPLAY_COLUMNS + 1] = {};
  uint8_t column = 0;
  while (column < DISPLAY_COLUMNS && text[column] != '\0') {
    formattedLine[column] = text[column];
    column++;
  }
  while (column < DISPLAY_COLUMNS) {
    formattedLine[column++] = ' ';
  }

  static char lastLines[DISPLAY_ROWS][DISPLAY_COLUMNS + 1] = {};
  static bool lineCached[DISPLAY_ROWS] = {};
  if (lineCached[row] &&
      strcmp(formattedLine, lastLines[row]) == 0) {
    return;
  }

  display.setCursor(0, row);
  display.print(formattedLine);
  memcpy(lastLines[row], formattedLine, sizeof(formattedLine));
  lineCached[row] = true;
}

inline void drawStartup(
  LiquidCrystal_I2C &display,
  const char *statusLine
) {
  printLine(display, 0, "PLTA MONITOR");
  printLine(display, 1, statusLine);
}

inline void drawLive(
  LiquidCrystal_I2C &display,
  float voltageV,
  float currentMA,
  float powerMW,
  bool sensorOk,
  bool ina219Ok,
  uint32_t uptimeMs
) {
  char line[24];

  if ((uptimeMs / 3000U) % 2U == 0U) {
    if (sensorOk) {
      snprintf(line, sizeof(line), "V:%.2fV", voltageV);
    } else {
      snprintf(line, sizeof(line), "V:---");
    }
    printLine(display, 0, line);

    if (sensorOk) {
      snprintf(line, sizeof(line), "I:%.1fmA", currentMA);
    } else {
      snprintf(line, sizeof(line), "I:---");
    }
    printLine(display, 1, line);
    return;
  }

  if (sensorOk) {
    snprintf(line, sizeof(line), "P:%.1fmW", powerMW);
  } else {
    snprintf(line, sizeof(line), "P:---");
  }
  printLine(display, 0, line);

  const uint32_t seconds = uptimeMs / 1000U;
  const uint32_t hours = seconds / 3600U;
  const uint32_t minutes = (seconds % 3600U) / 60U;
  const uint32_t remainingSeconds = seconds % 60U;
  char uptime[12];
  snprintf(
    uptime,
    sizeof(uptime),
    "%02lu:%02lu:%02lu",
    static_cast<unsigned long>(hours),
    static_cast<unsigned long>(minutes),
    static_cast<unsigned long>(remainingSeconds)
  );
  snprintf(
    line,
    sizeof(line),
    "T:%.8s S:%s",
    uptime,
    ina219Ok && sensorOk ? "OK" : "ERR"
  );
  printLine(display, 1, line);
}

} // namespace PltaLcd
