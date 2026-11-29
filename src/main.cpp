#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_mac.h>
#include <esp_system.h>
#include "LightController.h"
#include "ThermalGuard.h"
#include "Effects.h"
#include "LedMqttService.h"
#include "BleService.h"
#include "Secrets.h"
#include "Storage.h"
#include "CommandRouter.h"

/********* Hardware *********/
  // Pins
const uint8_t PIN_RED = 25;
const uint8_t PIN_GREEN = 26; 
const uint8_t PIN_BLUE = 27;
const uint8_t PIN_BUTTON = 21;
const uint8_t PIN_TEMP = 18;

/********* Objects *********/
LightController light(LightPins(PIN_RED, PIN_GREEN, PIN_BLUE));
ThermalGuard guard(light, PIN_TEMP);
EffectEngine effects(light);
Storage storage;
CommandRouter router;
BleService ble;
LedMqttService mqtt;

#ifndef BLE_FALLBACK_AFTER_MS
#define BLE_FALLBACK_AFTER_MS (5UL * 60UL * 1000UL) 
#endif
#ifndef BLE_IDLE_BEFORE_RETRY_MS
#define BLE_IDLE_BEFORE_RETRY_MS (5UL * 60UL * 1000UL)  
#endif

RTC_NOINIT_ATTR uint32_t rtcBleMagic;
static const uint32_t BLE_BOOT_MAGIC = 0xB1E0B1E0;

/****** Variables *******/
  // button
const uint32_t BTN_DEBOUNCE_DELAY = 50;
int lastButtonState = HIGH;
unsigned long lastDebounceTime = 0;

  // MQTT
bool wasMqttConnected = false;

  // BLE
bool bleMode = false;
bool hasNetConfig = false;
bool wasLinkUp = false;
uint32_t bleIdleSince = 0;
bool restartPending = false;
uint32_t restartAt = 0;

static void seedNetFromSecrets(NetConfig& c) {
  strlcpy(c.ssid, WIFI_SSID, sizeof(c.ssid));
  strlcpy(c.wifiPass, WIFI_PASSWORD, sizeof(c.wifiPass));
  strlcpy(c.host, MQTT_BROKER, sizeof(c.host));
  c.port = MQTT_BROKER_PORT;
  strlcpy(c.user, MQTT_USERNAME, sizeof(c.user));
  strlcpy(c.mqttPass, MQTT_PASSWORD, sizeof(c.mqttPass));
}

