// PIPIT PARTS TEST for the Walter board: checks one part at a time.
// UNPLUG THE BATTERY first: Walter's USB puts 5 volts on the battery wires.
// Open Serial Monitor at 115200, type a letter, press Enter.

#include <WalterModem.h>
#include <Wire.h>

#define MOTION_POWER 4
#define MOTION_SDA   5
#define MOTION_SCL   6
#define MOTION       7
#define LED_R        15
#define LED_G        16
#define LED_B        17
#define BUZZER       18
#define VIBE         8
#define BUTTON       9
#define POWER_OUT    0   // LOW = the "3V3 OUT" pin is on

const char APN[] = "hologram";  // from your SIM company

WalterModem modem;
bool modemOn = false;
volatile bool gotFix = false;
WMGNSSFixEvent fix = {};

void onGps(WMGNSSEventType what, const WMGNSSEventData *data, void *) {
  if (what == WALTER_MODEM_GNSS_EVENT_FIX) { memcpy(&fix, &data->gnssfix, sizeof(fix)); gotFix = true; }
}

void menu() {
  Serial.println("\n--- PIPIT PARTS TEST ---");
  Serial.println("l = light    z = buzzer     v = vibration");
  Serial.println("p = button   s = motion sensor");
  Serial.println("m = SIM and network         g = GPS (after m, outside)");
}

void testMotion() {
  for (uint8_t a : {0x18, 0x19}) {
    Wire.beginTransmission(a);
    Wire.write(0x0F);
    if (Wire.endTransmission(false) != 0) continue;
    Wire.requestFrom((int)a, 1);
    if (Wire.available() && Wire.read() == 0x33) { Serial.println("Motion sensor: OK"); return; }
  }
  Serial.println("Motion sensor: NOT FOUND. Check IO4 to VCC, IO5 to SDA, IO6 to SCL, and GND.");
}

void testBuzzer() {
  Serial.println("Sound 1: steady power...");
  digitalWrite(BUZZER, HIGH); delay(1000); digitalWrite(BUZZER, LOW);
  delay(1000);
  Serial.println("Sound 2: a 2700 Hz tone...");
  tone(BUZZER, 2700); delay(1000); noTone(BUZZER);
  pinMode(BUZZER, OUTPUT); digitalWrite(BUZZER, LOW);
  Serial.println("Sound 1 was a clear beep: leave BUZZER_IS_PASSIVE = false");
  Serial.println("Only sound 2 was a beep:  set   BUZZER_IS_PASSIVE = true");
}

void testButton() {
  Serial.println("Press the button within 10 seconds...");
  for (unsigned long t = millis(); millis() - t < 10000; delay(10))
    if (digitalRead(BUTTON) == LOW) { Serial.println("Button: OK"); return; }
  Serial.println("Button: no press seen. Check IO9 and GND.");
}

bool startModem() {
  if (modemOn) return true;
  if (!modem.begin(&Serial2)) { Serial.println("Modem: did not answer"); return false; }
  modem.setGNSSEventHandler(onGps);
  modem.gnssConfig();
  return modemOn = true;
}

void testNetwork() {
  if (!startModem()) return;
  WalterModemRsp rsp = {};
  if (modem.getRAT(&rsp) && rsp.data.rat != WALTER_MODEM_RAT_LTEM) modem.setRAT(WALTER_MODEM_RAT_LTEM);
  modem.setOpState(WALTER_MODEM_OPSTATE_NO_RF);
  delay(1000);
  Serial.println(modem.getSIMCardID(&rsp) ? "SIM: OK" : "SIM: NOT FOUND. Check that it is pushed in.");
  modem.definePDPContext(1, APN);
  modem.setOpState(WALTER_MODEM_OPSTATE_FULL);
  modem.setNetworkSelectionMode(WALTER_MODEM_NETWORK_SEL_MODE_AUTOMATIC);
  Serial.println("Looking for a network, up to 5 minutes...");
  for (int i = 0; i < 300; i++, delay(1000)) {
    WalterModemNetworkRegState st = modem.getNetworkRegState();
    if (st == WALTER_MODEM_NETWORK_REG_REGISTERED_HOME || st == WALTER_MODEM_NETWORK_REG_REGISTERED_ROAMING) {
      Serial.printf("Network: OK after %d seconds\n", i);
      if (modem.getRSSI(&rsp)) Serial.printf("Signal: %d dBm (closer to zero is better)\n", rsp.data.rssi);
      return;
    }
  }
  Serial.println("Network: NOT FOUND. Check the LTE antenna, and that the SIM is activated.");
}

void testGps() {
  if (!startModem()) return;
  modem.setOpState(WALTER_MODEM_OPSTATE_MINIMUM);  // GPS and network take turns
  Serial.println("Looking for satellites, up to 5 minutes...");
  gotFix = false;
  if (!modem.gnssPerformAction()) { Serial.println("GPS: could not start. Run m first, it sets the clock."); return; }
  for (int i = 0; i < 300; i++, delay(1000)) {
    if (!gotFix) continue;
    Serial.printf("GPS: OK. %.6f, %.6f, good to %.0f m\n", fix.latitude, fix.longitude, fix.estimatedConfidence);
    return;
  }
  modem.gnssPerformAction(WALTER_MODEM_GNSS_ACTION_CANCEL);
  Serial.println("GPS: nothing found. Go outside with a clear view of the sky.");
}

void setup() {
  Serial.begin(115200);
  for (int pin : {LED_R, LED_G, LED_B, BUZZER, VIBE, MOTION_POWER, POWER_OUT}) pinMode(pin, OUTPUT);
  for (int pin : {LED_R, LED_G, LED_B, BUZZER, VIBE, POWER_OUT}) digitalWrite(pin, LOW);
  digitalWrite(MOTION_POWER, HIGH);
  pinMode(BUTTON, INPUT_PULLUP);
  delay(2000);
  Wire.begin(MOTION_SDA, MOTION_SCL);
  menu();
}

void loop() {
  if (!Serial.available()) return;
  char c = Serial.read();
  if (c <= ' ') return;
  if (c == 'l') {
    Serial.println("Red, green, blue...");
    for (int pin : {LED_R, LED_G, LED_B}) { digitalWrite(pin, HIGH); delay(800); digitalWrite(pin, LOW); }
  }
  if (c == 'z') testBuzzer();
  if (c == 'v') { digitalWrite(VIBE, HIGH); delay(1000); digitalWrite(VIBE, LOW); Serial.println("Did it vibrate?"); }
  if (c == 'p') testButton();
  if (c == 's') testMotion();
  if (c == 'm') testNetwork();
  if (c == 'g') testGps();
  menu();
}
