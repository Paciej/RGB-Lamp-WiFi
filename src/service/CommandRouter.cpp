#include "CommandRouter.h"

bool CommandRouter::handle(const char* name, const char* payload) {
    if (strcmp(name, "color") == 0) {
        const char* p = payload;
        char* end;
        long v[3];
        for (int i = 0; i < 3; i++) {
        v[i] = strtol(p, &end, 10);
        if (end == p) return true;
            if (i < 2) {
                if (*end != ',') return true;
                p = end + 1;
            }
        }
        if (colorFn) colorFn((uint8_t)constrain(v[0], 0, 255),
                            (uint8_t)constrain(v[1], 0, 255),
                            (uint8_t)constrain(v[2], 0, 255));
        return true;
    }
    if (strcmp(name, "brightness") == 0) {
        if (brightnessFn) brightnessFn((uint8_t)constrain(atoi(payload), 0, 255));
        return true;
    }
    if (strcmp(name, "mode") == 0) {
        ModeCommand cmd;
        if (parseModeCommand(payload, cmd) && modeFn) modeFn(cmd);
        return true;
    }
    if (strcmp(name, "power") == 0) {
        if (!powerFn) return true;
        if (strcmp(payload, "ON") == 0) powerFn(true);
        else if (strcmp(payload, "OFF") == 0) powerFn(false);
        return true;
    }
    if(strcmp(name, "identify") == 0) {
        if (identifyFn && strcmp(payload, "ON") == 0) identifyFn(Blink::IDENTIFY);
        return true;
    }
    return false;
}