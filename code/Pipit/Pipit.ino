// PIPIT TRACKER for the QuickSpot Walter board, firmware 4.4
//
// Every tracker gets this same file. Nothing personal is written in it.
//   First start:   it invents its own random ID.
//   Pairing:       hold the button 3 seconds. The app and the tracker agree on
//                  a secret key that is never sent. The tracker beeps a code,
//                  you compare it with the app, then press the button once.
//   Factory reset: hold the button 10 seconds. The ID, key and settings go.
// The message format is in docs/APP.md.
//
// How it reaches your app: over Bluetooth when the phone is near. Far away, the
// SIM and the app meet at a free public relay, which only passes on scrambled
// messages. There is no server to run, no account and nothing to set up.
//
// Optional: Lock Screen alerts while the app is closed and the tracker is far
// away. The tracker leaves its alert in your app's iCloud (CloudKit) and Apple
// sends the push. The app passes on your CloudKit key after pairing, so the key
// is never in this file. Until then this part stays off.
//
// This board uses GPS and the cell network in turns, never together. So Pipit
// goes offline for a moment to find itself, then comes back and reports.
// If it has not moved, it skips that and stays online.

#include <WalterModem.h>
#include <PubSubClient.h>
#include <Preferences.h>
#include <Wire.h>
#include <FFat.h>
#include <Update.h>
#include <NimBLEDevice.h>
#include <psa/crypto.h>     // works with ESP32 board package 3.x and 4.x
#include <mbedtls/ssl.h>
#include <mbedtls/version.h>
#include <esp_crt_bundle.h>  // the list of web certificates to trust
#include <esp_random.h>
#include <esp_sleep.h>
#include <esp_task_wdt.h>
#include <driver/rtc_io.h>
#include <sys/time.h>
#include <time.h>

// ==================== PRODUCT DEFAULTS ====================
// The same for every tracker you make. The app can change the first one.
const char DEFAULT_APN[]    = "hologram";           // from your SIM company
const char RELAY[]          = "broker.hivemq.com";  // free public relay, the app uses it too
const uint16_t RELAY_PORT   = 1883;
const char APPLE[]          = "api.apple-cloudkit.com";  // only used once the app sets up push
// Public half of your update key, 130 characters. Empty = updates are off.
const char UPDATE_KEY[]     = "";
// A 2-pin buzzer that only clicks on steady power is passive. See the parts test.
const bool BUZZER_IS_PASSIVE = false;
// ==========================================================

const char FIRMWARE[] = "4.4";

// ---------- Pins (all on the side of the board that has VIN) ----------
#define MOTION_POWER 4   // the motion sensor is fed from this pin, also asleep
#define MOTION_SDA   5
#define MOTION_SCL   6
#define MOTION       7   // INT1
#define LED_R        15
#define LED_G        16
#define LED_B        17
#define BUZZER       18
#define VIBE         8
#define BUTTON       9
#define POWER_OUT    0   // LOW = the "3V3 OUT" pin is on, for buzzer and motor

// ---------- Bluetooth addresses your app looks for ----------
#define BLE_SERVICE "7b1e0001-5c3a-4b8e-9d2f-1a6c4e8b2f10"
#define BLE_COMMAND "7b1e0002-5c3a-4b8e-9d2f-1a6c4e8b2f10"  // app writes here
#define BLE_STATUS  "7b1e0003-5c3a-4b8e-9d2f-1a6c4e8b2f10"  // app reads here
#define BLE_INFO    "7b1e0004-5c3a-4b8e-9d2f-1a6c4e8b2f10"  // app reads here
#define BLE_PAIR    "7b1e0005-5c3a-4b8e-9d2f-1a6c4e8b2f10"  // pairing, both ways
#define BLE_UPDATE  "7b1e0006-5c3a-4b8e-9d2f-1a6c4e8b2f10"  // new firmware
#define BLE_ALERT   "7b1e0007-5c3a-4b8e-9d2f-1a6c4e8b2f10"  // instant alerts, turn on notifications
#define BLE_PAIRING "7b1e0010-5c3a-4b8e-9d2f-1a6c4e8b2f10"  // seen only while pairing

// ---------- Settings the app can change (saved on the board) ----------
struct Config {
  uint32_t reportSec  = 120; // time between positions while moving
  uint32_t findSec    = 45;  // the same in find mode
  uint32_t checkinMin = 60;  // how often it wakes up while asleep
  uint32_t awakeMin   = 5;   // still minutes before it sleeps, 0 = never sleep
  uint32_t sens       = 8;   // motion: 1 = very sensitive, 127 = hard bump
  bool light = true;         // status light on or off
  bool armed = false;        // movement alert
  bool zoneOn = false;       // safe zone
  float zoneLat = 0, zoneLon = 0;
  uint32_t zoneM = 150;      // safe zone radius in metres
  char name[17] = "Pipit";
  char apn[33] = "";         // empty = use the default
} cfg;

// ---------- Who this tracker belongs to ----------
String deviceId;             // random, made on first start
bool owned = false;          // true after pairing
uint8_t key[32];             // the shared secret, only here and in the app

WalterModem modem;

// Lets the MQTT library, and the push below, talk through the cell modem
class CellClient : public Client {
  const int ID;  // the modem's connection number
  uint8_t buf[1500];
  size_t have = 0, used = 0;
  unsigned long lastLook = 0;
 public:
  volatile bool open = false, waiting = false;  // changed by the modem's notices
  explicit CellClient(int id) : ID(id) {}
  int connect(const char *host, uint16_t port) override {
    stop();
    if (!modem.socketConfig(ID, 1, 300, 0, 20, 100) || !modem.socketConfigExtended(ID) ||
        !modem.socketConfigSecure(ID, false)) return 0;
    open = modem.socketDial(ID, WALTER_MODEM_SOCKET_PROTO_TCP, port, host);
    return open;
  }
  int connect(IPAddress ip, uint16_t port) override { return connect(ip.toString().c_str(), port); }
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t *data, size_t n) override {
    if (!open || n > 1500) return 0;
    return modem.socketSend(ID, (uint8_t *)data, n) ? n : 0;
  }
  int available() override {
    if (used < have) return have - used;
    have = used = 0;
    // Look every 3 seconds even without a notice, in case one got lost
    if (!open || (!waiting && millis() - lastLook < 3000)) return 0;
    waiting = false;
    lastLook = millis();
    WalterModemRsp rsp = {};
    if (!modem.socketReceive(ID, buf, sizeof(buf), &rsp)) return 0;
    if (rsp.type != WALTER_MODEM_RSP_DATA_TYPE_SOCKET) return 0;
    have = min((size_t)rsp.data.socketResponse.bytesReceived, sizeof(buf));
    if (have == sizeof(buf)) waiting = true;  // there may be more
    return have;
  }
  int read() override { return available() ? buf[used++] : -1; }
  int read(uint8_t *out, size_t n) override {
    size_t k = min(n, (size_t)available());
    memcpy(out, buf + used, k);
    used += k;
    return k;
  }
  int peek() override { return available() ? buf[used] : -1; }
  void flush() override {}
  void stop() override {
    if (open) modem.socketClose(ID);
    open = waiting = false;
    have = used = 0;
  }
  uint8_t connected() override { return open || used < have; }
  operator bool() override { return open; }
} cell(1), web(2);  // 1 = the relay, 2 = Apple

PubSubClient mqtt(cell);
Preferences prefs;
NimBLECharacteristic *bleStatus = nullptr, *bleInfo = nullptr, *blePair = nullptr, *bleAlert = nullptr;

// Commands arrive from MQTT or Bluetooth and wait here for the main loop
enum Source : uint8_t { FROM_MQTT, FROM_BLE, FROM_PAIRING };
struct Packet { uint16_t len; Source from; uint8_t data[240]; };
QueueHandle_t inbox;

// Where push alerts go, sent by the app once. Empty = push is off.
String pushPath, pushKeyId;
uint8_t pushKey[32];
bool pushOn = false;
const char *pushState = "off";  // off, ready, ok or failed

// These survive deep sleep
RTC_DATA_ATTR float lastLat = 0, lastLon = 0;
RTC_DATA_ATTR uint32_t lastFix = 0;
RTC_DATA_ATTR char lastEvent[12] = "none";
RTC_DATA_ATTR int8_t inZone = -1;      // -1 = not known yet
RTC_DATA_ATTR bool lowBatterySent = false;
RTC_DATA_ATTR bool needFix = true;     // it moved since the last position
RTC_DATA_ATTR uint8_t noFixCount = 0;  // tries in a row without a position