static void readDeviceId(char* out) {
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  snprintf(out, 13, "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], mac[6]);
}

void sendStatus(const char* data, const char* topic, bool retained = false) {
  if  (bleMode) { 
    ble.notify(topic, data); 
  } else { 
    mqtt.sendData(data, topic, retained);
  }
}

/****** MQTT handlers *******/
void handleBrightnessFromMqtt(uint8_t brightness) { light.setBrightness(brightness); }
void handlePowerFromMqtt(bool power) { light.setPower(power); }
void handleColorFromMqtt(uint8_t r, uint8_t g, uint8_t b) { light.setColor(Rgb{r, g, b}); }
void handleModeFromMqtt(const ModeCommand& cmd) { 
  if (guard.isCritial() && cmd.mode != LightMode::None) {
    sendStatus("Effect blocked due to critical temperature!", mqtt.topicModeMessage);
    return;
  }
  effects.start(cmd);
}
void handleRoomFromMqtt(const char* id) {
  if (id[0] == 0) {
    storage.clearRoomId();
    mqtt.setRoom("");
    return;
  }
  if (storage.setRoomId(id)) {
    mqtt.setRoom(id);
  } else {
    Serial.println("Invalid room ID");
  }
}

/****** MQTT handlers *******/
void handleBleCommand(const char* name, const char* payload) {
  router.handle(name, payload, false);
}

void handleBleProvision(const char* json) {
  StaticJsonDocument<512> doc;
  NetConfig c;
  bool ok = !deserializeJson(doc, json);

  auto copy = [&](const char* key, char* dst, size_t cap, bool required) -> bool {
    const char* v = doc[key] | "";
    if (strlen(v) >= cap) return false;
    strlcpy(dst, v, cap);
    return !required || v[0] != '\0';
  };

  if (ok) {
    ok = copy("ssid", c.ssid, sizeof(c.ssid), true)
      && copy("wpass", c.wifiPass, sizeof(c.wifiPass), false)
      && copy("host", c.host, sizeof(c.host), true)
      && copy("user", c.user, sizeof(c.user), false)
      && copy("mpass", c.mqttPass, sizeof(c.mqttPass), false);
    
    c.port = (uint16_t)doc["port"] | 1883;
    ok = ok && c.port > 0 && storage.saveNetConfig(c);
  }

  Serial.printf("BLE provisioning: %s\n", ok ? "ok" : "error");
  ble.notify("prov", ok ? "ok" : "error");
  if (ok) {
    Serial.printf("%s", c.mqttPass);
    restartPending = true;
    restartAt = millis() + 2000;
  }
}

void restartToBle() {
  Serial.println("No connectevity - switching to BLE mode");
  rtcBleMagic = BLE_BOOT_MAGIC;
  delay(100);
  esp_restart();
}

bool linkUp() { return bleMode ? ble.statusSubscribed() : mqtt.isConnected(); }

void updateButton() {
  int reading = digitalRead(PIN_BUTTON);

  if (reading != lastButtonState) {
    lastDebounceTime = millis();
  }

  if ((millis() - lastDebounceTime) > BTN_DEBOUNCE_DELAY) {
    static int stableState = HIGH;
    if (reading != stableState) {
      stableState = reading;
      if (stableState == LOW) {
        light.setColor(Rgb{
          (uint8_t)(constrain(esp_random() % 256, 0, 255)),
          (uint8_t)(constrain(esp_random() % 256, 0, 255)),
          (uint8_t)(constrain(esp_random() % 256, 0, 255))
        });
      }
    }
  }
  lastButtonState = reading;
}

void publishChanges() {
  uint8_t ch = light.takeChanges();
  if (!ch) return;
  storage.markStateDirty();
  if (!bleMode && !mqtt.isConnected()) return;
  const LightState& s = light.state();

  if (ch && LightController::CH_COLOR) {
    char msg[16];
    snprintf(msg, sizeof(msg), "%u,%u,%u", s.color.r, s.color.g, s.color.b);
    sendStatus(msg, mqtt.topicColorStatus, true);
  }
  if (ch & LightController::CH_BRIGHTNESS) sendStatus(String(s.brightness).c_str(), mqtt.topicBrightnessStatus, true);
  if (ch & LightController::CH_POWER)      sendStatus(s.power ? "ON" : "OFF", mqtt.topicPowerStatus, true);
  if (ch & LightController::CH_MODE)       sendStatus(modeToString(s.mode), mqtt.topicModeStatus);
}

void publishThermal() {
  uint8_t ev = guard.takeEvents();
  if (!ev || !mqtt.isConnected()) return;

  if (ev & ThermalGuard::EV_TEMP_CHANGED) {
    sendStatus(String(guard.temperature()).c_str() , mqtt.topicTemp);
  }
  if (ev & ThermalGuard::EV_ALARM) {
    char msg[64];
    snprintf(msg, sizeof(msg), "%s %f%c", "ALARM TEMP: Temperature is over ", guard.critTemp(), 'C');
    sendStatus(msg, mqtt.topicTempMessage);
  }
  if (ev & ThermalGuard::EV_RECOVERED) {
    sendStatus("Temperature cooled down. All functions are available" , mqtt.topicTempMessage);
  }
  if (ev & ThermalGuard::EV_SENSOR_ERROR) {
    sendStatus("Temperature sensor does not work properly" , mqtt.topicTempMessage);
  }
  if (ev & ThermalGuard::EV_SENSOR_OK) {
    sendStatus("Temperature sensor is working again" , mqtt.topicTempMessage);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUTTON, INPUT_PULLUP);

  storage.begin();

  LightState saved;
  EffectParams savedParams;
  RestorePolicy policy = storage.restorePolicy();

  if (policy != RestorePolicy::None && storage.loadState(saved, savedParams)) {
    LightMode savedMode = saved.mode;
    bool savedPower = saved.power;
    saved.mode = LightMode::None;
    saved.power = true;
    light.restore(saved);

    if (policy == RestorePolicy::Full && savedMode != LightMode::None) {
      savedParams.startAt =  effectNowMs();
      effects.start(savedMode, savedParams);
    }

    if (!savedPower) light.setPower(false);
  }

  light.begin();
  guard.begin();

  router.onPower(handlePowerFromMqtt);
  router.onColor(handleColorFromMqtt);
  router.onBrightness(handleBrightnessFromMqtt);
  router.onMode(handleModeFromMqtt);

  #ifdef CLEAR_NET_ON_BOOT
  storage.clearNetConfig();
  #endif

  NetConfig net;
  hasNetConfig = storage.loadNetConfig(net);
  #ifdef SEED_NET_FROM_SECRETS
  if (!hasNetConfig) {
    seedNetFromSecrets(net);
    storage.saveNetConfig(net);
  }
  #endif

  Serial.printf("IP: %s, Port: %u, name: %s, pass: %s", net.host, net.port, net.user, net.mqttPass);

  bool forceBle = (rtcBleMagic == BLE_BOOT_MAGIC);
  rtcBleMagic = 0;
  bleMode = !hasNetConfig || forceBle;

  if (bleMode) {
    char id[13];
    readDeviceId(id);
    ble.onProvision(handleBleProvision);
    ble.onCommand(handleBleCommand);
    ble.begin(id);
    bleIdleSince = millis();
  } else {
    mqtt.setRouter(&router);
    mqtt.setRoom(storage.roomId());
    mqtt.onRoomChange(handleRoomFromMqtt);
    mqtt.begin(net);
  }
}

void loop() {
  if (bleMode) {
    ble.poll();
    if (ble.clientConnected()) bleIdleSince = millis();
    else if (hasNetConfig && millis() - bleIdleSince > BLE_IDLE_BEFORE_RETRY_MS) {
      Serial.println("BLE idle - retrying WiFi");
      esp_restart();
    }
  } else {
    mqtt.update();
    if (mqtt.offlineMs() > BLE_FALLBACK_AFTER_MS) restartToBle();
  }

  bool up = linkUp();
  if (up && !wasLinkUp) light.markAllChanged();
  wasLinkUp = up;

  guard.update();

  if (light.state().power) {
    updateButton(); 
    effects.update();
  }

  light.update();
  publishChanges();
  publishThermal();
  if (storage.stateDueSave()) storage.saveState(light.state(), effects.currentParams());

  if (restartPending && (int32_t)(millis() - restartAt) >= 0) esp_restart();
  delay(10);
}