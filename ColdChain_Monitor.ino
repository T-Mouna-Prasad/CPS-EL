/*
  Smart Temperature Monitoring System - Cold Chain Prototype (v2)
  Board : ESP32 DevKit V1 (ESP32-WROOM-32)

  Features
   - 2 x DS18B20 (shared OneWire bus) with upper-threshold alert and sensor-fault detection
   - SSD1306 OLED status display
   - Green / red LED + buzzer alerts, push button to acknowledge (silence) the buzzer
   - Reed switch door detection (open/close events + open duration)
   - Cause classification of each alert: DOOR_OPENED / COOLING_FAILURE / LOCAL_WARMING / SENSOR_FAULT
   - DS3231 RTC timestamps + microSD CSV event log (/log.csv)
   - MPU6050 shock (drop/knock) and tilt detection
   - RC522 RFID access control driving an SG90 servo latch

  Libraries (Library Manager):
   OneWire, DallasTemperature, Adafruit SSD1306, Adafruit GFX Library,
   RTClib (Adafruit), MFRC522 (miguelbalboa), ESP32Servo
   (Wire, SPI, SD come with the ESP32 board package)

  NOT tested on hardware. Check thresholds and pins before relying on it.
*/

#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <RTClib.h>
#include <MFRC522.h>
#include <ESP32Servo.h>

// ------------------------- PIN MAP -------------------------
#define PIN_ONEWIRE   4
#define PIN_SDA       21
#define PIN_SCL       22
#define PIN_LED_GREEN 25
#define PIN_LED_RED   32
#define PIN_BUZZER    26   // active buzzer module, HIGH = ON
#define PIN_SPI_SCK   18
#define PIN_SPI_MISO  19
#define PIN_SPI_MOSI  23
#define PIN_SD_CS     5
#define PIN_RFID_SS   14
#define PIN_RFID_RST  16
#define PIN_REED      27   // door sensor, closed door (magnet near) = LOW
#define PIN_BUTTON    33   // acknowledge button to GND
#define PIN_SERVO     13

// ------------------------- SETTINGS ------------------------
const float    TEMP_UPPER_C       = 8.0;     // illustrative threshold only
const uint32_t TEMP_INTERVAL_MS   = 2000;
const uint32_t DOOR_CAUSE_WINDOW  = 60000;   // door event within this time => cause DOOR_OPENED
const float    SHOCK_G            = 3.0;     // total acceleration (g) that counts as a shock
const float    TILT_ON_DEG        = 45.0;
const float    TILT_OFF_DEG       = 35.0;
const uint32_t SHOCK_COOLDOWN_MS  = 3000;
const uint32_t UNLOCK_MS          = 5000;    // how long the latch stays open after a valid card
const int      SERVO_LOCKED_DEG   = 0;
const int      SERVO_UNLOCKED_DEG = 90;
const uint8_t  MPU_ADDR           = 0x69;    // AD0 tied to 3V3 (RTC uses 0x68)

// Authorised card UIDs (4-byte MIFARE). Scan a card, read its UID on the Serial
// Monitor, then paste it here.
const uint8_t AUTH_UIDS[][4] = {
  {0xDE, 0xAD, 0xBE, 0xEF},
  {0x12, 0x34, 0x56, 0x78}
};
const int AUTH_COUNT = sizeof(AUTH_UIDS) / sizeof(AUTH_UIDS[0]);

// Optional: fix which physical probe is which. Run once, read the addresses printed
// at boot, paste them here and set USE_FIXED_ADDR = true.
const bool USE_FIXED_ADDR = false;
DeviceAddress AIR_ADDR     = {0, 0, 0, 0, 0, 0, 0, 0};
DeviceAddress PAYLOAD_ADDR = {0, 0, 0, 0, 0, 0, 0, 0};

// ------------------------- OBJECTS -------------------------
OneWire           oneWire(PIN_ONEWIRE);
DallasTemperature sensors(&oneWire);
Adafruit_SSD1306  display(128, 64, &Wire, -1);
RTC_DS3231        rtc;
MFRC522           rfid(PIN_RFID_SS, PIN_RFID_RST);
Servo             latch;

// ------------------------- STATE ---------------------------
bool sdOk = false, rtcOk = false, mpuOk = false, oledOk = false;
DeviceAddress addrAir, addrPay;

float tempAir = NAN, tempPay = NAN;
bool  sensorFault = false, breach = false;
bool  alertActive = false, acked = false;
String cause = "-";

