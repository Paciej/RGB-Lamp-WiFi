#ifndef INDICATOR_H
#define INDICATOR_H

#include "LightController.h"

struct BlinkParams {
    Rgb color;
    uint8_t count;
    uint16_t onMs;
    uint16_t offMs;
};

namespace Blink {
    static const BlinkParams IDENTIFY  = {Rgb(150, 150, 150), 1, 500, 0};
    static const BlinkParams BLE_ENTRY = {Rgb(0, 0, 255),     5, 400, 300};
    static const BlinkParams BLE_PAIRING  = {Rgb(0, 0, 255),   5, 400, 300};
    static const BlinkParams BLE_FALLBACK = {Rgb(255, 80, 0),  3, 400, 300};
}

class Indicator {
private:
    LightController& light;
    BlinkParams p{};
    bool active = false;
    bool lit = false;
    uint8_t done = 0;
    uint32_t nextAt = 0;

public:
    explicit Indicator(LightController& l) : light(l) {}
    void blink(const BlinkParams& bp);
    void update();
    void cancel();
    bool busy() const { return active; }
};

#endif