bool hasMotion = false, hasHistory = false;
bool newApn = false;
bool findMode = false, lastOk = true, quickCheckin = false;
volatile bool bleConnected = false, moved = false, pressed = false;
volatile int bleLinks = 0;                     // phones connected right now
volatile bool wantPairing = false, wantReset = false;
volatile int beepLeft = 0, buzzLeft = 0;       // on-off cycles still to do
volatile uint8_t codeToPlay[4] = {0, 0, 0, 0};
volatile bool playCode = false;
volatile unsigned long shakeUntil = 0;         // ignore our own shaking
uint32_t lastCmd = 0, eventId = 0;
uint8_t motionAddr = 0x18;
String topicCmd, topicStatus, topicInfo, topicTrack, topicAlert;
unsigned long lastActive = 0, findStart = 0, findLasts = 0, lastReport = 0;
unsigned long lastAlert = 0, lastTry = 0, sentAt = 0, minAwakeUntil = 0;
unsigned long lastSubscribe = 0, onlineAt = 0, searchFrom = 0;
unsigned long lastLocate = 0, locateEnd = 0;
bool locating = false;
bool locateAsked = false;  // the owner pressed "locate": go now, even with the app open
volatile bool modemReady = false, modemFailed = false;
uint32_t flyHours = 0;
bool reportNow = true, sendInfoNow = true;
RTC_DATA_ATTR bool alertNow = false;           // an alert still to send over the SIM, kept while asleep
RTC_DATA_ATTR volatile bool bleAlertNow = false;  // an alert the nearby phone still needs
RTC_DATA_ATTR bool pushNow = false;            // an alert Apple still has to get, kept while asleep
uint8_t pushTries = 0;
unsigned long lastPush = 0;
unsigned long lastBleCommand = 0;              // someone is using the app right now

void IRAM_ATTR onMotion() { moved = true; }

void rawLed(int r, int g, int b) {  // 0 to 255 each
  analogWrite(LED_R, r);
  analogWrite(LED_G, g);
  analogWrite(LED_B, b);
}

void led(int r, int g, int b) {
  if (cfg.light) rawLed(r, g, b); else rawLed(0, 0, 0);
}

// ---------- Buzzer and vibration ----------
// Runs by itself, so "stop" works at once and the network never delays a beep
void buzzer(bool on) {
  if (BUZZER_IS_PASSIVE && on) { tone(BUZZER, 2700); return; }
  if (BUZZER_IS_PASSIVE) { noTone(BUZZER); pinMode(BUZZER, OUTPUT); }
  digitalWrite(BUZZER, on ? HIGH : LOW);
}

void alertTask(void *) {
  while (true) {
    if (playCode) {  // the pairing code: 3 1 4 2 = three beeps, one beep, ...
      vTaskDelay(pdMS_TO_TICKS(600));
      for (int d = 0; d < 4 && playCode; d++) {
        for (int i = 0; i < codeToPlay[d] && playCode; i++) {
          buzzer(true);  vTaskDelay(pdMS_TO_TICKS(130));
          buzzer(false); vTaskDelay(pdMS_TO_TICKS(170));
        }
        vTaskDelay(pdMS_TO_TICKS(800));
      }
      playCode = false;
      shakeUntil = millis() + 3000;
    }
    bool doBeep = beepLeft > 0, doBuzz = buzzLeft > 0;
    if (!doBeep && !doBuzz) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }
    if (doBeep) { beepLeft = beepLeft - 1; buzzer(true); }
    if (doBuzz) { buzzLeft = buzzLeft - 1; digitalWrite(VIBE, HIGH); }
    vTaskDelay(pdMS_TO_TICKS(300));
    if (doBeep) buzzer(false);
    if (doBuzz) digitalWrite(VIBE, LOW);
    shakeUntil = millis() + 3000;
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}

// ---------- The button ----------
// Tap = tell the app. Hold 3 s = pair (one beep). Hold 10 s = reset (three beeps).
void buttonTask(void *) {
  while (true) {
    vTaskDelay(pdMS_TO_TICKS(20));
    if (digitalRead(BUTTON) == HIGH) continue;
    unsigned long start = millis();
    int step = 0;
    while (digitalRead(BUTTON) == LOW) {
      unsigned long held = millis() - start;
      if (step == 0 && held > 3000)  { step = 1; beepLeft = 1; }
      if (step == 1 && held > 10000) { step = 2; beepLeft = 3; }
      vTaskDelay(pdMS_TO_TICKS(20));
    }
    unsigned long held = millis() - start;
    if (step == 2) wantReset = true;
    else if (step == 1) wantPairing = true;
    else if (held > 40) pressed = true;
  }
}

// ---------- Settings memory ----------
void saveConfig() { prefs.putBytes("cfg", &cfg, sizeof(cfg)); }

bool loadPush() {
  pushPath = prefs.getString("pushPath", "");
  pushKeyId = prefs.getString("pushId", "");
  pushOn = pushPath != "" && pushKeyId != "" && prefs.getBytesLength("pushKey") == 32 &&
           prefs.getBytes("pushKey", pushKey, 32) == 32;
  pushState = pushOn ? "ready" : "off";
  return sendInfoNow = true;
}

void loadConfig() {
  if (prefs.getBytesLength("cfg") == sizeof(cfg)) prefs.getBytes("cfg", &cfg, sizeof(cfg));
  lastCmd = prefs.getUInt("lastCmd", 0);
  eventId = prefs.getUInt("eventId", 0);
  deviceId = prefs.getString("id", "");
  if (deviceId == "") {  // first start ever, or after a factory reset
    uint8_t b[8];
    char text[17];
    esp_fill_random(b, 8);
    for (int i = 0; i < 8; i++) sprintf(text + 2 * i, "%02x", b[i]);
    deviceId = text;
    prefs.putString("id", deviceId);
  }
  loadPush();
  owned = prefs.getBytesLength("key") == 32 && prefs.getBytes("key", key, 32) == 32;
  String base = "pipit/" + deviceId;
  topicCmd = base + "/cmd";
  topicStatus = base + "/status";
  topicInfo = base + "/info";
  topicTrack = base + "/track";
  topicAlert = base + "/alert";
}

void factoryReset() {
  Serial.println("Factory reset");
  prefs.clear();
  FFat.remove("/history.txt");
  FFat.remove("/history_old.txt");
  lastFix = 0;
  needFix = true;
  noFixCount = 0;
  inZone = -1;
  alertNow = bleAlertNow = pushNow = lowBatterySent = false;
  strlcpy(lastEvent, "none", sizeof(lastEvent));
  delay(1500);  // let the beeps finish
  ESP.restart();
}

void newEvent(const char *name) {
  strlcpy(lastEvent, name, sizeof(lastEvent));
  prefs.putUInt("eventId", ++eventId);
  Serial.printf("Event %lu: %s\n", (unsigned long)eventId, name);
  reportNow = alertNow = bleAlertNow = true;
  pushNow = pushOn;
  pushTries = 0;
}

// ---------- Motion sensor (LIS3DH) ----------
void writeReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(motionAddr);
  Wire.write(reg); Wire.write(val);
  Wire.endTransmission();
}

uint8_t readReg(uint8_t reg) {
  Wire.beginTransmission(motionAddr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return 0;
  Wire.requestFrom((int)motionAddr, 1);
  return Wire.available() ? Wire.read() : 0;
}

void setupMotion() {
  for (uint8_t a : {0x18, 0x19}) {  // Adafruit uses 0x18, SparkFun 0x19
    motionAddr = a;
    if (readReg(0x0F) == 0x33) { hasMotion = true; break; }
  }
  if (!hasMotion) return;
  writeReg(0x20, 0x2F);  // 10 Hz, low power, all directions
  writeReg(0x21, 0x01);  // ignore gravity
  writeReg(0x22, 0x40);  // send alerts to the INT1 pin
  writeReg(0x23, 0x00);
  writeReg(0x32, cfg.sens);
  writeReg(0x33, 0x00);
  readReg(0x26);
  writeReg(0x30, 0x2A);
}

// ---------- Crypto helpers (PSA, the same on board package 3.x and 4.x) ----------
psa_key_id_t importKey(psa_key_type_t type, size_t bits, psa_key_usage_t usage, psa_algorithm_t alg,
                       const uint8_t *data, size_t n) {
  psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&a, type);
  if (bits) psa_set_key_bits(&a, bits);
  psa_set_key_usage_flags(&a, usage);
  psa_set_key_algorithm(&a, alg);
  psa_key_id_t id = 0;
  if (psa_import_key(&a, data, n, &id) != PSA_SUCCESS) return 0;
  return id;
}

void sha256(const uint8_t *d, size_t n, uint8_t *out) {
  size_t len;
  psa_hash_compute(PSA_ALG_SHA_256, d, n, out, 32, &len);
}

void hmac(const uint8_t *k, size_t kn, const uint8_t *d, size_t dn, uint8_t *out) {
  psa_key_id_t id = importKey(PSA_KEY_TYPE_HMAC, 0, PSA_KEY_USAGE_SIGN_MESSAGE,
                              PSA_ALG_HMAC(PSA_ALG_SHA_256), k, kn);
  size_t len = 0;
  if (!id || psa_mac_compute(id, PSA_ALG_HMAC(PSA_ALG_SHA_256), d, dn, out, 32, &len) != PSA_SUCCESS)
    memset(out, 0, 32);
  psa_destroy_key(id);
}

// ---------- Encryption (AES-256-GCM) ----------
// Packet = 12-byte nonce + scrambled text + 16-byte tag
size_t encrypt(const char *text, uint8_t *out) {
  size_t n = strlen(text), len = 0;
  esp_fill_random(out, 12);
  psa_key_id_t id = importKey(PSA_KEY_TYPE_AES, 256, PSA_KEY_USAGE_ENCRYPT, PSA_ALG_GCM, key, 32);
  psa_status_t st = id ? psa_aead_encrypt(id, PSA_ALG_GCM, out, 12, nullptr, 0, (const uint8_t *)text, n,
                                          out + 12, n + 16, &len) : PSA_ERROR_INVALID_HANDLE;
  psa_destroy_key(id);
  return st == PSA_SUCCESS ? len + 12 : 0;
}

