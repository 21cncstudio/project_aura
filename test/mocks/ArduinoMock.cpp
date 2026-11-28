#include "Arduino.h"
#include "ArduinoMock.h"
#include "esp_timer.h"

static uint64_t g_millis = 0;

HardwareSerial Serial;

uint32_t millis() {
    return static_cast<uint32_t>(g_millis);
}

void delay(uint32_t ms) {
    g_millis += ms;
}

int64_t esp_timer_get_time() {
    return static_cast<int64_t>(g_millis * 1000);
}

void setMillis(uint64_t ms) {
    g_millis = ms;
}

void advanceMillis(uint32_t delta) {
    g_millis += delta;
}

uint32_t getMillis() {
    return static_cast<uint32_t>(g_millis);
}
