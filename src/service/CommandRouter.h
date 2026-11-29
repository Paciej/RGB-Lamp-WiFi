#ifndef COMMAND_ROUTER_H
#define COMMAND_ROUTER_H

#include "light/ModeCommand.h"
#include "light/Indicator.h"

typedef void (*PowerFn)(bool);
typedef void (*ColorFn)(uint8_t, uint8_t, uint8_t);
typedef void (*BrightnessFn)(uint8_t);
typedef void (*ModeFn)(const ModeCommand&);
typedef void (*IdenfityFn)(const BlinkParams&);

class CommandRouter {
private:
    PowerFn powerFn = nullptr;
    ColorFn colorFn = nullptr;
    BrightnessFn brightnessFn = nullptr;
    ModeFn modeFn = nullptr;
    IdenfityFn identifyFn = nullptr;

public:
    void onPower(PowerFn fun) { powerFn = fun; }
    void onColor(ColorFn fun) { colorFn = fun; }
    void onBrightness(BrightnessFn fun ) { brightnessFn = fun; }
    void onMode(ModeFn fun) { modeFn = fun; }
    void onIdentify(IdenfityFn fun) { identifyFn = fun; }

    bool handle(const char* name, const char* payload);
};

#endif