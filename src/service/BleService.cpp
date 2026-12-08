#include "BleService.h"

static const char* SVC_UUID    = "c4a1e000-7b0d-4f3a-9c21-5d8e0f1a2b30";
static const char* PROV_UUID   = "c4a1e001-7b0d-4f3a-9c21-5d8e0f1a2b30";
static const char* CMD_UUID    = "c4a1e002-7b0d-4f3a-9c21-5d8e0f1a2b30";
static const char* STATUS_UUID = "c4a1e003-7b0d-4f3a-9c21-5d8e0f1a2b30";
static const char* ID_UUID     = "c4a1e004-7b0d-4f3a-9c21-5d8e0f1a2b30";

void BleService::begin() {
    if (!queue) queue = xQueueCreate(4, sizeof(Msg));

    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char device_id[13];
    snprintf(device_id, sizeof(device_id), "%02x%02x%02x%02x%02x%02x",
            mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    char name[24];
    snprintf(name, sizeof(name), "Candelum-%02x%02x", mac[4], mac[5]);

    NimBLEDevice::init(name);
    NimBLEDevice::setMTU(247);
    NimBLEDevice::setSecurityAuth(true, false, true);
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);

    this->server = NimBLEDevice::createServer();
    this->server->setCallbacks(this);

    NimBLEService* svc = server->createService(SVC_UUID);
    chProv = svc->createCharacteristic(PROV_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC);
    chCmd = svc->createCharacteristic(CMD_UUID,  NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC);
    chStatus = svc->createCharacteristic(STATUS_UUID, NIMBLE_PROPERTY::NOTIFY);
    chId = svc->createCharacteristic(ID_UUID, NIMBLE_PROPERTY::READ);
    chId->setValue((const uint8_t*)device_id, strlen(device_id));

    chProv->setCallbacks(this);
    chCmd->setCallbacks(this);
    chStatus->setCallbacks(this);
    svc->start();

    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->addServiceUUID(SVC_UUID);
    adv->setScanResponse(true);
    adv->start();
    Serial.printf("BLE advertising as %s\n", name);
}

void BleService::onConnect(NimBLEServer* s) {
    connected = true;
    Serial.println("BLE connected");
}

void BleService::onDisconnect(NimBLEServer* s) {
    connected = false;
    subscribed = false;
    Serial.println("BLE disconnected");
    NimBLEDevice::startAdvertising();
}

void BleService::onWrite(NimBLECharacteristic* c) {
    auto v = c->getValue();
    size_t n = v.length();
    if (n == 0 || n >= sizeof(Msg::data)) return;

    Msg m;
    m.type = (c == chProv) ? MSG_PROV : MSG_CMD;
    memcpy(m.data, v.data(), n);
    m.data[n] = '\0';
    xQueueSend(queue, &m, 0);
}

void BleService::onSubscribe(NimBLECharacteristic* c, ble_gap_conn_desc* desc, uint16_t subValue) {
    subscribed = (subValue & 1) != 0;
}

void BleService::poll() {
    if (!queue) return;
    Msg m;
    while (xQueueReceive(queue, &m, 0) == pdTRUE) {
        if (m.type == MSG_PROV) {
            if (provHandler) provHandler(m.data);
        }
        else {
            char* sep = strchr(m.data, ':');
            if (!sep) continue;
            *sep = '\0';
            if (cmdHandler) cmdHandler(m.data, sep + 1);
        }
    }
}

void BleService::notify(const char* name, const char* payload) {
    if (!subscribed || !chStatus) return;
    char buf[128];
    int n = snprintf(buf, sizeof(buf), "%s:%s", name, payload);
    if (n <= 0) return;
    if (n >= (int)sizeof(buf)) n = sizeof(buf) - 1;
    chStatus->setValue((const uint8_t*)buf, (size_t)n);
    chStatus->notify();
}