bool decrypt(const uint8_t *in, size_t len, char *out, size_t max) {
  if (len < 28 || len - 28 >= max) return false;
  size_t n = 0;
  psa_key_id_t id = importKey(PSA_KEY_TYPE_AES, 256, PSA_KEY_USAGE_DECRYPT, PSA_ALG_GCM, key, 32);
  psa_status_t st = id ? psa_aead_decrypt(id, PSA_ALG_GCM, in, 12, nullptr, 0, in + 12, len - 12,
                                          (uint8_t *)out, max - 1, &n) : PSA_ERROR_INVALID_HANDLE;
  psa_destroy_key(id);
  out[st == PSA_SUCCESS ? n : 0] = 0;
  return st == PSA_SUCCESS;
}

// Encrypts a message, sends it over MQTT and leaves a copy for Bluetooth
bool sendMessage(const String &topic, const char *json, bool keep, NimBLECharacteristic *ble) {
  static uint8_t packet[512];
  if (strlen(json) + 28 > sizeof(packet)) return false;
  size_t n = encrypt(json, packet);
  if (!n) return false;
  if (ble) { ble->setValue(packet, n); if (bleConnected) ble->notify(); }  // phones that turned on notifications get it at once
  return mqtt.connected() && mqtt.publish(topic.c_str(), packet, n, keep);
}

// ---------- Commands coming in ----------
void addToInbox(const uint8_t *data, size_t len, Source from) {
  Packet p;
  if (len < 1 || len > sizeof(p.data)) return;
  p.len = len;
  p.from = from;
  memcpy(p.data, data, len);
  xQueueSend(inbox, &p, 0);
}

void onMessage(char *topic, byte *payload, unsigned int length) {
  addToInbox(payload, length, FROM_MQTT);
}

// ---------- Pairing ----------
// 1. app: hello                 tracker: a sealed promise of its key and number
// 2. app: its key and number    tracker: opens the promise
// 3. both work out the same secret and the same 4-digit code
// 4. the tracker beeps the code, the owner checks it and presses the button
// A stranger in the middle would make the two codes differ.
bool pairing = false;
unsigned long pairingEnds = 0;
uint8_t myKey[65], appKey[65], myNonce[16], appNonce[16], newKey[32];
int pairStep = 0;  // 0 waiting, 1 promised, 2 code playing, 3 accepted
psa_key_id_t mySecret = 0;  // this pairing's private key, never leaves the chip

void sayToApp(const uint8_t *data, size_t n) {
  if (blePair) { blePair->setValue(data, n); blePair->notify(); }
}

#ifndef PIPIT_TEST_KEY
bool newPairingKey() {
  psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&a, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
  psa_set_key_bits(&a, 256);
  psa_set_key_usage_flags(&a, PSA_KEY_USAGE_DERIVE);
  psa_set_key_algorithm(&a, PSA_ALG_ECDH);
  return psa_generate_key(&a, &mySecret) == PSA_SUCCESS;
}
#else  // host tests only: a fixed key, to check the guide's test example
bool newPairingKey() {
  uint8_t k[32];
  memset(k, PIPIT_TEST_KEY, 32);
  mySecret = importKey(PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1), 256, PSA_KEY_USAGE_DERIVE, PSA_ALG_ECDH, k, 32);
  return mySecret != 0;
}
#endif

bool finishKeys() {  // step 3
  uint8_t z[32], salt[32], prk[32], text[200];
  size_t zn = 0;  // the key agreement also checks that the app's key is a real P-256 point
  if (!mySecret || psa_raw_key_agreement(PSA_ALG_ECDH, mySecret, appKey, 65, z, 32, &zn) != PSA_SUCCESS || zn != 32)
    return false;

  size_t n = 0;  // everything that was said, in order
  memcpy(text, "pipit-pair-1", 12); n = 12;
  memcpy(text + n, myKey, 65); n += 65;
  memcpy(text + n, myNonce, 16); n += 16;
  memcpy(text + n, appKey, 65); n += 65;
  memcpy(text + n, appNonce, 16); n += 16;
  sha256(text, n, salt);
  hmac(salt, 32, z, 32, prk);  // HKDF-SHA256
  hmac(prk, 32, (const uint8_t *)"pipit owner key\x01", 16, newKey);
  uint8_t code[32];
  hmac(prk, 32, (const uint8_t *)"pipit code\x01", 11, code);
  for (int i = 0; i < 4; i++) codeToPlay[i] = 1 + (code[i] & 3);
  memset(z, 0, 32);
  memset(prk, 0, 32);
  return true;
}

void setAdvertising() {
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  adv->stop();
  NimBLEAdvertisementData main, extra;
  main.setFlags(0x06);
  main.addServiceUUID(NimBLEUUID(pairing ? BLE_PAIRING : BLE_SERVICE));
  extra.setName(owned ? String(cfg.name).c_str() : ("Pipit " + deviceId.substring(12)).c_str());
  adv->setAdvertisementData(main);
  adv->setScanResponseData(extra);
  adv->start();
}

void startPairing() {
  if (owned) {  // only the owner, or a factory reset, can open it again
    Serial.println("Already paired. Hold the button 10 seconds to reset");
    for (int i = 0; i < 3; i++) { rawLed(150, 0, 0); delay(150); rawLed(0, 0, 0); delay(150); }
    return;
  }
  Serial.println("Pairing open for 2 minutes");
  pairing = true;
  pairStep = 0;
  pairingEnds = millis() + 120000;
  lastActive = millis();
  setAdvertising();
}

void stopPairing() {
  pairing = false;
  playCode = false;
  pairStep = 0;
  setAdvertising();
}

void pairMessage(const uint8_t *d, size_t n) {
  if (!pairing) { uint8_t no[1] = {0xF0}; sayToApp(no, 1); return; }  // pairing is closed
  if (d[0] == 0x01 && n == 2) {
    psa_destroy_key(mySecret);
    mySecret = 0;
    size_t len = 0;
    playCode = false;
    pairStep = 0;
    if (!newPairingKey() || psa_export_public_key(mySecret, myKey, 65, &len) != PSA_SUCCESS || len != 65) {
      uint8_t no[1] = {0xF1};
      sayToApp(no, 1);
      return;
    }
    esp_fill_random(myNonce, 16);
#ifdef PIPIT_TEST_KEY
    memset(myNonce, 0x33, 16);
#endif
    uint8_t both[81], out[33] = {0x81};
    memcpy(both, myKey, 65);
    memcpy(both + 65, myNonce, 16);
    sha256(both, 81, out + 1);
    pairStep = 1;
    sayToApp(out, 33);
  } else if (d[0] == 0x02 && n == 82 && pairStep == 1) {
    memcpy(appKey, d + 1, 65);
    memcpy(appNonce, d + 66, 16);
    if (!finishKeys()) { pairStep = 0; uint8_t no[1] = {0xF1}; sayToApp(no, 1); return; }
    uint8_t out[82] = {0x82};
    memcpy(out + 1, myKey, 65);
    memcpy(out + 66, myNonce, 16);
    pairStep = 2;
    pressed = false;
    sayToApp(out, 82);
    playCode = true;
  } else if (d[0] == 0x03 && pairStep == 2) {
    playCode = true;  // "play it again"
  } else if (d[0] == 0x04) {
    playCode = false;  // the owner says the code is wrong
    pairStep = 0;
    Serial.println("Code did not match, pairing stopped");
  }
}

void acceptPairing() {  // the button was pressed after the code
  memcpy(key, newKey, 32);
  prefs.putBytes("key", key, 32);
  lastCmd = 0;
  prefs.putUInt("lastCmd", 0);
  owned = true;
  psa_destroy_key(mySecret);
  mySecret = 0;
  uint8_t out[128] = {0x83};
  char text[64];
  snprintf(text, sizeof(text), "{\"id\":\"%s\",\"fw\":\"%s\"}", deviceId.c_str(), FIRMWARE);
  size_t n = encrypt(text, out + 1);
  if (n) sayToApp(out, n + 1);
  Serial.println("Paired");
  beepLeft = 2;
  rawLed(0, 120, 0);  // green: it worked
  delay(1000);
  stopPairing();
  lastActive = millis();
  minAwakeUntil = millis() + 15UL * 60000;
  reportNow = sendInfoNow = true;
}

// ---------- Firmware updates over Bluetooth ----------
// File = "PIPT", size (4 bytes), signature length (1), signature (72), program.
// It is installed only if your private update key signed it.
// The pieces are written as they arrive. The signature is checked in the main loop,
// because checking it needs more memory than the Bluetooth task has.
volatile bool updating = false, updateReady = false;
uint32_t updateSize = 0, updateGot = 0, headGot = 0;
unsigned long updateLast = 0;
uint8_t head[81];
psa_hash_operation_t updateHash = PSA_HASH_OPERATION_INIT;
SemaphoreHandle_t updateLock;

void stopUpdate(const char *why) {  // call with updateLock held
  if (updating) { Update.abort(); psa_hash_abort(&updateHash); }
  updating = updateReady = false;
  Serial.printf("Update stopped: %s\n", why);
}

