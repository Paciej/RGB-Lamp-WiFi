#ifndef BLE_SERVICE_H
#define BLE_SERVICE_H

#include <Arduino.h>
#include <NimBLEDevice.h>
#include "BootManager.h"

using ProvisionHandler = void (*)(const char* json);
using CommandHandler = void (*)(const char* name, const char* payload);

class BleService: public NimBLEServerCallbacks, public NimBLECharacteristicCallbacks {
private:
    enum : uint8_t { MSG_PROV = 1, MSG_CMD = 2 };
    struct Msg { uint8_t type; char data[384]; };

    NimBLEServer* server = nullptr;
    NimBLECharacteristic *chProv = nullptr;
    NimBLECharacteristic *chCmd = nullptr;
    NimBLECharacteristic *chStatus = nullptr;
    NimBLECharacteristic *chId = nullptr;
    QueueHandle_t queue = nullptr;

    ProvisionHandler provHandler = nullptr;
    CommandHandler cmdHandler = nullptr;
    volatile bool connected = false;
    volatile bool subscribed = false;
public:

    void onProvision(ProvisionHandler h) { provHandler = h; }
    void onCommand(CommandHandler h) { cmdHandler = h; }

    void begin();
    void poll();
    void notify(const char* name, const char* payload);

    bool clientConnected() const { return connected; }
    bool statusSubscribed() const { return subscribed; }

    void onConnect(NimBLEServer* s) override;
    void onDisconnect(NimBLEServer* s) override;
    void onWrite(NimBLECharacteristic* c) override;
    void onSubscribe(NimBLECharacteristic* c, ble_gap_conn_desc* desc, uint16_t subValue) override;
};

#endif