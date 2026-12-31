// ============================================================
// Secure RFID Access Control
// ESP32-S3 + RC522 + servo + I2C LCD + Wi-Fi + Blynk
// ============================================================

// Replace these with your own credentials.
// Do not share your Blynk token or Wi-Fi password.
#define BLYNK_TEMPLATE_ID   "YOUR_BLYNK_TEMPLATE_ID"
#define BLYNK_TEMPLATE_NAME "SECURE RFID ACCESS CONTROL"
#define BLYNK_AUTH_TOKEN    "YOUR_BLYNK_AUTH_TOKEN"

const char* WIFI_SSID = "YOUR_WIFI_SSID";
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

#define VP_STATUS       V0
#define VP_LASTSCAN     V1
#define VP_TOTAL        V2
#define VP_GRANTED      V3
#define VP_DENIED       V4
#define VP_LOCK_LED V6

#define BLYNK_EVENT_SCAN   "rfid_scan"
#define BLYNK_EVENT_DENIED "unauthorized_access"

#define BLYNK_SERVER "blr1.blynk.cloud"
#define BLYNK_PORT   80

#define GMT_OFFSET_SEC 19800

#define MFRC522_SPICLOCK 1000000u

#include <SPI.h>
#include <MFRC522.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <WiFi.h>
#include <BlynkSimpleEsp32.h>
#include <Preferences.h>
#include <time.h>
#include <string.h>
#include <stdio.h>

// RC522 SPI pins
#define SS_PIN   10
#define RST_PIN   9
#define SCK_PIN  12
#define MISO_PIN 13
#define MOSI_PIN 11

// Outputs
#define RED_LED    4
#define GREEN_LED  5
#define BUZZER     6
#define SERVO_PIN  7

// LCD I2C pins: SDA 21, SCL 20
#define LCD_SDA  21
#define LCD_SCL  20
#define LCD_ADDR 0x27
#define LCD_COLS 16
#define LCD_ROWS 2

// Servo and timing
#define SERVO_HOME_ANGLE       0
#define SERVO_ACTION_ANGLE    90
#define SERVO_ACTION_TIME_MS 3000
#define DENIED_MSG_TIME_MS   1500

#define POLL_INTERVAL_MS      50
#define SCAN_COOLDOWN_MS     400
#define HEALTH_CHECK_MS     3000
#define MAX_READ_FAILS         3
#define BLYNK_RETRY_MS     10000
#define BLYNK_CONNECT_TMO   2000

MFRC522 rfid(SS_PIN, RST_PIN);
LiquidCrystal_I2C lcd(LCD_ADDR, LCD_COLS, LCD_ROWS);
Preferences prefs;

// Servo via ESP32-S3 LEDC
#define SERVO_FREQ      50
#define SERVO_RES_BITS  14
#define SERVO_MIN_US    500
#define SERVO_MAX_US    2400

void servoWrite(int angle) {
  angle = constrain(angle, 0, 180);

  uint32_t pulseUs =
      SERVO_MIN_US +
      (uint32_t)angle * (SERVO_MAX_US - SERVO_MIN_US) / 180;

  uint32_t maxDuty = (1UL << SERVO_RES_BITS) - 1;
  uint32_t duty =
      (uint32_t)(((uint64_t)pulseUs * maxDuty) / 20000ULL);

  ledcWrite(SERVO_PIN, duty);
}

// Authorized cards
struct Card {
  const char* uid;
  const char* name;
};

const Card cards[] = {
  { "72 34 24 5C", "Card 1" },
  { "72 89 F2 05", "Card 2" }
};

const size_t cardCount = sizeof(cards) / sizeof(cards[0]);

// State
bool servoActive = false;
unsigned long servoStartedAt = 0;

bool deniedMsgActive = false;
unsigned long deniedMsgAt = 0;

unsigned long lastPollAt = 0;
unsigned long lastScanAt = 0;
unsigned long lastHealthAt = 0;
unsigned long lastBlynkTry = 0;