bool startUpdate() {
  if (strlen(UPDATE_KEY) != 130) return false;
  xSemaphoreTake(updateLock, portMAX_DELAY);
  if (updating) stopUpdate("started again");
  headGot = updateGot = updateSize = 0;
  updateHash = psa_hash_operation_init();
  bool ok = psa_hash_setup(&updateHash, PSA_ALG_SHA_256) == PSA_SUCCESS;
  updating = ok;
  updateReady = false;
  updateLast = millis();
  xSemaphoreGive(updateLock);
  return ok;
}

// A DER signature (what sign.js makes) turned into the 64 bytes PSA wants
bool derToRaw(const uint8_t *der, size_t n, uint8_t *raw) {
  size_t i = 0;
  if (n < 8 || der[i++] != 0x30 || der[i++] != n - 2) return false;
  for (int part = 0; part < 2; part++) {
    if (i + 2 > n || der[i++] != 0x02) return false;
    size_t len = der[i++];
    if (len == 0 || i + len > n) return false;
    const uint8_t *p = der + i;
    i += len;
    while (len > 32 && *p == 0) { p++; len--; }  // drop the sign byte
    if (len > 32) return false;
    memset(raw + part * 32, 0, 32 - len);
    memcpy(raw + part * 32 + 32 - len, p, len);
  }
  return i == n;
}

bool signatureIsGood(const uint8_t *hash) {
  uint8_t pub[65], sig[64];
  for (int i = 0; i < 65; i++) {
    char b[3] = {UPDATE_KEY[2 * i], UPDATE_KEY[2 * i + 1], 0};
    pub[i] = strtoul(b, nullptr, 16);
  }
  if (head[8] > 72 || !derToRaw(head + 9, head[8], sig)) return false;
  psa_key_id_t id = importKey(PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1), 256, PSA_KEY_USAGE_VERIFY_HASH,
                              PSA_ALG_ECDSA(PSA_ALG_SHA_256), pub, 65);
  bool good = id && psa_verify_hash(id, PSA_ALG_ECDSA(PSA_ALG_SHA_256), hash, 32, sig, 64) == PSA_SUCCESS;
  psa_destroy_key(id);
  return good;
}

void updateChunk(const uint8_t *d, size_t n) {  // runs in the Bluetooth task
  xSemaphoreTake(updateLock, portMAX_DELAY);
  if (!updating || updateReady) { xSemaphoreGive(updateLock); return; }
  updateLast = millis();
  while (n && headGot < 81) { head[headGot++] = *d++; n--; }
  if (headGot == 81 && !updateSize) {
    memcpy(&updateSize, head + 4, 4);
    if (memcmp(head, "PIPT", 4) || !updateSize || !Update.begin(updateSize)) stopUpdate("not a Pipit update");
  }
  if (updating && headGot == 81 && n) {
    if (updateGot + n > updateSize) stopUpdate("too long");
    else if (psa_hash_update(&updateHash, d, n) != PSA_SUCCESS || Update.write((uint8_t *)d, n) != n) stopUpdate("could not write");
    else if ((updateGot += n) == updateSize) updateReady = true;  // the main loop finishes it
  }
  xSemaphoreGive(updateLock);
}

void checkUpdate() {  // main loop, while updating
  xSemaphoreTake(updateLock, portMAX_DELAY);
  if (updating && !updateReady && millis() - updateLast > 60000) stopUpdate("no data for a minute");
  if (!updateReady) { xSemaphoreGive(updateLock); return; }
  uint8_t hash[32];
  size_t len = 0;
  bool good = psa_hash_finish(&updateHash, hash, 32, &len) == PSA_SUCCESS && signatureIsGood(hash);
  bool done = good && Update.end();
  if (!good) Update.abort();
  if (!done) {
    updating = updateReady = false;
    Serial.printf("Update stopped: %s\n", good ? "could not finish" : "wrong signature");
  }
  xSemaphoreGive(updateLock);
  if (!done) { lastOk = false; reportNow = true; return; }
  Serial.println("Update installed, restarting");
  delay(1500);
  ESP.restart();
}

// ---------- Bluetooth ----------
class CommandCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &) override {
    NimBLEAttValue v = c->getValue();
    addToInbox(v.data(), v.size(), FROM_BLE);
  }
};
class PairCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &) override {
    NimBLEAttValue v = c->getValue();
    addToInbox(v.data(), v.size(), FROM_PAIRING);
  }
};
class UpdateCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &) override {
    NimBLEAttValue v = c->getValue();
    updateChunk(v.data(), v.size());
  }
};
class AlertCallbacks : public NimBLECharacteristicCallbacks {
  // The phone just came back: send the newest alert again. The app skips an eventId it has seen.
  void onSubscribe(NimBLECharacteristic *, NimBLEConnInfo &, uint16_t on) override { if (on) bleAlertNow = true; }
};
class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *, NimBLEConnInfo &) override { bleConnected = ++bleLinks > 0; }
  void onDisconnect(NimBLEServer *, NimBLEConnInfo &, int) override {
    if (bleLinks > 0) bleLinks--;
    bleConnected = bleLinks > 0;  // another phone may still be connected
    xSemaphoreTake(updateLock, portMAX_DELAY);
    if (updating && !updateReady) stopUpdate("phone left");
    xSemaphoreGive(updateLock);
    NimBLEDevice::startAdvertising();
  }
};

