#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_mac.h>
#include <esp_system.h>
#include "config/Secrets.h"
#include "storage/Storage.h"
#include "light/LightController.h"
#include "light/Effects.h"
#include "light/Indicator.h"
#include "sensors/ThermalGuard.h"
#include "service/BootManager.h"
#include "service/TimeSync.h"
#include "service/MqttService.h"
#include "service/BleService.h"
#include "service/CommandRouter.h"

/********* Hardware *********/
  // Pins
const uint8_t PIN_RED = 25;
const uint8_t PIN_GREEN = 26; 
const uint8_t PIN_BLUE = 27;
const uint8_t PIN_BUTTON = 21;
const uint8_t PIN_TEMP = 18;

/********* Objects *********/
BootManager boot;
NetConfig net;
LightController light(LightPins(PIN_RED, PIN_GREEN, PIN_BLUE));
ThermalGuard guard(light, PIN_TEMP);
EffectEngine effects(light);
Indicator indicator(light);
Storage storage;
CommandRouter router;
BleService ble;
MqttService mqtt;

#ifndef BLE_FALLBACK_AFTER_MS
#define BLE_FALLBACK_AFTER_MS (5UL * 60UL * 1000UL) 
#endif
#ifndef BLE_IDLE_BEFORE_RETRY_MS
#define BLE_IDLE_BEFORE_RETRY_MS (5UL * 60UL * 1000UL)  
#endif
#ifndef WIFI_RETRY_WINDOW_MS
#define WIFI_RETRY_WINDOW_MS (60UL * 1000UL)
#endif
#ifndef PAIRING_TIMEOUT_MS
#define PAIRING_TIMEOUT_MS (10UL * 60UL * 1000UL)
#endif

/****** Variables *******/
BootMode bootMode = BootMode::Normal;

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
RestartTo pendingTarget = RestartTo::Normal;

static void seedNetFromSecrets(NetConfig& c) {
  strlcpy(c.ssid, WIFI_SSID, sizeof(c.ssid));
  strlcpy(c.wifiPass, WIFI_PASSWORD, sizeof(c.wifiPass));
  strlcpy(c.host, MQTT_BROKER_HOST, sizeof(c.host));
  c.port = MQTT_BROKER_PORT;
  strlcpy(c.user, MQTT_USERNAME, sizeof(c.user));
  strlcpy(c.mqttPass, MQTT_PASSWORD, sizeof(c.mqttPass));
}

static void scheduleRestart(RestartTo t, uint32_t delayMs) {
  pendingTarget = t;
  restartAt = millis() + delayMs;
  restartPending = true;
}

static bool applyBlePolicy(const char* s) {
  bool autoRetry;
  if (strncmp(s, "auto", 4) == 0) autoRetry = true;
  else if (strncmp(s, "manual", 6) == 0) autoRetry = false;
  else return false;

  uint8_t minutes = storage.bleRetryMs() / 60000UL;
  const char* colon = strchr(s, ':');
  if (colon) minutes = constrain(atoi(colon + 1), 1, 60);
  storage.setBlePolicy(autoRetry, minutes);
  return true;
}

void sendStatus(const char* data, const char* topic, bool retained = false) {
  if  (bleMode) { 
    ble.notify(topic, data); 
  } else { 
    mqtt.sendData(data, topic, retained);
  }
}

/****** Handlers *******/
void handleBrightness(uint8_t brightness) { light.setBrightness(brightness); }
void handlePower(bool power) { light.setPower(power); }
void handleColor(uint8_t r, uint8_t g, uint8_t b) { light.setColor(Rgb{r, g, b}); }
void handleIdentify(const BlinkParams& bp) { indicator.blink(bp); }
void handleMode(const ModeCommand& cmd) { 
  if (guard.isCritial() && cmd.mode != LightMode::None) {
    sendStatus("Effect blocked due to critical temperature!", mqtt.topicModeMessage);
    return;
  }
  effects.start(cmd);
}