uint8_t readFailCount = 0;

uint32_t totalScans = 0;
uint32_t grantedCount = 0;
uint32_t deniedCount = 0;

char currentStatus[16] = "LOCKED";
char lastScanText[96] = "No scans yet";

bool wifiWasConnected = false;
bool ntpStarted = false;

// LCD helpers
void lcdShow(const char* line1, const char* line2) {
  char buf[LCD_COLS + 1];

  snprintf(buf, sizeof(buf), "%-16s", line1);
  lcd.setCursor(0, 0);
  lcd.print(buf);

  snprintf(buf, sizeof(buf), "%-16s", line2);
  lcd.setCursor(0, 1);
  lcd.print(buf);
}

void lcdIdle() {
  lcdShow("Scan your card", "Status: LOCKED");
}

// Output helpers
void idleLEDs() {
  digitalWrite(RED_LED, HIGH);
  digitalWrite(GREEN_LED, LOW);
}

void beep(int count, int onMs, int offMs) {
  for (int i = 0; i < count; i++) {
    digitalWrite(BUZZER, HIGH);
    delay(onMs);
    digitalWrite(BUZZER, LOW);

    if (i < count - 1) {
      delay(offMs);
    }
  }
}

// Card helpers
int findCard(const char* uid) {
  for (size_t i = 0; i < cardCount; i++) {
    if (strcmp(uid, cards[i].uid) == 0) {
      return (int)i;
    }
  }
  return -1;
}

void formatUID(char* out, size_t outSize) {
  size_t used = 0;
  out[0] = '\0';

  for (byte i = 0; i < rfid.uid.size; i++) {
    int written = snprintf(
      out + used,
      outSize - used,
      (i == 0) ? "%02X" : " %02X",
      rfid.uid.uidByte[i]
    );

    if (written < 0 || (size_t)written >= outSize - used) {
      break;
    }

    used += (size_t)written;
  }
}

// Time helper
void timestamp(char* out, size_t size) {
  struct tm timeInfo;

  if (getLocalTime(&timeInfo, 0)) {
    strftime(out, size, "%d %b %H:%M:%S", &timeInfo);
  } else {
    snprintf(out, size, "uptime %lus", millis() / 1000UL);
  }
}

// RC522 recovery
void recoverReader() {
  Serial.println("RC522 reset and re-init...");

  rfid.PCD_Reset();
  delay(50);
  rfid.PCD_Init();
  delay(50);
  rfid.PCD_AntennaOn();

  readFailCount = 0;

  byte version = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  Serial.print("RC522 version after reset = 0x");
  Serial.println(version, HEX);
}

// Blynk helpers
void pushCounters() {
  if (!Blynk.connected()) return;

  Blynk.virtualWrite(VP_TOTAL, totalScans);
  Blynk.virtualWrite(VP_GRANTED, grantedCount);
  Blynk.virtualWrite(VP_DENIED, deniedCount);
}

void pushStatus(const char* status) {
  strncpy(currentStatus, status, sizeof(currentStatus) - 1);
  currentStatus[sizeof(currentStatus) - 1] = '\0';

  if (Blynk.connected()) {
    Blynk.virtualWrite(VP_STATUS, currentStatus);
  }
}

void pushLastScan(const char* text) {
  strncpy(lastScanText, text, sizeof(lastScanText) - 1);
  lastScanText[sizeof(lastScanText) - 1] = '\0';

  if (Blynk.connected()) {
    Blynk.virtualWrite(VP_LASTSCAN, lastScanText);
  }
}

// This function must be outside networkTask() and every other function.
void updateLockIndicator(bool unlocked) {
  if (!Blynk.connected()) return;

  // Keep the widget lit; its color represents the lock state.
  Blynk.virtualWrite(VP_LOCK_LED, 255);
  Blynk.setProperty(
    VP_LOCK_LED,
    "color",
    unlocked ? "#23C48E" : "#D3435C"
  );
}