void startBluetooth() {
  NimBLEDevice::init("Pipit");
  NimBLEDevice::setMTU(517);
  NimBLEServer *server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());
  NimBLEService *service = server->createService(BLE_SERVICE);
  service->createCharacteristic(BLE_COMMAND, NIMBLE_PROPERTY::WRITE)->setCallbacks(new CommandCallbacks());
  service->createCharacteristic(BLE_UPDATE, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR)->setCallbacks(new UpdateCallbacks());
  blePair = service->createCharacteristic(BLE_PAIR, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  blePair->setCallbacks(new PairCallbacks());
  bleStatus = service->createCharacteristic(BLE_STATUS, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  bleInfo = service->createCharacteristic(BLE_INFO, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  bleAlert = service->createCharacteristic(BLE_ALERT, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  bleAlert->setCallbacks(new AlertCallbacks());
  server->start();
  setAdvertising();
}

// ---------- Cell network ----------
WMGNSSFixEvent newFix = {};
volatile bool gotFix = false, gotHelp = false;

void onSocket(WMSocketEventType what, const WMSocketEventData *data, void *) {
  CellClient &c = data->conn_id == 2 ? web : cell;
  if (what == WALTER_MODEM_SOCKET_EVENT_RING) c.waiting = true;
  if (what == WALTER_MODEM_SOCKET_EVENT_DISCONNECTED) c.open = false;
}

void onGps(WMGNSSEventType what, const WMGNSSEventData *data, void *) {
  if (what == WALTER_MODEM_GNSS_EVENT_FIX) {
    if (!gotFix) { memcpy(&newFix, &data->gnssfix, sizeof(newFix)); gotFix = true; }
  } else if (what == WALTER_MODEM_GNSS_EVENT_ASSISTANCE) gotHelp = true;
}

bool registered() {
  WalterModemNetworkRegState st = modem.getNetworkRegState();
  return st == WALTER_MODEM_NETWORK_REG_REGISTERED_HOME || st == WALTER_MODEM_NETWORK_REG_REGISTERED_ROAMING;
}

void setAccessPoint() {
  modem.setOpState(WALTER_MODEM_OPSTATE_NO_RF);
  modem.definePDPContext(1, cfg.apn[0] ? cfg.apn : DEFAULT_APN);
}

// Runs on the side, so pairing never has to wait for the modem
void startModem(void *) {
  Serial.println("Starting modem...");
  if (!modem.begin(&Serial2)) { Serial.println("Modem did not answer"); modemFailed = true; vTaskDelete(nullptr); }
  modem.setSocketEventHandler(onSocket);
  modem.setGNSSEventHandler(onGps);
  WalterModemRsp rsp = {};
  if (modem.getRAT(&rsp) && rsp.data.rat != WALTER_MODEM_RAT_LTEM) modem.setRAT(WALTER_MODEM_RAT_LTEM);
  modem.configVoltageMonitor(WALTER_MODEM_VOLTAGE_MONITOR_MODE_ACTIVE);
  modem.gnssConfig();
  setAccessPoint();
  modemReady = true;
  vTaskDelete(nullptr);
}

void subscribeToCommands() {
  mqtt.subscribe(topicCmd.c_str(), 1);
  lastSubscribe = millis();
  for (int i = 0; i < 40; i++) { mqtt.loop(); delay(50); }  // let the answer arrive
}

void radioOff() {
  mqtt.disconnect();
  cell.stop();
  web.stop();
  modem.setOpState(WALTER_MODEM_OPSTATE_MINIMUM);
  searchFrom = 0;
}

void keepOnline() {
  if (mqtt.connected()) {
    mqtt.loop();
    // Asking again makes the relay repeat a command that got lost on the way
    if (millis() - lastSubscribe > 60000) subscribeToCommands();
    searchFrom = 0;
    return;
  }
  if (lastTry && millis() - lastTry < 3000) return;
  lastTry = millis();
  if (!registered()) {
    if (!searchFrom || millis() - searchFrom > 300000) {  // start, or start again after 5 minutes
      Serial.println("Looking for network...");
      searchFrom = millis();
      modem.setOpState(WALTER_MODEM_OPSTATE_FULL);
      modem.setNetworkSelectionMode(WALTER_MODEM_NETWORK_SEL_MODE_AUTOMATIC);
    }
    return;
  }
  if (!mqtt.connect(deviceId.c_str())) { Serial.println("Relay not reachable"); return; }
  Serial.println("Online");
  onlineAt = millis();
  subscribeToCommands();
  reportNow = sendInfoNow = true;
}

// ---------- Battery and safe zone ----------
int battery() {  // a rough percentage: the modem measures in steps of 0.1 volt
  static int last = -1;
  WalterModemRsp rsp = {};
  if (!modemReady || !modem.getVoltage(&rsp) || rsp.type != WALTER_MODEM_RSP_DATA_TYPE_VOLTAGE) return last;
  int v = rsp.data.voltage.voltage;  // 38 = 3.8 volts
  const uint8_t percent[] = {3, 10, 20, 45, 65, 80, 90, 100};  // 3.5 to 4.2 volts
  if (v > 0) last = percent[constrain(v, 35, 42) - 35];
  return last;
}

float metresBetween(float lat1, float lon1, float lat2, float lon2) {
  float x = radians(lon2 - lon1) * cosf(radians((lat1 + lat2) / 2));
  float y = radians(lat2 - lat1);
  return sqrtf(x * x + y * y) * 6371000;
}

void checkZone() {
  if (!cfg.zoneOn) return;
  float m = metresBetween(lastLat, lastLon, cfg.zoneLat, cfg.zoneLon);
  // 25 m of slack, so GPS wobble at the edge does not cause false alerts
  if (inZone != 0 && m > cfg.zoneM + 25) {
    if (inZone == 1) newEvent("leftZone");
    inZone = 0;
  } else if (inZone != 1 && m < cfg.zoneM) {
    if (inZone == 0) newEvent("backInZone");
    inZone = 1;
  }
}

// ---------- Finding the position ----------
bool pushFirst();
unsigned long locateStart = 0;
float lastSpeed = 0, lastAcc = 0;
int lastSats = 0;

// Fresh satellite timetables, over the cell network. They make GPS much faster.
void getGpsHelp() {
  WalterModemRsp rsp = {};
  if (!modem.gnssGetAssistanceStatus(&rsp) || rsp.type != WALTER_MODEM_RSP_DATA_TYPE_GNSS_ASSISTANCE_DATA) return;
  for (WMGNSSAssistanceType kind : {WALTER_MODEM_GNSS_ASSISTANCE_TYPE_ALMANAC, WALTER_MODEM_GNSS_ASSISTANCE_TYPE_REALTIME_EPHEMERIS}) {
    const WMGNSSAssistance &a = rsp.data.gnssAssistance[kind];
    if (a.available && a.timeToUpdate > 0) continue;
    gotHelp = false;
    if (!modem.gnssUpdateAssistance(kind)) continue;
    for (int i = 0; i < 200 && !gotHelp; i++) { mqtt.loop(); delay(100); }
  }
}

void startLocating() {
  locateAsked = false;
  getGpsHelp();
  radioOff();
  Serial.println("Looking for GPS...");
  gotFix = false;
  needFix = false;  // any movement from now on asks for a new one
  locating = modem.gnssPerformAction();
  locateStart = lastLocate = millis();
  if (!locating) needFix = true;
}

void savePosition() {
  if (!hasHistory) return;
  File f = FFat.open("/history.txt", FILE_APPEND);
  size_t size = 0;
  if (f) {
    f.printf("%lu,%.6f,%.6f\n", (unsigned long)lastFix, lastLat, lastLon);
    size = f.size();
    f.close();
  }
  if (size > 4000000) {  // start a new file, keep one old one
    FFat.remove("/history_old.txt");
    FFat.rename("/history.txt", "/history_old.txt");
  }
}

void checkGps() {
  bool stop = false;
  if (gotFix) {
    if (newFix.estimatedConfidence > 0 && newFix.estimatedConfidence <= 100 && newFix.timestamp > 1700000000) {
      lastLat = newFix.latitude;
      lastLon = newFix.longitude;
      lastFix = newFix.timestamp;
      lastAcc = newFix.estimatedConfidence;
      lastSpeed = hypot(newFix.northSpeed, newFix.eastSpeed) * 3.6;  // km/h
      lastSats = newFix.satCount;
      noFixCount = 0;
      Serial.printf("GPS found, good to %.0f m\n", lastAcc);
      savePosition();
      checkZone();
      stop = true;
    } else {  // too vague, ask again
      gotFix = false;
      modem.gnssPerformAction();
    }
  }
  if (!stop && millis() - locateStart > (lastFix ? 75000UL : 180000UL)) {
    Serial.println("No GPS here");
    modem.gnssPerformAction(WALTER_MODEM_GNSS_ACTION_CANCEL);
    needFix = true;
    if (noFixCount < 4) noFixCount++;
    stop = true;
  }
  if (!stop) return;
  locating = false;
  lastTry = 0;
  reportNow = true;
  locateEnd = lastLocate = millis();
}

// The app may stay connected in the background, so only recent commands count
bool appInUse() { return bleConnected && lastBleCommand && millis() - lastBleCommand < 60000; }

bool timeToLocate() {
  if (!needFix || locating || updating) return false;
  if (pushFirst() && registered()) return false;  // the alert goes first
  if (locateAsked) return !reportNow;  // send the answer to the command first
  if (appInUse()) return false;
  // Stay online a moment first, so waiting commands and alerts get through
  if (mqtt.connected() ? millis() - onlineAt < 8000 : millis() - locateEnd < 120000) return false;
  if (!lastLocate) return true;
  // Indoors there is no GPS, so wait longer after every miss: 2x, 4x, 8x, 16x
  uint32_t every = findMode ? cfg.findSec : cfg.reportSec << noFixCount;
  return millis() - lastLocate > every * 1000UL;
}

// ---------- Messages going out ----------
void alertText(char *json, size_t max) {
  snprintf(json, max, "{\"event\":\"%s\",\"eventId\":%lu,\"t\":%lu}", lastEvent,
           (unsigned long)eventId, (unsigned long)lastFix);
}

// Straight to a nearby phone. Works without cell signal, and while looking for GPS.
void sendBleAlert() {
  bleAlertNow = false;
  if (!strcmp(lastEvent, "none")) return;
  char json[100];
  uint8_t packet[128];
  alertText(json, sizeof(json));
  size_t n = encrypt(json, packet);
  if (!n) return;
  bleAlert->setValue(packet, n);
  bleAlert->notify();
}

void sendStatus(const char *state) {
  int batt = battery();
  if (batt > 25) lowBatterySent = false;
  if (batt >= 0 && batt < 15 && !lowBatterySent) {
    lowBatterySent = true;
    newEvent("lowBattery");
  }

  WalterModemRsp rsp = {};
  int signal = modemReady && modem.getRSSI(&rsp) && rsp.type == WALTER_MODEM_RSP_DATA_TYPE_RSSI ? rsp.data.rssi : 0;
  bool fix = lastFix && !needFix;  // false = it moved after this position
  char json[400];
  snprintf(json, sizeof(json),
           "{\"v\":3,\"state\":\"%s\",\"lat\":%.6f,\"lon\":%.6f,\"t\":%lu,\"fix\":%s,\"acc\":%.0f,"
           "\"speed\":%.1f,\"sats\":%d,\"batt\":%d,\"signal\":%d,"
           "\"event\":\"%s\",\"eventId\":%lu,\"armed\":%s,\"cmd\":%lu,\"ok\":%s}",
           state, lastLat, lastLon, (unsigned long)lastFix, fix ? "true" : "false", lastAcc,
           lastSpeed, lastSats, batt, signal,
           lastEvent, (unsigned long)eventId, cfg.armed ? "true" : "false",
           (unsigned long)lastCmd, lastOk ? "true" : "false");
  bool sent = sendMessage(topicStatus, json, true, bleStatus);
  Serial.printf("%s %s\n", sent ? "Sent:" : "Not sent (offline):", json);
  if (sent) sentAt = millis();
  if (alertNow && mqtt.connected()) {  // a short copy, just the event
    alertText(json, sizeof(json));
    if (sendMessage(topicAlert, json, false, nullptr)) alertNow = false;  // else try again next time
  }

  bool up = mqtt.connected();
  if (batt >= 0 && batt < 15) led(120, 0, 0);  // red: low battery
  else if (!up) led(0, 0, 120);               // blue: no network
  else if (!lastFix) led(100, 60, 0);         // yellow: no GPS yet
  else if (findMode) led(90, 0, 90);          // purple: find mode
  else led(0, 70, 0);                         // green: all good
}

void sendInfo() {
  char json[480];
  snprintf(json, sizeof(json),
           "{\"v\":3,\"id\":\"%s\",\"fw\":\"%s\",\"name\":\"%s\",\"report\":%lu,\"findrate\":%lu,"
           "\"checkin\":%lu,\"awake\":%lu,\"sens\":%lu,\"light\":%s,"
           "\"zone\":%s,\"zoneLat\":%.6f,\"zoneLon\":%.6f,\"zoneM\":%lu,"
           "\"motion\":%s,\"history\":%s,\"push\":\"%s\"}",
           deviceId.c_str(), FIRMWARE, cfg.name, (unsigned long)cfg.reportSec, (unsigned long)cfg.findSec,
           (unsigned long)cfg.checkinMin, (unsigned long)cfg.awakeMin, (unsigned long)cfg.sens,
           cfg.light ? "true" : "false", cfg.zoneOn ? "true" : "false",
           cfg.zoneLat, cfg.zoneLon, (unsigned long)cfg.zoneM,
           hasMotion ? "true" : "false", hasHistory ? "true" : "false", pushState);
  sendMessage(topicInfo, json, true, bleInfo);
}

// ---------- Lock Screen alerts through Apple ----------
// The tracker saves one small record in your app's iCloud database, and Apple
// sends the push to your iPhone. The alert inside is scrambled, like every other
// message. The request is signed with your CloudKit key, which never leaves here.
String base64(const uint8_t *d, size_t n) {
  const char *abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  String out;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = d[i] << 16 | (i + 1 < n ? d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
    out += abc[v >> 18 & 63];
    out += abc[v >> 12 & 63];
    out += i + 1 < n ? abc[v >> 6 & 63] : '=';
    out += i + 2 < n ? abc[v & 63] : '=';
  }
  return out;
}

// Signs with the CloudKit key, in the DER form Apple wants. Returns the length.
size_t signForApple(const String &text, uint8_t *der) {
  uint8_t hash[32], raw[64];
  size_t len = 0;
  sha256((const uint8_t *)text.c_str(), text.length(), hash);
  psa_key_id_t id = importKey(PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1), 256, PSA_KEY_USAGE_SIGN_HASH,
                              PSA_ALG_ECDSA(PSA_ALG_SHA_256), pushKey, 32);
  bool ok = id && psa_sign_hash(id, PSA_ALG_ECDSA(PSA_ALG_SHA_256), hash, 32, raw, 64, &len) == PSA_SUCCESS;
  psa_destroy_key(id);
  if (!ok || len != 64) return 0;
  size_t n = 2;
  for (int part = 0; part < 2; part++) {
    const uint8_t *p = raw + 32 * part;
    int k = 32;
    while (k > 1 && !*p) { p++; k--; }  // no zeros in front
    bool pad = *p & 0x80;               // but one if the number would look negative
    der[n++] = 0x02;
    der[n++] = k + pad;
    if (pad) der[n++] = 0;
    memcpy(der + n, p, k);
    n += k;
  }
  der[0] = 0x30;
  der[1] = n - 2;
  return n;
}

int webSend(void *, const unsigned char *d, size_t n) {
  if (!web.connected()) return MBEDTLS_ERR_SSL_CONN_EOF;
  size_t sent = web.write(d, min(n, (size_t)1400));
  return sent ? (int)sent : MBEDTLS_ERR_SSL_CONN_EOF;
}

int webReceive(void *, unsigned char *d, size_t n) {
  if (web.available()) return web.read(d, n);
  return web.connected() ? MBEDTLS_ERR_SSL_WANT_READ : 0;
}

#if MBEDTLS_VERSION_MAJOR < 4  // newer versions bring their own
int webRandom(void *, unsigned char *d, size_t n) { esp_fill_random(d, n); return 0; }
#endif

bool isComplete(const String &answer) {  // the headers, then as many bytes as they promise
  int body = answer.indexOf("\r\n\r\n"), at = answer.indexOf("Content-Length: ");
  return body > 0 && at > 0 && at < body && (int)answer.length() >= body + 4 + answer.substring(at + 16, body).toInt();
}

// Sends one web request to Apple and reads the answer. Gives up after 45 seconds.
bool askApple(const String &request, String &answer) {
  mbedtls_ssl_context ssl;
  mbedtls_ssl_config conf;
  mbedtls_ssl_init(&ssl);
  mbedtls_ssl_config_init(&conf);
  unsigned long start = millis();
  auto again = [&](int r) {  // not ready yet: wait a moment, unless time is up
    if ((r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) || millis() - start > 45000) return false;
    delay(20);
    return true;
  };
  answer = "";
  int r = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
  if (!r) {
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);  // only talk to the real Apple
#if MBEDTLS_VERSION_MAJOR < 4
    mbedtls_ssl_conf_rng(&conf, webRandom, nullptr);
#endif
    r = esp_crt_bundle_attach(&conf);
  }
  if (!r) r = mbedtls_ssl_setup(&ssl, &conf);
  if (!r) r = mbedtls_ssl_set_hostname(&ssl, APPLE);
  if (!r) {
    mbedtls_ssl_set_bio(&ssl, nullptr, webSend, webReceive, nullptr);
    r = web.connect(APPLE, 443) ? 0 : -1;
  }
  if (!r) while ((r = mbedtls_ssl_handshake(&ssl)) && again(r)) {}
  size_t sent = 0;
  while (r >= 0 && sent < request.length()) {
    r = mbedtls_ssl_write(&ssl, (const uint8_t *)request.c_str() + sent, request.length() - sent);
    if (r > 0) sent += r;
    else if (again(r)) r = 0;
    else break;
  }
  if (r > 0) {
    uint8_t part[256];
    while (answer.length() < 4000 && !isComplete(answer)) {
      r = mbedtls_ssl_read(&ssl, part, sizeof(part) - 1);
      if (r > 0) { part[r] = 0; answer += (const char *)part; }
      else if (!again(r)) break;
    }
  }
  if (answer == "") Serial.printf("Apple not reachable (%d)\n", r);
  web.stop();
  mbedtls_ssl_free(&ssl);
  mbedtls_ssl_config_free(&conf);
  return answer.startsWith("HTTP/1.1 ");
}

// Apple only accepts a request with the right time, and its answers say what time it is
bool setClock(const String &answer) {
  int at = answer.indexOf("\r\nDate: ");
  char month[4];
  int d, y, h, m, s;
  if (at < 0 || sscanf(answer.c_str() + at + 8, "%*3s, %d %3s %d %d:%d:%d", &d, month, &y, &h, &m, &s) != 6) return false;
  const char *names = "JanFebMarAprMayJunJulAugSepOctNovDec", *found = strstr(names, month);
  if (!found || y < 2026) return false;
  int mon = (found - names) / 3 + 1;
  // Days since 1970, counting years from March
  int yy = mon <= 2 ? y - 1 : y;
  long days = 365L * yy + yy / 4 - yy / 100 + yy / 400 + (153 * (mon + (mon > 2 ? -3 : 9)) + 2) / 5 + d - 1 - 719468;
  timeval now = {(time_t)(days * 86400LL + h * 3600 + m * 60 + s), 0};
  long off = labs((long)(time(nullptr) - now.tv_sec));
  settimeofday(&now, nullptr);
  return off > 60;  // true = the clock was wrong, so asking again makes sense
}

void sendPush() {
  lastPush = millis();
  if (pushTries < 200) pushTries++;
  char json[100];
  uint8_t packet[128], hash[32], der[80];
  alertText(json, sizeof(json));
  size_t n = encrypt(json, packet);
  if (!n) return;
  // The record's name has the event number, so sending it twice still gives one alert
  String body = "{\"operations\":[{\"operationType\":\"create\",\"record\":{\"recordType\":\"PipitAlert\",\"recordName\":\"" +
                deviceId + "-" + String(eventId) + "\",\"fields\":{\"tracker\":{\"value\":\"" + deviceId +
                "\"},\"m\":{\"value\":\"" + base64(packet, n) + "\"}}}}]}";
  sha256((const uint8_t *)body.c_str(), body.length(), hash);
  String answer;
  for (int go = 0; go < 2; go++) {
    char date[24];
    time_t now = time(nullptr);
    struct tm t;
    gmtime_r(&now, &t);
    strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%SZ", &t);
    n = signForApple(String(date) + ":" + base64(hash, 32) + ":" + pushPath, der);
    if (!n) return;
    String request = "POST " + pushPath + " HTTP/1.1\r\nHost: " + APPLE + "\r\nContent-Type: application/json" +
                     "\r\nX-Apple-CloudKit-Request-KeyID: " + pushKeyId +
                     "\r\nX-Apple-CloudKit-Request-ISO8601Date: " + date +
                     "\r\nX-Apple-CloudKit-Request-SignatureV1: " + base64(der, n) +
                     "\r\nContent-Length: " + String(body.length()) + "\r\n\r\n" + body;
    if (!askApple(request, answer)) return;  // no answer: try again later
    bool wrongClock = setClock(answer);
    if (answer.substring(9, 12) != "401" || !wrongClock) break;
  }
  int code = answer.substring(9, 12).toInt();
  bool refused = answer.indexOf("serverErrorCode") >= 0;
  // "Already there" means an earlier try did arrive
  bool sent = code == 200 && (!refused || answer.indexOf("already exists") >= 0 || answer.indexOf("\"CONFLICT\"") >= 0);
  if (!sent && (code >= 500 || code == 429 || answer.indexOf("retryAfter") >= 0)) return;  // Apple is busy: try again later
  pushNow = false;
  const char *state = sent ? "ok" : "failed";
  if (strcmp(state, pushState)) { pushState = state; sendInfoNow = true; }  // the app can show it
  if (sent) Serial.println("Push handed to Apple");
  else {
    int at = answer.indexOf("serverErrorCode");
    Serial.printf("Apple refused the push: %d %s\n", code, at < 0 ? "" : answer.substring(at + 15, at + 60).c_str());
  }
}

// Three quick tries hold up GPS and sleep. After that it tries every 10 minutes and at each check-in.
bool pushFirst() { return pushNow && pushTries < 3; }
bool timeToPush() {
  if (!pushNow || !registered()) return false;
  return !lastPush || millis() - lastPush > (pushTries < 3 ? 15000UL : 600000UL);
}

// The app's setup, over Bluetooth only: "push CONTAINER development" or "push CONTAINER production",
// then "pushkey KEY_ID KEY". KEY is the private key as 64 hex characters.
bool setPush(const char *value) {
  if (!strcmp(value, "off")) {
    for (const char *k : {"pushPath", "pushId", "pushKey"}) prefs.remove(k);
    memset(pushKey, 0, 32);
    pushOn = pushNow = false;
    pushState = "off";
    return sendInfoNow = true;
  }
  char box[81], kind[12];
  if (sscanf(value, "%80s %11s", box, kind) != 2 || strncmp(box, "iCloud.", 7)) return false;
  if (strcmp(kind, "development") && strcmp(kind, "production")) return false;
  for (const char *p = box; *p; p++) if (!isalnum((uint8_t)*p) && !strchr(".-_", *p)) return false;
  prefs.putString("pushPath", "/database/1/" + String(box) + "/" + kind + "/public/records/modify");
  return loadPush();
}

bool setPushKey(const char *value) {
  const char *hex = strchr(value, ' ');
  uint8_t k[32];
  if (!hex || hex - value < 8 || hex - value > 64 || strlen(++hex) != 64) return false;
  for (const char *p = value; *p; p++) if (!isalnum((uint8_t)*p) && p != hex - 1) return false;
  for (int i = 0; i < 32; i++) {
    char b[3] = {hex[2 * i], hex[2 * i + 1], 0};
    if (!isxdigit((uint8_t)b[0]) || !isxdigit((uint8_t)b[1])) return false;
    k[i] = strtoul(b, nullptr, 16);
  }
  psa_key_id_t id = importKey(PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1), 256, PSA_KEY_USAGE_SIGN_HASH,
                              PSA_ALG_ECDSA(PSA_ALG_SHA_256), k, 32);
  if (!id) return false;  // not a real P-256 key
  psa_destroy_key(id);
  prefs.putString("pushId", String(value).substring(0, hex - 1 - value));
  prefs.putBytes("pushKey", k, 32);
  memset(k, 0, 32);
  return loadPush();
}