/****** MQTT handlers *******/
void handleMqttRoom(const char* id) {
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

/****** BLE handlers *******/
void handleBleCommand(const char* name, const char* payload) {
  if (strcmp(name, "retrywifi") == 0) {
    if (hasNetConfig) {
      ble.notify("retrywifi", "ok");
      scheduleRestart(RestartTo::WifiRetry, 500);
    } else {
      ble.notify("retrywifi", "error");
    }
    return;
  }
  if (strcmp(name, "blepolicy") == 0) {
    ble.notify("blepolicy", applyBlePolicy(payload) ? "ok" : "error");
    return;
  }
  router.handle(name, payload);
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
  if (ok) { scheduleRestart(RestartTo::Normal, 2000); }
}

bool autoReturnToWifi() {
  if (!hasNetConfig) return false;
  BleReason r = boot.bleReason();
  return r == BleReason::Pairing || (r == BleReason::Fallback);
}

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

  #ifdef CLEAR_NET_ON_BOOT
  storage.clearNetConfig();
  #endif

  hasNetConfig = storage.loadNetConfig(net);
  #ifdef SEED_NET_FROM_SECRETS
  if (!hasNetConfig) {
    seedNetFromSecrets(net);
    storage.saveNetConfig(net);
  }
  #endif

  boot.setBeforeRestart([](){ storage.saveState(light.state(), effects.currentParams()); });
  bootMode = boot.begin(hasNetConfig);

  LightState saved;
  EffectParams savedParams;
  RestorePolicy policy = boot.softRestart() ? RestorePolicy::Full : storage.restorePolicy();
  if (policy != RestorePolicy::None && storage.loadState(saved, savedParams)) {
    LightMode savedMode = saved.mode;
    bool savedPower = saved.power;
    saved.mode = LightMode::None;
    saved.power = true;
    light.restore(saved);

    if (policy == RestorePolicy::Full && savedMode != LightMode::None) {
      effects.start(savedMode, savedParams);
    }

    if (!savedPower) light.setPower(false);
  }

  light.begin();
  guard.begin();

  router.onPower(handlePower);
  router.onColor(handleColor);
  router.onBrightness(handleBrightness);
  router.onMode(handleMode);
  router.onIdentify(handleIdentify);

  mqtt.setRouter(&router);
  mqtt.setRoom(storage.roomId());
  mqtt.onRoomChange(handleMqttRoom);

  if (bootMode == BootMode::Ble) {
    indicator.blink(boot.bleReason() == BleReason::Fallback ? Blink::BLE_FALLBACK : Blink::BLE_PAIRING);
    ble.onProvision(handleBleProvision);
    ble.onCommand(handleBleCommand);
    ble.begin();
    bleIdleSince = millis();
  } else {
    mqtt.begin(net);
  }
}

void loop() {
  boot.update();

  if (bootMode == BootMode::Ble) {
    ble.poll();
    if (ble.clientConnected()) { 
      bleIdleSince = millis();
    } else {
      uint32_t idle = millis() - bleIdleSince;
      BleReason r = boot.bleReason();
      if (hasNetConfig && r == BleReason::Pairing && idle >= PAIRING_TIMEOUT_MS) {
        boot.restartInto(RestartTo::Normal);
      } 
      else if (hasNetConfig && r == BleReason::Fallback && storage.bleAutoRetry() && idle >= storage.bleRetryMs()) {
        boot.restartInto(RestartTo::Normal);
      }
    }
  } 
  else {
    mqtt.update();
    bool connected = mqtt.isConnected();
    if (connected && !wasMqttConnected) {
      light.markAllChanged();
      bootMode = BootMode::Normal;
      timesync::begin(net.host);
    }
    wasMqttConnected = connected;

    uint32_t limit = (bootMode == BootMode::WifiRetry) ? WIFI_RETRY_WINDOW_MS : BLE_FALLBACK_AFTER_MS;
    if (mqtt.offlineMs() > limit) boot.restartInto(RestartTo::Ble);
  }

  bool up = bleMode ? ble.statusSubscribed() : mqtt.isConnected();
  if (up && !wasLinkUp) light.markAllChanged();
  wasLinkUp = up;

  guard.update();

  if (light.state().power) {
    updateButton(); 
    effects.update();
  }

  indicator.update();
  light.update();
  publishChanges();
  publishThermal();
  if (storage.stateDueSave()) storage.saveState(light.state(), effects.currentParams());

  if (restartPending && (int32_t)(millis() - restartAt) >= 0) boot.restartInto(pendingTarget);
  delay(10);
}