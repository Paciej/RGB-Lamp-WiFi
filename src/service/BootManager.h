#ifndef BOOT_MANAGER_H
#define BOOT_MANAGER_H

#include <Arduino.h>

enum class BootMode: uint8_t { Normal, WifiRetry, Ble };
enum class BleReason: uint8_t { None, NoConfig, Pairing, Fallback };
enum class RestartTo: uint8_t { Normal, WifiRetry, Ble };

class BootManager {
private:
    BleReason reason = BleReason::None;
    bool softBoot = false;
    bool clearCounterPending = false;
    void (*beforeRestart)() = nullptr;

public:
    static const uint8_t POWER_CYCLES_FOR_PAIRING = 5;
    static const uint32_t STABLE_AFTER_MS = 6000;

    BootMode begin(bool hasNetConfig);
    void update();

    BleReason bleReason() const { return reason; }
    bool softRestart() const { return softBoot; }
    void setBeforeRestart(void (*fn)()) { beforeRestart = fn; }
    [[noreturn]] void restartInto(RestartTo target);
};

#endif