// Sends saved positions, 10 at a time
bool sendHistory(int hours) {
  if (!hasHistory || !mqtt.connected()) return false;
  File f = FFat.open("/history.txt");
  if (!f) return false;
  if (f.size() > 200000) {              // only look at the newest part
    f.seek(f.size() - 200000);
    f.readStringUntil('\n');
  }
  uint32_t from = lastFix > hours * 3600UL ? lastFix - hours * 3600UL : 0;
  String points;
  int count = 0, part = 0;
  bool ok = true;
  while (ok) {
    String line = f.available() ? f.readStringUntil('\n') : String("");
    line.trim();
    bool end = !f.available();
    if (line.length() && strtoul(line.c_str(), nullptr, 10) >= from) {
      if (count++) points += ",";
      points += "[" + line + "]";
    }
    if (count == 10 || end) {
      String json = "{\"cmd\":" + String(lastCmd) + ",\"part\":" + String(part++) +
                    ",\"last\":" + (end ? "true" : "false") + ",\"points\":[" + points + "]}";
      ok = sendMessage(topicTrack, json.c_str(), false, nullptr);
      mqtt.loop();
      esp_task_wdt_reset();
      points = "";
      count = 0;
    }
    if (end) break;
  }
  f.close();
  return ok;
}

// ---------- Doing what the app asks ----------
void setFind(bool on, uint32_t minutes = 30) {
  findMode = on;
  findStart = millis();
  findLasts = minutes * 60000UL;
  noFixCount = 0;
  if (on) { needFix = true; lastLocate = 0; }
}

