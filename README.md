# SecureTap: RFID-Based Access Control System

![Project status](https://img.shields.io/badge/status-working-brightgreen)
![Platform](https://img.shields.io/badge/platform-ESP32--S3-blue)
![IoT](https://img.shields.io/badge/cloud-Blynk-orange)
![License](https://img.shields.io/badge/license-academic-lightgrey)

SecureTap is an offline-first RFID door-access prototype built with an ESP32-S3, an MFRC522 RC522 reader, a servo, status indicators, an I2C LCD, and the Blynk IoT platform. An RFID card UID is checked against an authorized-card list stored directly in the firmware. Authorized cards unlock the mechanism for a fixed interval; unauthorized cards remain locked and trigger visual and audible denial alerts.

When Wi-Fi and Blynk are available, the system publishes:

- Lock status
- Last scan details
- Total scan count
- Granted-access count
- Denied-access count
- Authorized/unauthorized scan events

Access decisions continue to work locally even if Wi-Fi or Blynk is unavailable.

## Table of Contents

- [Project at a Glance](#project-at-a-glance)
- [Repository Contents](#repository-contents)
- [How It Works](#how-it-works)
- [Hardware Requirements](#hardware-requirements)
- [Pin and Connection Map](#pin-and-connection-map)
- [Blynk Configuration](#blynk-configuration)
- [Software and Libraries](#software-and-libraries)
- [Firmware Setup](#firmware-setup)
- [Authorizing or Removing Cards](#authorizing-or-removing-cards)
- [Runtime Behavior](#runtime-behavior)
- [Counters and Persistence](#counters-and-persistence)
- [Troubleshooting](#troubleshooting)
- [Safety and Security Notes](#safety-and-security-notes)
- [Known Limitations and Future Improvements](#known-limitations-and-future-improvements)
- [Academic Reports](#academic-reports)
- [Project Information](#project-information)

## Project at a Glance

| Item | Details |
|---|---|
| MCU | ESP32-S3 |
| RFID reader | MFRC522 / RC522 |
| Card interface | SPI |
| Access mechanism | Servo motor |
| Local feedback | 16x2 I2C LCD, red LED, green LED, buzzer |
| Cloud monitoring | Blynk Cloud |
| Offline behavior | UID authorization and outputs operate without network access |
| Default unlock time | 3 seconds |
| Polling interval | 50 ms |
| Scan cooldown | 400 ms |
| Serial baud rate | 115200 |

## Repository Contents

| Path | Purpose |
|---|---|
| [`rfid_access_blynk.ino`](rfid_access_blynk.ino) | Main Arduino firmware for RFID scanning, access decisions, indicators, servo control, Wi-Fi, NTP, and Blynk |
| [`DEMO VIDEO/DEMO VIDEO (2).mp4`](DEMO%20VIDEO/DEMO%20VIDEO%20(2).mp4) | Demonstration video, approximately 75 seconds, 1080 x 1920 at 30 fps |
| [`STAGE WISE REPORTS/`](STAGE%20WISE%20REPORTS/) | Stage 1 similarity report, Stage 2 implementation report, and Stage 3 final report |
| [`README.md`](README.md) | Project documentation |

## How It Works

1. The firmware initializes serial output, LEDs, buzzer, I2C LCD, SPI, the MFRC522 reader, servo PWM, persistent storage, Wi-Fi, and Blynk.
2. The servo moves to its 0-degree locked position and the LCD enters idle mode.
3. The ESP32-S3 polls the RC522 every 50 ms and prevents duplicate reads with a 400 ms scan cooldown.
4. When a card is detected, the firmware reads the card UID and formats it as a hexadecimal string.
5. The UID is compared with the local `cards[]` authorization table.
6. An authorized card:
   - Sets the green LED high and red LED low
   - Sounds one 150 ms beep
   - Moves the servo to 90 degrees
   - Displays `ACCESS GRANTED` and `Door UNLOCKED`
   - Publishes `UNLOCKED` and an authorized event to Blynk
   - Returns the servo to 0 degrees after 3 seconds
7. An unauthorized card:
   - Keeps the servo locked
   - Sounds two 150 ms beeps separated by 150 ms
   - Displays `ACCESS DENIED` and the unknown UID
   - Publishes `DENIED`, the UID, and an unauthorized event to Blynk
8. Every accepted or rejected scan increments a counter and updates persistent storage.

## Hardware Requirements

### Core Components

- ESP32-S3 development board
- MFRC522 / RC522 13.56 MHz RFID reader
- RFID card or key fob
- SG90 or compatible 5 V servo motor
- 16x2 LCD with PCF8574-style I2C backpack
- 2 LEDs: red and green
- Active or passive buzzer
- Breadboard and jumper wires
- USB cable for programming
- Separate regulated 5 V supply for the servo

### Suggested Supporting Parts

- 220 ohm resistors for LEDs
- Common ground connection between ESP32-S3, servo supply, and peripherals
- 100 to 470 uF capacitor across the servo supply, if voltage sag occurs

> The MFRC522 and LCD must receive suitable 3.3 V logic-compatible power. Servo power should not be sourced directly from the ESP32-S3 3.3 V pin.

## Pin and Connection Map

The firmware is the source of truth for pin assignments:

| Module / Signal | ESP32-S3 GPIO | Interface / Notes |
|---|---:|---|
| RC522 SS (SDA) | 10 | SPI chip select |
| RC522 SCK | 12 | SPI clock |
| RC522 MISO | 13 | SPI receive |
| RC522 MOSI | 11 | SPI transmit |
| RC522 RST | 9 | Reader reset |
| Red LED | 4 | Digital output |
| Green LED | 5 | Digital output |
| Buzzer | 6 | Digital output |
| Servo signal | 7 | 50 Hz LEDC/PWM output |
| LCD SDA | 21 | I2C data |
| LCD SCL | 20 | I2C clock |

### I2C and SPI Notes

- LCD default I2C address in firmware: `0x27`
- LCD size: 16 columns by 2 rows
- Servo PWM: 50 Hz, 14-bit resolution
- Servo pulse range: 500 us to 2400 us

The stage reports contain an older LCD pin reference (GPIO 8 and GPIO 18). The submitted firmware uses GPIO 21 for SDA and GPIO 20 for SCL, so use those values for the physical build.

## Blynk Configuration

Create a Blynk template named `SECURE RFID ACCESS CONTROL` or configure a matching template, then map the following virtual pins.

| Virtual pin | Purpose | Data |
|---|---|---|
| V0 | Lock status | `LOCKED`, `UNLOCKED`, or `DENIED` |
| V1 | Last scan | Card name/UID and timestamp |
| V2 | Total scans | Persistent counter |
| V3 | Granted scans | Persistent counter |
| V4 | Denied scans | Persistent counter |
| V6 | Lock indicator | 255 value with green/red widget color |

Suggested event names:

- `rfid_scan` for granted/scan events
- `unauthorized_access` for denied events

The firmware also expects:

- Blynk server: `blr1.blynk.cloud`
- HTTP port: `80`
- NTP/GMT offset: `19800` seconds (`UTC+05:30`)

## Software and Libraries

Recommended development environment:

- Arduino IDE
- ESP32 Arduino board package
- ESP32-S3 board profile
- 115200 baud Serial Monitor

Required libraries:

- `MFRC522` - MFRC522/RC522 communication
- `SPI` - ESP32 SPI interface
- `Wire` - I2C interface
- `LiquidCrystal_I2C` - I2C 16x2 LCD
- `WiFi` - ESP32 Wi-Fi
- `BlynkSimpleEsp32` - Blynk communication
- `Preferences` - ESP32 nonvolatile counter storage
- `time.h` - NTP/local time support

The firmware controls the servo using the ESP32 LEDC API directly. It does not depend on an external servo library.

## Firmware Setup

1. Install the ESP32 Arduino board support package in Arduino IDE.
2. Install the libraries listed above.
3. Open [`rfid_access_blynk.ino`](rfid_access_blynk.ino).
4. Select an ESP32S3 board profile from **Tools > Board**.
5. Replace these placeholders in the source:

   ```cpp
   #define BLYNK_TEMPLATE_ID   "YOUR_BLYNK_TEMPLATE_ID"
   #define BLYNK_TEMPLATE_NAME "SECURE RFID ACCESS CONTROL"
   #define BLYNK_AUTH_TOKEN    "YOUR_BLYNK_AUTH_TOKEN"

   const char* WIFI_SSID = "YOUR_WIFI_SSID";
   const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";
   ```

6. Connect the ESP32-S3 and select the correct COM port.
7. Compile and upload the sketch.
8. Open Serial Monitor at `115200` baud.
9. Confirm startup messages include `RC522 OK`, `LCD ready`, and `Servo setup done`.
10. Present a card and compare its UID with the authorized list.

For a Blynk template, create V0-V4 and V6 as described above and enable or define the two event names.

## Authorizing or Removing Cards

Authorized cards are compiled into the firmware `cards[]` table:

```cpp
const Card cards[] = {
  { "72 34 24 5C", "Card 1" },
  { "72 89 F2 05", "Card 2" }
};
```

To add a card:

1. Upload the firmware or open Serial Monitor.
2. Scan the card.
3. Copy the UID from `Card UID: ...`.
4. Add the UID and a display name to `cards[]`.
5. Recompile and upload.

To revoke a card, remove its entry from `cards[]` and upload the updated firmware. Card removal requires a firmware update; the prototype does not provide cloud-based user management.

UID matching is exact and is compared in uppercase, space-separated hexadecimal format.

## Runtime Behavior

### Authorized Card

- Green LED on
- Red LED off
- One short beep
- Servo moves to 90 degrees
- LCD shows granted/access-unlocked message
- Servo relocks after 3 seconds
- Blynk status becomes `UNLOCKED`

### Unauthorized Card

- Servo remains locked
- Red LED remains on
- Two warning beeps
- LCD shows the denied message and unknown UID
- Blynk status becomes `DENIED`
- The denied message clears after 1.5 seconds

### Reader Recovery

The firmware checks the reader every 3 seconds. If an invalid RC522 version is detected, it performs a reset and reinitialization. Repeated UID read failures also trigger reader recovery after three failures.

### Network Recovery

Wi-Fi is configured to reconnect automatically. The Blynk connection is retried every 10 seconds. NTP time is requested after Wi-Fi connects, while access decisions remain local and immediate.

## Counters and Persistence

The ESP32 Preferences library stores counters in the `rfid` namespace:

- `total`
- `granted`
- `denied`

Counters are restored on startup and are written after every successful card scan. Time stamps use NTP local time when available and fall back to board uptime in the format `uptime <seconds>s`.

## Troubleshooting

### RC522 not detected

- Verify 3.3 V, ground, SS, RST, SCK, MISO, and MOSI connections.
- Confirm SS is GPIO 10 and RST is GPIO 9.
- Confirm that only the firmware-selected pins are used.
- Watch Serial Monitor for `RC522 did not return a valid version`.

### LCD remains blank

- Verify SDA is GPIO 21 and SCL is GPIO 20.
- Check that the I2C address is `0x27`.
- Adjust the LCD contrast potentiometer on the backpack.
- Test the address with an I2C scanner if necessary.

### Servo does not move

- Confirm the signal wire is GPIO 7.
- Use a separate regulated 5 V supply for the servo.
- Connect servo ground to ESP32 ground.
- Check the servo PWM pulse range and avoid a damaged or undersized supply.

### Card is always denied

- Scan the card and copy the exact UID.
- Ensure UID entries use uppercase hexadecimal bytes with spaces.
- Confirm the card is 13.56 MHz and compatible with MFRC522.
- Reupload after editing `cards[]`.

### Blynk is disconnected

- Verify template ID, template name, auth token, and Wi-Fi credentials.
- Confirm the network has internet access and permits Blynk traffic.
- Use the Blynk region/server shown by the template.
- Confirm V0-V4 and V6 datastreams and event names.

### Wi-Fi connection blocks card access

It should not: card polling and access decisions run locally. Network setup and Blynk retries are background operations.

## Safety and Security Notes

- Do not commit real Wi-Fi passwords or Blynk auth tokens to source control.
- The firmware currently uses UID-only authentication. RFID UIDs can be cloned or spoofed by capable devices.
- Use the system only as a prototype unless additional authentication and tamper controls are added.
- Do not energize the servo directly from a single weak USB port.
- Keep servo and reader wiring away from exposed conductive surfaces.
- Replace the servo with an appropriately rated fail-safe electromagnetic or motorized lock for real doors.

## Known Limitations and Future Improvements

- Authorized cards are hard-coded and require firmware updates.
- There is no cloud-based card-management interface.
- RFID UID authentication is not cryptographically strong.
- There is no PIN, password, BLE credential, or second factor.
- The Blynk event/audit record is network-dependent.
- The servo is a physical access demonstration, not a certified door lock.
- The prototype does not include tamper detection or intrusion sensors.
- There is no physical enclosure or secure credential storage.

Potential extensions include:

- Cloud or local database card management
- Secure credential provisioning
- PIN or biometric second-factor authentication
- Real-time push notifications
- Encrypted communication
- MIFARE/ISO 14443 cryptographic authentication
- Failed-attempt lockout
- Tamper switch and backup power
- Enclosure, certified lock hardware, and access-control audit retention

## Academic Reports

The repository includes the project stages:

1. **Stage 1:** problem definition, scope, methodology, architecture, and test plan
2. **Stage 2:** breadboard implementation, firmware, Blynk setup, and implementation evidence
3. **Stage 3:** final system, test results, challenges, limitations, future scope, and learning outcomes

The included Stage 1 PDF is the Turnitin-style plagiarism report for the stage 1 document. It reports 9% overall similarity in the extracted report.

## Project Information

- **Project title:** Secure RFID-Based Access Control System
- **Repository/project name:** SecureTap
- **Course:** Internet of Things
- **Course code:** ECCR1702
- **Semester:** VII
- **Department:** Electronics and Computer Science
- **Author:** Shloka S. Loni
- **Enrollment:** 23UF18321EC031
- **Guide:** Ms. Saeeda Chimthanawala

The project aligns with Sustainable Development Goal 16 (Peace, Justice and Strong Institutions), particularly controlled access and accountable access records.