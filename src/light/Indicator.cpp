#include "Indicator.h"

void Indicator::blink(const BlinkParams& bp) {
    if (bp.count == 0) return;
    p = bp;
    active = true;
    lit = true;
    done = 0;
    light.setOverride(p.color);
    nextAt = millis() + p.onMs;
}

void Indicator::update() {
    uint32_t now = millis();
    if (!active || (int32_t)(now - nextAt) < 0) return;

    if (lit) {
        light.clearOverride();
        lit = false;
        if (++done >= p.count) {
            active = false;
            return;
        }
        nextAt = now + p.offMs;
    } else {
        light.setOverride(p.color);
        lit = true;
        nextAt = now + p.onMs;
    }
}

void Indicator::cancel() {
    if (!active) return;
    active = false;
    lit = false;
    light.clearOverride();
}