bool     doorOpen = false;
uint32_t doorOpenSince = 0, lastDoorEvent = 0;
bool     doorRaw = false;
uint32_t doorRawSince = 0;

bool     locked = true;
uint32_t unlockUntil = 0;

float    lastG = 1.0, tiltDeg = 0;
bool     tilted = false;
uint32_t lastShockMs = 0, shockShownUntil = 0;

uint32_t lastTempMs = 0, lastRfidMs = 0, lastMpuMs = 0, lastDispMs = 0;
bool     lastButton = HIGH;

// ------------------------- HELPERS -------------------------
String timestamp() {
  if (!rtcOk) return String("NO_RTC_") + String(millis() / 1000);
  DateTime n = rtc.now();
  char b[24];
  snprintf(b, sizeof(b), "%04d-%02d-%02d %02d:%02d:%02d",
           n.year(), n.month(), n.day(), n.hour(), n.minute(), n.second());
  return String(b);
}

void logEvent(const String &type, const String &detail) {
  String line = timestamp() + "," + type + "," + detail;
  Serial.println(line);
  if (sdOk) {
    File f = SD.open("/log.csv", FILE_APPEND);
    if (f) { f.println(line); f.close(); }
    else   { Serial.println("SD write failed"); }
  }
}

void beep(uint16_t ms) {
  digitalWrite(PIN_BUZZER, HIGH); delay(ms); digitalWrite(PIN_BUZZER, LOW);
}

String uidToString(const MFRC522::Uid &u) {
  String s;
  for (byte i = 0; i < u.size; i++) {
    if (u.uidByte[i] < 0x10) s += "0";
    s += String(u.uidByte[i], HEX);
    if (i < u.size - 1) s += ":";
  }
  s.toUpperCase();
  return s;
}

bool isAuthorised(const MFRC522::Uid &u) {
  if (u.size != 4) return false;
  for (int i = 0; i < AUTH_COUNT; i++) {
    bool match = true;
    for (int j = 0; j < 4; j++) if (u.uidByte[j] != AUTH_UIDS[i][j]) match = false;
    if (match) return true;
  }
  return false;
}

void setLock(bool lockIt, const String &why) {
  locked = lockIt;
  latch.write(lockIt ? SERVO_LOCKED_DEG : SERVO_UNLOCKED_DEG);
  logEvent(lockIt ? "LOCKED" : "UNLOCKED", why);
}

// ------------------------- MPU6050 (raw I2C) ---------------
bool mpuInit() {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x6B); Wire.write(0x00);              // wake up
  if (Wire.endTransmission() != 0) return false;
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x1C); Wire.write(0x10);              // +/-8 g range (4096 LSB/g)
  return Wire.endTransmission() == 0;
}

bool mpuRead(float &ax, float &ay, float &az) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)MPU_ADDR, (uint8_t)6) != 6) return false;
  int16_t x = (int16_t)((Wire.read() << 8) | Wire.read());
  int16_t y = (int16_t)((Wire.read() << 8) | Wire.read());
  int16_t z = (int16_t)((Wire.read() << 8) | Wire.read());
  ax = x / 4096.0; ay = y / 4096.0; az = z / 4096.0;
  return true;
}

void handleMotion() {
  float ax, ay, az;
  if (!mpuOk || !mpuRead(ax, ay, az)) return;
  float g = sqrt(ax * ax + ay * ay + az * az);
  lastG = g;
  if (g > 0.1) tiltDeg = acos(constrain(az / g, -1.0, 1.0)) * 180.0 / PI;

  if (g > SHOCK_G && millis() - lastShockMs > SHOCK_COOLDOWN_MS) {
    lastShockMs = millis();
    shockShownUntil = millis() + 5000;
    logEvent("SHOCK", "peak_g=" + String(g, 2));
  }
  if (!tilted && tiltDeg > TILT_ON_DEG) {
    tilted = true;
    logEvent("TILT", "angle_deg=" + String(tiltDeg, 0));
  } else if (tilted && tiltDeg < TILT_OFF_DEG) {
    tilted = false;
    logEvent("TILT_CLEARED", "angle_deg=" + String(tiltDeg, 0));
  }
}

// ------------------------- DOOR ----------------------------
void handleDoor() {
  bool raw = (digitalRead(PIN_REED) == HIGH);      // HIGH = magnet away = open
  if (raw != doorRaw) { doorRaw = raw; doorRawSince = millis(); }
  if (millis() - doorRawSince > 50 && raw != doorOpen) {   // debounced change
    doorOpen = raw;
    lastDoorEvent = millis();
    if (doorOpen) {
      doorOpenSince = millis();
      logEvent("DOOR_OPEN", "-");
    } else {
      logEvent("DOOR_CLOSED", "open_for_s=" + String((millis() - doorOpenSince) / 1000));
    }
  }
}