BLYNK_CONNECTED() {
  Serial.println("Blynk connected");

  Blynk.virtualWrite(VP_STATUS, currentStatus);
  Blynk.virtualWrite(VP_LASTSCAN, lastScanText);
  pushCounters();

  // Restore the correct LED color after a reconnect.
  updateLockIndicator(servoActive);
}

void saveCounters() {
  prefs.putUInt("total", totalScans);
  prefs.putUInt("granted", grantedCount);
  prefs.putUInt("denied", deniedCount);
}

// Network task
void networkTask() {
  bool wifiNow = (WiFi.status() == WL_CONNECTED);

  if (wifiNow && !wifiWasConnected) {
    Serial.print("Wi-Fi connected, IP: ");
    Serial.println(WiFi.localIP());
  }

  if (!wifiNow && wifiWasConnected) {
    Serial.println("Wi-Fi lost; offline card access remains available");
  }

  wifiWasConnected = wifiNow;

  if (!wifiNow) return;

  if (!ntpStarted) {
    configTime(GMT_OFFSET_SEC, 0, "pool.ntp.org", "time.google.com");
    ntpStarted = true;
  }

  if (Blynk.connected()) {
    Blynk.run();
  } else if ((unsigned long)(millis() - lastBlynkTry) >= BLYNK_RETRY_MS) {
    lastBlynkTry = millis();
    Serial.println("Connecting to Blynk...");

    if (Blynk.connect(BLYNK_CONNECT_TMO)) {
      Serial.println("Blynk connect OK");
    } else {
      Serial.println("Blynk connect failed; check token, template, and region");
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  pinMode(RED_LED, OUTPUT);
  pinMode(GREEN_LED, OUTPUT);
  pinMode(BUZZER, OUTPUT);

  digitalWrite(BUZZER, LOW);
  idleLEDs();

  Serial.println();
  Serial.println("ESP32-S3 RFID Secure Access Control");

  // LCD
  Wire.begin(LCD_SDA, LCD_SCL);
  lcd.init();
  lcd.backlight();
  lcdShow("RFID Access Ctrl", "Starting...");
  Serial.println("LCD ready");

  // SPI and RC522
  Serial.println("Before SPI");
  SPI.begin(SCK_PIN, MISO_PIN, MOSI_PIN, SS_PIN);
  Serial.println("SPI started");

  Serial.println("Before RC522 init");
  rfid.PCD_Init();
  delay(50);
  Serial.println("RC522 init done");

  byte version = rfid.PCD_ReadRegister(MFRC522::VersionReg);
  Serial.print("RC522 version = 0x");
  Serial.println(version, HEX);

  if (version == 0x00 || version == 0xFF) {
    Serial.println("RC522 did not return a valid version.");
    Serial.println("Check RC522 3.3V, GND, SS, RST, and SPI wiring.");
    lcdShow("RC522 ERROR", "Check wiring");
    delay(2000);
  } else {
    Serial.println("RC522 OK");
  }

  // Servo starts locked
  Serial.println("Before servo");
  if (!ledcAttach(SERVO_PIN, SERVO_FREQ, SERVO_RES_BITS)) {
    Serial.println("LEDC attach FAILED on servo pin");
  }

  servoWrite(SERVO_HOME_ANGLE);
  servoActive = false;
  Serial.println("Servo setup done");

  // Restore saved counters
  prefs.begin("rfid", false);
  totalScans = prefs.getUInt("total", 0);
  grantedCount = prefs.getUInt("granted", 0);
  deniedCount = prefs.getUInt("denied", 0);

  // Start Wi-Fi and configure Blynk; access control works offline too.
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  Blynk.config(BLYNK_AUTH_TOKEN, BLYNK_SERVER, BLYNK_PORT);
  Serial.println("Wi-Fi connecting in background...");

  Serial.println("Ready. Present a card.");
  lcdIdle();
}

void loop() {
  unsigned long now = millis();

  // Lock servo after the authorized access window.
  if (servoActive &&
      (unsigned long)(now - servoStartedAt) >= SERVO_ACTION_TIME_MS) {
    servoWrite(SERVO_HOME_ANGLE);
    servoActive = false;

    idleLEDs();
    lcdIdle();
    pushStatus("LOCKED");
    updateLockIndicator(false);

    Serial.println("Servo returned to starting angle");
  }

  // Clear denied message after its display time.
  if (deniedMsgActive && !servoActive &&
      (unsigned long)(now - deniedMsgAt) >= DENIED_MSG_TIME_MS) {
    deniedMsgActive = false;
    lcdIdle();
    pushStatus("LOCKED");
  }

  // Wi-Fi / NTP / Blynk
  networkTask();

  // Check RC522 health while idle
  if ((unsigned long)(now - lastHealthAt) >= HEALTH_CHECK_MS) {
    lastHealthAt = now;

    byte version = rfid.PCD_ReadRegister(MFRC522::VersionReg);
    if (version == 0x00 || version == 0xFF) {
      Serial.println("RC522 health check failed");
      recoverReader();
    }
  }

  // Poll RC522
  if ((unsigned long)(now - lastPollAt) < POLL_INTERVAL_MS) {
    return;
  }
  lastPollAt = now;

  if ((unsigned long)(now - lastScanAt) < SCAN_COOLDOWN_MS) {
    return;
  }

  if (!rfid.PICC_IsNewCardPresent()) {
    return;
  }

  if (!rfid.PICC_ReadCardSerial()) {
    Serial.println("Card detected, but UID read failed.");
    lastScanAt = millis();

    readFailCount++;
    if (readFailCount >= MAX_READ_FAILS) {
      recoverReader();
    }
    return;
  }

  readFailCount = 0;

  char cardUID[31] = {0};
  formatUID(cardUID, sizeof(cardUID));

  char timeStr[24];
  timestamp(timeStr, sizeof(timeStr));

  Serial.print("Card UID: ");
  Serial.println(cardUID);

  int cardIndex = findCard(cardUID);
  char logLine[96];
  totalScans++;

  if (cardIndex >= 0) {
    grantedCount++;
    Serial.println("ACCESS GRANTED");

    deniedMsgActive = false;
    lcdShow("ACCESS GRANTED", "Door UNLOCKED");

    digitalWrite(RED_LED, LOW);
    digitalWrite(GREEN_LED, HIGH);
    beep(1, 150, 0);

    servoWrite(SERVO_ACTION_ANGLE);
    if (!servoActive) {
      servoActive = true;
      servoStartedAt = millis();
    }

    snprintf(
      logLine,
      sizeof(logLine),
      "%s GRANTED | %s",
      cards[cardIndex].name,
      timeStr
    );

    pushStatus("UNLOCKED");
    updateLockIndicator(true);

    if (Blynk.connected()) {
      Blynk.logEvent(BLYNK_EVENT_SCAN, logLine);
    }
  } else {
    deniedCount++;
    Serial.println("ACCESS DENIED");

    lcdShow("ACCESS DENIED", cardUID);
    deniedMsgActive = true;
    deniedMsgAt = millis();

    if (!servoActive) {
      idleLEDs();
    }

    beep(2, 150, 150);

    if (!servoActive) {
      servoWrite(SERVO_HOME_ANGLE);
      updateLockIndicator(false);
    }

    snprintf(
      logLine,
      sizeof(logLine),
      "UNKNOWN %s DENIED | %s",
      cardUID,
      timeStr
    );

    pushStatus("DENIED");

    if (Blynk.connected()) {
      Blynk.logEvent(BLYNK_EVENT_DENIED, logLine);
    }
  }

  Serial.print("LOG: ");
  Serial.println(logLine);

  pushLastScan(logLine);
  pushCounters();
  saveCounters();

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();

  lastScanAt = millis();
}