// Changes a setting only if the number makes sense
bool change(uint32_t &setting, const char *value, long low, long high) {
  char *end;
  long n = strtol(value, &end, 10);
  if (end == value || *end || n < low || n > high) return false;
  setting = n;
  saveConfig();
  sendInfoNow = true;
  return true;
}

bool setSwitch(bool &setting, bool on) {
  setting = on;
  saveConfig();
  sendInfoNow = true;
  return true;
}

Source commandFrom = FROM_MQTT;  // the command that is running came this way

// One command: a word, sometimes followed by a value
bool runCommand(const char *word, const char *value) {
  String c = word;
  uint32_t n = 0;
  bool hasNumber = *value >= '0' && *value <= '9';
  if (hasNumber) n = strtoul(value, nullptr, 10);

  if (c == "beep") { beepLeft = constrain(hasNumber ? n : 9, 1, 60) * 2; return true; }
  if (c == "buzz") { buzzLeft = constrain(hasNumber ? n : 5, 1, 60) * 2; return true; }
  if (c == "stop") { beepLeft = buzzLeft = 0; return true; }
  if (c == "find") { setFind(true, constrain(hasNumber ? n : 30, 1, 240)); return true; }
  if (c == "normal") { setFind(false); return true; }
  if (c == "arm") return setSwitch(cfg.armed, true);
  if (c == "disarm") return setSwitch(cfg.armed, false);
  if (c == "status") return true;  // a status is sent after every command anyway
  if (c == "locate") { needFix = true; noFixCount = 0; lastLocate = 0; locateAsked = true; return true; }
  if (c == "fly") {  // fly HOURS: radio fully off for a flight, the button ends it
    if (!hasNumber || n < 1 || n > 24) return false;
    flyHours = n;
    return true;
  }
  if (c == "info") { sendInfoNow = true; return true; }
  if (c == "history") return sendHistory(constrain(hasNumber ? n : 24, 1, 720));
  if (c == "report") return change(cfg.reportSec, value, 30, 3600);
  if (c == "findrate") return change(cfg.findSec, value, 30, 300);
  if (c == "checkin") return change(cfg.checkinMin, value, 5, 1440);
  if (c == "awake") return change(cfg.awakeMin, value, 0, 1440);
  if (c == "sens") {
    if (!change(cfg.sens, value, 1, 127)) return false;
    if (hasMotion) writeReg(0x32, cfg.sens);
    return true;
  }
  if (c == "light" && !strcmp(value, "on")) return setSwitch(cfg.light, true);
  if (c == "light" && !strcmp(value, "off")) return setSwitch(cfg.light, false);
  if (c == "zone" && !strcmp(value, "off")) return setSwitch(cfg.zoneOn, false);
  if (c == "zone") {  // zone LAT LON METRES
    float lat, lon;
    unsigned m;
    if (sscanf(value, "%f %f %u", &lat, &lon, &m) != 3) return false;
    if (fabsf(lat) > 90 || fabsf(lon) > 180 || m < 50 || m > 100000) return false;
    cfg.zoneLat = lat; cfg.zoneLon = lon; cfg.zoneM = m;
    inZone = -1;
    return setSwitch(cfg.zoneOn, true);
  }
  if (c == "name") {
    if (!*value || strlen(value) > 16 || strpbrk(value, "\"\\")) return false;
    for (const char *p = value; *p; p++) if ((uint8_t)*p < 0x20) return false;  // no line breaks or tabs
    strlcpy(cfg.name, value, sizeof(cfg.name));
    saveConfig();
    sendInfoNow = true;
    setAdvertising();
    return true;
  }
  if (c == "apn") {
    if (strlen(value) > 32 || strpbrk(value, "\"\\ ")) return false;
    strlcpy(cfg.apn, value, sizeof(cfg.apn));
    saveConfig();
    newApn = true;
    return true;
  }
  if (c == "push" && !strcmp(value, "test")) {  // a real push, to see if it works
    if (pushOn) newEvent("test");
    return pushOn;
  }
  if (c == "push") return commandFrom == FROM_BLE && setPush(value);
  if (c == "pushkey") return commandFrom == FROM_BLE && setPushKey(value);
  if (c == "update") return startUpdate();
  if (c == "forget") { wantReset = true; return true; }
  return false;
}

// A message looks like "1766500000 arm;report 30": the time, then the commands
void checkInbox() {
  Packet p;
  if (xQueueReceive(inbox, &p, 0) != pdTRUE) return;
  if (p.from == FROM_PAIRING) { pairMessage(p.data, p.len); return; }
  if (!owned) return;
  char text[220];
  if (!decrypt(p.data, p.len, text, sizeof(text))) { Serial.println("Wrong key, ignored"); return; }
  char *list = strchr(text, ' ');
  uint32_t t = strtoul(text, nullptr, 10);
  if (list && t == lastCmd) return;  // the relay repeats the newest one, that is normal
  if (!list || t < lastCmd) { Serial.println("Old command, ignored"); return; }
  lastCmd = t;
  prefs.putUInt("lastCmd", lastCmd);
  commandFrom = p.from;
  if (p.from == FROM_BLE) lastBleCommand = millis();

  lastOk = true;
  char *next = nullptr;
  for (char *one = strtok_r(list, ";", &next); one; one = strtok_r(nullptr, ";", &next)) {
    while (*one == ' ') one++;
    char *value = strchr(one, ' ');
    if (value) *value++ = 0;
    bool ok = runCommand(one, value ? value : "");
    Serial.printf("Command %s: %s\n", one, ok ? "done" : "NOT done");
    if (!ok) lastOk = false;
  }
  lastActive = millis();
  quickCheckin = false;
  reportNow = true;
}