// ------------------------- TEMPERATURE ---------------------
void readTemps() {
  sensors.requestTemperatures();
  float a = USE_FIXED_ADDR ? sensors.getTempC(AIR_ADDR)     : sensors.getTempC(addrAir);
  float p = USE_FIXED_ADDR ? sensors.getTempC(PAYLOAD_ADDR) : sensors.getTempC(addrPay);

  bool aBad = (a == DEVICE_DISCONNECTED_C || a < -100);
  bool pBad = (p == DEVICE_DISCONNECTED_C || p < -100);
  tempAir = aBad ? NAN : a;
  tempPay = pBad ? NAN : p;

  bool fault = aBad || pBad;
  bool over  = (!aBad && a > TEMP_UPPER_C) || (!pBad && p > TEMP_UPPER_C);

  if (fault && !sensorFault) logEvent("SENSOR_FAULT", String("air_bad=") + aBad + " payload_bad=" + pBad);
  if (!fault && sensorFault) logEvent("SENSOR_OK", "-");
  sensorFault = fault;

  if (over && !breach) {
    // classify the cause at the moment the breach starts
    bool bothHot = !aBad && !pBad && a > TEMP_UPPER_C && p > TEMP_UPPER_C;
    if (doorOpen || (millis() - lastDoorEvent < DOOR_CAUSE_WINDOW && lastDoorEvent != 0)) cause = "DOOR_OPENED";
    else if (bothHot) cause = "COOLING_FAILURE";
    else              cause = "LOCAL_WARMING";
    logEvent("TEMP_BREACH", "cause=" + cause + " air=" + String(a, 1) + " payload=" + String(p, 1));
  }
  if (!over && breach) logEvent("TEMP_NORMAL", "air=" + String(a, 1) + " payload=" + String(p, 1));
  breach = over;

  bool nowAlert = breach || sensorFault;
  if (nowAlert && !alertActive) acked = false;      // new alert re-arms the buzzer
  if (!nowAlert) { acked = false; cause = "-"; }
  if (sensorFault && !breach) cause = "SENSOR_FAULT";
  alertActive = nowAlert;

  Serial.printf("Air=%.2f  Payload=%.2f  %s\n", tempAir, tempPay, alertActive ? "ALERT" : "OK");
}

// ------------------------- RFID ----------------------------
void handleRfid() {
  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) return;
  String uid = uidToString(rfid.uid);
  Serial.println("Card UID: " + uid);       // use this to fill AUTH_UIDS

  if (isAuthorised(rfid.uid)) {
    logEvent("ACCESS_GRANTED", "uid=" + uid);
    unlockUntil = millis() + UNLOCK_MS;
    if (locked) setLock(false, "uid=" + uid);
    beep(80);
  } else {
    logEvent("ACCESS_DENIED", "uid=" + uid);
    beep(80); delay(80); beep(80); delay(80); beep(80);
  }
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}

void handleLatch() {
  // relock after the timeout, but never while the door is open
  if (!locked && millis() > unlockUntil && !doorOpen) setLock(true, "timeout");
}

// ------------------------- BUTTON / OUTPUTS ----------------
void handleButton() {
  bool b = digitalRead(PIN_BUTTON);
  if (lastButton == HIGH && b == LOW) {
    delay(30);
    if (digitalRead(PIN_BUTTON) == LOW && alertActive && !acked) {
      acked = true;
      logEvent("ACKNOWLEDGED", "-");
    }
  }
  lastButton = b;
}

void updateOutputs() {
  digitalWrite(PIN_LED_GREEN, alertActive ? LOW : HIGH);
  digitalWrite(PIN_LED_RED,   alertActive ? HIGH : LOW);
  bool buzz = alertActive && !acked && ((millis() / 400) % 2 == 0);
  digitalWrite(PIN_BUZZER, buzz ? HIGH : LOW);
}

// ------------------------- DISPLAY -------------------------
void drawTemp(int y, const char *label, float t) {
  display.setCursor(0, y);
  display.print(label);
  if (isnan(t)) display.print("-- FAULT");
  else { display.print(t, 1); display.print(" C"); }
}

