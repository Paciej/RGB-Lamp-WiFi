#include "BootManager.h"
#include <Preferences.h>
#include <esp_system.h>

static const uint32_t BLE_BOOT_MAGIC = 0xB1E0B1E0;
static const uint32_t WIFI_RETRY_MAGIC = 0x57F1E7E7;
static RTC_NOINIT_ATTR uint32_t rtcBootCmd;

BootMode BootManager::begin(bool hasNetConfig) {
    esp_reset_reason_t rr = esp_reset_reason();
    Serial.printf("Reset reason: %d\n", rr);

    this->softBoot = (rr == ESP_RST_SW);
    uint32_t cmd = softBoot ? rtcBootCmd : 0;
    rtcBootCmd = 0;

    Preferences p;
    p.begin("boot", false);
    uint8_t cnt = p.getUChar("cnt", 0);
    cnt = (rr == ESP_RST_POWERON || rr == ESP_RST_BROWNOUT) ? cnt + 1 : 0;
    bool pairing = cnt >= POWER_CYCLES_FOR_PAIRING;
    if (pairing) cnt = 0;
    p.putUChar("cnt", cnt);
    p.end();

    clearCounterPending = cnt != 0;
    if (cnt) Serial.printf("Power-cycle counter: %u/%u\n", cnt, POWER_CYCLES_FOR_PAIRING);

    if (cmd == BLE_BOOT_MAGIC) { reason = BleReason::Fallback; return BootMode::Ble; }
    if (!hasNetConfig)         { reason = BleReason::NoConfig; return BootMode::Ble; }
    if (pairing)               { reason = BleReason::Pairing;  return BootMode::Ble; }
    if (cmd == WIFI_RETRY_MAGIC) return BootMode::WifiRetry;
    return BootMode::Normal;
}

void BootManager::update() {
    if (!clearCounterPending || millis() < STABLE_AFTER_MS) return;
    Preferences p;
    p.begin("boot", false);
    p.putUChar("cnt", 0);
    p.end();
    clearCounterPending = false;
}

void BootManager::restartInto(RestartTo target) {
    if (beforeRestart) beforeRestart();
    rtcBootCmd = (target == RestartTo::Ble) ? BLE_BOOT_MAGIC 
    : (target == RestartTo::WifiRetry) ? WIFI_RETRY_MAGIC : 0;
    Serial.println("Restarting...");
    Serial.flush();
    esp_restart();
}