// ---------- Sleep ----------
const int HELD[] = {POWER_OUT, BUZZER, VIBE, MOTION_POWER};  // keep their level while asleep

bool timeToSleep() {
  if (appInUse() || pairing || locating || !(modemReady || modemFailed)) return false;
  if (!owned) return millis() - lastActive > 5UL * 60000;  // in its box: the button wakes it
  if (!hasMotion || !cfg.awakeMin || findMode) return false;
  if (beepLeft || buzzLeft || playCode || updating || uxQueueMessagesWaiting(inbox)) return false;
  if (millis() < minAwakeUntil) return false;
  if (needFix && !noFixCount) return false;  // find the resting place first
  if (pushFirst() && millis() - lastActive < 300000) return false;  // the alert goes first, if there is a network
  if (reportNow || (locateEnd && !mqtt.connected() && millis() - locateEnd < 120000)) return false;  // tell the app first
  // Timed check-in: sleep 20 s after a report, or after 3 minutes
  if (quickCheckin) return (sentAt && millis() - sentAt > 20000) || millis() > 180000;
  return millis() - lastActive > cfg.awakeMin * 60000UL;
}

void goToSleep(const char *state, uint32_t seconds, bool feelMotion) {
  if (owned) sendStatus(state);
  mqtt.loop();
  delay(500);
  Serial.printf("Sleeping (%s)\n", state);
  Serial.flush();
  if (owned && modemReady) radioOff();
  buzzer(false);
  digitalWrite(VIBE, LOW);
  for (int pin : {LED_R, LED_G, LED_B}) { ledcDetach(pin); pinMode(pin, OUTPUT); digitalWrite(pin, LOW); }
  digitalWrite(POWER_OUT, HIGH);  // buzzer and motor lose power, so they cannot drain the battery
  for (int pin : HELD) gpio_hold_en((gpio_num_t)pin);
  rtc_gpio_pullup_en((gpio_num_t)BUTTON);
  rtc_gpio_pulldown_dis((gpio_num_t)BUTTON);
  esp_sleep_enable_ext0_wakeup((gpio_num_t)BUTTON, 0);
  if (feelMotion && hasMotion) esp_sleep_enable_ext1_wakeup(1ULL << MOTION, ESP_EXT1_WAKEUP_ANY_HIGH);
  modem.sleep(seconds);  // lets the modem sleep too
}

void sleepAsUsual() {
  if (owned) goToSleep("asleep", cfg.checkinMin * 60, true);
  else goToSleep("box", 30UL * 86400, false);  // new in its box: only the button matters
}

// ---------- Start ----------
SET_LOOP_TASK_STACK_SIZE(16 * 1024);  // a secure web connection needs more than the usual 8 KB

void setup() {
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT
  Serial.setTxTimeoutMs(0);  // never wait for a computer that is not there
#endif
  delay(300);
  Serial.printf("\nTracker %s starting\n", FIRMWARE);
  esp_sleep_wakeup_cause_t why = esp_sleep_get_wakeup_cause();
  if (why == ESP_SLEEP_WAKEUP_EXT1) needFix = true;  // it was moved
  pinMode(BUZZER, OUTPUT); digitalWrite(BUZZER, LOW);
  pinMode(VIBE, OUTPUT);   digitalWrite(VIBE, LOW);
  pinMode(MOTION_POWER, OUTPUT); digitalWrite(MOTION_POWER, HIGH);
  pinMode(POWER_OUT, OUTPUT);    digitalWrite(POWER_OUT, LOW);
  for (int pin : HELD) gpio_hold_dis((gpio_num_t)pin);
  rtc_gpio_deinit((gpio_num_t)BUTTON);
  pinMode(BUTTON, INPUT_PULLUP);
  // A short press woke it up and is already over: count it as a press. A longer
  // hold is still going, and the button task measures it as usual.
  if (why == ESP_SLEEP_WAKEUP_EXT0 && digitalRead(BUTTON) == HIGH) pressed = true;
  rtc_gpio_deinit((gpio_num_t)MOTION);
  pinMode(MOTION, INPUT);

  // Restart by itself if anything gets stuck for 5 minutes
  esp_task_wdt_config_t dog = {};
  dog.timeout_ms = 300000;
  dog.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&dog) != ESP_OK) esp_task_wdt_init(&dog);
  esp_task_wdt_add(NULL);

  prefs.begin("tracker");
  loadConfig();
  Serial.printf("ID %s, %s\n", deviceId.c_str(), owned ? "paired" : "not paired yet");
  if (psa_crypto_init() != PSA_SUCCESS) Serial.println("Crypto did not start");
  updateLock = xSemaphoreCreateMutex();

  inbox = xQueueCreate(8, sizeof(Packet));
  xTaskCreate(alertTask, "alert", 3072, nullptr, 1, nullptr);
  xTaskCreate(buttonTask, "button", 2048, nullptr, 2, nullptr);

  Wire.begin(MOTION_SDA, MOTION_SCL);
  setupMotion();
  hasHistory = FFat.begin(true);  // the first start prepares the memory, about a minute
  Serial.printf("Motion sensor %s, history %s\n", hasMotion ? "OK" : "missing", hasHistory ? "OK" : "missing");

  if (hasMotion) attachInterrupt(MOTION, onMotion, RISING);
  startBluetooth();
  xTaskCreate(startModem, "modem", 8192, nullptr, 1, nullptr);
  mqtt.setServer(RELAY, RELAY_PORT);
  mqtt.setCallback(onMessage);
  mqtt.setBufferSize(640);
  mqtt.setKeepAlive(120);
  mqtt.setSocketTimeout(10);

  if (owned && why == ESP_SLEEP_WAKEUP_EXT1 && cfg.armed) newEvent("movement");
  quickCheckin = why == ESP_SLEEP_WAKEUP_TIMER;
  // The very first network search can be slow, so give it 15 minutes
  if (why == ESP_SLEEP_WAKEUP_UNDEFINED) minAwakeUntil = 15UL * 60000;
  lastActive = millis();
  if (!owned && why == ESP_SLEEP_WAKEUP_UNDEFINED) startPairing();  // new out of the box
}


// ---------- Repeat forever ----------
void loop() {
  esp_task_wdt_reset();
  if (wantReset) factoryReset();
  if (wantPairing) { wantPairing = false; startPairing(); }
  checkInbox();
  if (pairing) {  // nothing else matters while pairing
    int glow = abs((int)(millis() / 4 % 240) - 120);
    rawLed(glow * 2, glow / 3, 0);
    if (pressed) {
      pressed = false;
      if (pairStep == 2 && !playCode) acceptPairing();
    }
    if (pairing && (long)(millis() - pairingEnds) > 0) { Serial.println("Pairing closed"); stopPairing(); }
    delay(15);
    return;
  }
  if (!owned) {
    led(0, 0, 0);
    if (timeToSleep()) sleepAsUsual();
    pressed = false;
    delay(20);
    return;
  }
  if (updating) { checkUpdate(); delay(5); return; }
  if (modemFailed && !appInUse() && !updating && millis() > 600000) ESP.restart();  // try the modem again
  if (newApn && modemReady) { newApn = false; radioOff(); setAccessPoint(); lastTry = 0; modem.setOpState(WALTER_MODEM_OPSTATE_FULL); }
  if (locating) checkGps();
  else if (modemReady) {
    keepOnline();
    if (timeToLocate()) startLocating();
  }

  if (moved) {
    moved = false;
    if (millis() > shakeUntil && !beepLeft && !buzzLeft) {
      lastActive = millis();
      quickCheckin = false;
      needFix = true;
      if (cfg.armed && (!lastAlert || millis() - lastAlert > 60000)) {
        lastAlert = millis();
        newEvent("movement");
      }
    }
  }
  if (pressed) {
    pressed = false;
    lastActive = millis();
    quickCheckin = false;
    needFix = true;
    noFixCount = 0;
    newEvent("button");
  }
  if (bleAlertNow && bleConnected) sendBleAlert();
  if (findMode && millis() - findStart > findLasts) { setFind(false); reportNow = true; }

  if (sendInfoNow && !locating) { sendInfoNow = false; sendInfo(); }
  if (!locating && (reportNow || millis() - lastReport >= (findMode ? cfg.findSec : cfg.reportSec) * 1000)) {
    reportNow = false;
    lastReport = millis();
    sendStatus(findMode ? "find" : "awake");
  }
  if (!locating && timeToPush()) sendPush();
  if (flyHours && !locating && (modemReady || modemFailed)) {
    needFix = true;  // it will wake up somewhere else
    noFixCount = 0;
    goToSleep("flying", flyHours * 3600, false);
  }
  if (timeToSleep()) sleepAsUsual();
  delay(20);
}