void updateDisplay() {
  if (!oledOk) return;
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  drawTemp(0,  "Air: ", tempAir);
  drawTemp(10, "Pay: ", tempPay);

  display.setCursor(0, 20);
  display.print(alertActive ? (acked ? "STATUS: ALERT (ack)" : "STATUS: ALERT!") : "STATUS: NORMAL");

  display.setCursor(0, 30);
  display.print("Cause: "); display.print(cause);

  display.setCursor(0, 40);
  display.print("Door:"); display.print(doorOpen ? "OPEN " : "CLOSED ");
  display.print(locked ? "LOCKED" : "OPEN");

  display.setCursor(0, 50);
  if (millis() < shockShownUntil) display.print("SHOCK DETECTED!");
  else { display.print("Tilt:"); display.print((int)tiltDeg); display.print(tilted ? " TILTED" : " ok"); }

  display.setCursor(0, 57);
  display.print(sdOk ? "SD " : "noSD ");
  display.print(rtcOk ? timestamp().substring(11) : "noRTC");
  display.display();
}

// ------------------------- SETUP ---------------------------
void setup() {
  Serial.begin(115200);
  delay(300);

  pinMode(PIN_LED_GREEN, OUTPUT);
  pinMode(PIN_LED_RED, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_REED, INPUT_PULLUP);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  pinMode(PIN_SD_CS, OUTPUT);   digitalWrite(PIN_SD_CS, HIGH);     // deselect SPI devices
  pinMode(PIN_RFID_SS, OUTPUT); digitalWrite(PIN_RFID_SS, HIGH);

  Wire.begin(PIN_SDA, PIN_SCL);

  oledOk = display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  if (!oledOk) Serial.println("OLED not found (0x3C)");
  else {
    display.clearDisplay(); display.setTextSize(1); display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0); display.println("Cold chain monitor"); display.println("Starting..."); display.display();
  }

  // RTC
  rtcOk = rtc.begin();
  if (!rtcOk) Serial.println("RTC not found (0x68)");
  else if (rtc.lostPower()) {
    Serial.println("RTC lost power, setting to compile time");
    rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
  }

  // SPI bus shared by SD and RC522
  SPI.begin(PIN_SPI_SCK, PIN_SPI_MISO, PIN_SPI_MOSI);
  sdOk = SD.begin(PIN_SD_CS, SPI);
  if (!sdOk) Serial.println("SD card not found - logging to Serial only");
  else if (!SD.exists("/log.csv")) {
    File f = SD.open("/log.csv", FILE_WRITE);
    if (f) { f.println("timestamp,event,detail"); f.close(); }
  }

  rfid.PCD_Init();
  byte v = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  Serial.printf("RC522 version reg: 0x%02X %s\n", v, (v == 0x00 || v == 0xFF) ? "(NOT FOUND)" : "");

  mpuOk = mpuInit();
  if (!mpuOk) Serial.println("MPU6050 not found (0x69) - is AD0 tied to 3V3?");

  // Servo latch
  latch.setPeriodHertz(50);
  latch.attach(PIN_SERVO, 500, 2400);
  latch.write(SERVO_LOCKED_DEG);

  // Temperature sensors
  sensors.begin();
  sensors.setResolution(10);                 // ~190 ms conversion
  int n = sensors.getDeviceCount();
  Serial.printf("DS18B20 sensors found: %d\n", n);
  if (!USE_FIXED_ADDR) {
    sensors.getAddress(addrAir, 0);
    sensors.getAddress(addrPay, 1);
  }
  for (int i = 0; i < n; i++) {
    DeviceAddress a;
    if (sensors.getAddress(a, i)) {
      Serial.printf("  Sensor %d address: {", i);
      for (int k = 0; k < 8; k++) Serial.printf("0x%02X%s", a[k], k < 7 ? ", " : "");
      Serial.println("}");
    }
  }

  doorRaw = doorOpen = (digitalRead(PIN_REED) == HIGH);
  logEvent("BOOT", String("sd=") + sdOk + " rtc=" + rtcOk + " mpu=" + mpuOk + " sensors=" + n);
  beep(150);
  readTemps();
}

// ------------------------- LOOP ----------------------------
void loop() {
  uint32_t now = millis();

  handleDoor();
  handleButton();
  handleLatch();

  if (now - lastMpuMs >= 20)  { lastMpuMs = now;  handleMotion(); }
  if (now - lastRfidMs >= 150) { lastRfidMs = now; handleRfid(); }
  if (now - lastTempMs >= TEMP_INTERVAL_MS) { lastTempMs = now; readTemps(); }

  updateOutputs();
  if (now - lastDispMs >= 250) { lastDispMs = now; updateDisplay(); }
}
