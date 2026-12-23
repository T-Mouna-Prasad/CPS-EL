# Smart Cold-Chain Monitoring with Event Logging and Secure Access

An ESP32 prototype that monitors the temperature inside an insulated icebox (a stand-in for vaccine and food transport), and goes beyond a simple alarm: it records **when** an excursion happened, **why** it happened, and **who** opened the box.

**Team** (RV College of Engineering, Bengaluru, Dept. of Computer Science and Engineering (AI&ML))

| Name | USN |
|---|---|
| T Mouna Prasad | 1RV25CI191 |
| Sreyashi Dasgupta | 1RV25CI184 |
| Vinayak BK | 1RV25CI205 |

## Features

- **Two-point temperature sensing:** two DS18B20 probes (container air and payload simulator) on one OneWire pin, read every 2 s, with sensor-fault detection.
- **Alerts:** an 8 °C upper threshold (illustrative) turns on the red LED and buzzer. A push button silences the buzzer and logs the acknowledgement.
- **Cause tagging:** each breach is tagged `DOOR_OPENED`, `COOLING_FAILURE`, `LOCAL_WARMING` or `SENSOR_FAULT`, using the reed switch and both probes.
- **Door monitoring:** a reed switch logs lid open and close times and how long the lid stayed open.
- **Shock and tilt (Y axis):** the MPU6050 flags a sudden change along its Y axis (over 0.8 g) and tilt beyond 30°.
- **Event log:** a DS3231 RTC timestamps every event, saved as CSV (`/log.csv`) on a microSD card.
- **Two-factor unlock:** an authorised RFID card shows a one-time QR code on the OLED (valid 30 s). The phone joins the ESP32's own Wi-Fi hotspot, opens the link, and a servo latch releases for 5 s. Every attempt is logged with the card ID.

```
Sense (2xDS18B20, reed switch, MPU6050) -> Decide (threshold, cause) -> Alert (OLED, LED, buzzer)
                                        -> Log (RTC + microSD)       -> Unlock (RFID + QR + servo latch)
```

## Repository layout

```
CPS-EL/
├── README.md
├── firmware/
│   ├── ColdChain_Monitor/ColdChain_Monitor.ino          first version (card-only unlock)
│   └── ColdChain_Monitor_QR/ColdChain_Monitor_QR.ino    final version (QR unlock, Y-axis motion)
├── docs/
│   ├── Wiring_Guide.md
│   ├── QR_Unlock_Guide.md
│   ├── Smart_Temperature_Monitoring_Project_Summary.md
│   └── FCPS-Poster-Smart-Cold-Chain-Monitoring.docx
└── images/                                              prototype photos
```

Each sketch sits in a folder with the same name as its `.ino` file. The Arduino IDE needs that, so do not put both sketches in one folder.

## Hardware

| Part | Role |
|---|---|
| ESP32 NodeMCU-32S | Main controller, Wi-Fi hotspot |
| 2 x DS18B20 (waterproof) + 4.7 kΩ resistor | Air and payload temperature |
| SSD1306 0.96" OLED (I²C, 0x3C) | Readings, status, QR code |
| DS3231 RTC module + CR2032 | Timestamps (RTC 0x68, EEPROM 0x57) |
| microSD module + card (FAT32, 32 GB or less) | CSV event log |
| MPU6050 (I²C, AD0 tied to 3V3, address 0x69) | Shock and tilt |
| RC522 RFID reader + cards | Card authentication |
| Reed switch with magnet | Lid open/close |
| SG90 servo + 470 µF capacitor | Latch actuator |
| Red and green LEDs with 220 Ω resistors, buzzer module, push button | Alerts and acknowledge |
| Breadboard, jumper wires, insulated icebox | Assembly |

## Pin connections (ESP32 GPIO numbers)

| GPIO | Connected to |
|---|---|
| 4 | DS18B20 DATA (both probes), 4.7 kΩ pull-up to 3V3 |
| 21 | I²C SDA: OLED, DS3231, MPU6050 |
| 22 | I²C SCL: OLED (may be labelled "SCK"), DS3231, MPU6050 |
| 18 / 19 / 23 | SPI SCK / MISO / MOSI, shared by the microSD module and RC522 |
| 5 | microSD module CS |
| 14 | RC522 SDA (SS) |
| 16 | RC522 RST |
| 27 | Reed switch NO (COM to GND) |
| 33 | Push button (other leg to GND) |
| 25 | Green LED (through 220 Ω) |
| 32 | Red LED (through 220 Ω) |
| 26 | Buzzer IO |
| 13 | Servo signal |

**Power:** 3V3 feeds the OLED, RTC, MPU6050 (and its AD0 pin), RC522, DS18B20 probes and buzzer module. The **5V** pin feeds only the microSD module and the servo. Join all grounds. Never connect 5 V to the RC522 or to a GPIO.

**Keep free:** GPIO 0, 2, 12 and 15, and the SD0 to SD3, CLK and CMD pins next to them. These control booting and the flash chip, and a wire on them can cause boot loops and upload failures.

See `docs/Wiring_Guide.md` for the full per-module wiring.

## Software setup

1. Install the Arduino IDE (developed with 2.3.10) and the **ESP32** board package. Select **ESP32 Dev Module**.
2. In Library Manager, install: `OneWire`, `DallasTemperature`, `Adafruit SSD1306`, `Adafruit GFX Library`, `RTClib` (Adafruit), `MFRC522` (miguelbalboa), `ESP32Servo`, `QRCode` (Richard Moore). The `WiFi`, `WebServer`, `SD`, `Wire`, `SPI` and `mbedTLS` libraries come with the ESP32 package.
3. Open `firmware/ColdChain_Monitor_QR/ColdChain_Monitor_QR.ino`.
4. Edit the settings near the top of the sketch:
   - `AUTH_UIDS`: tap each card with the Serial Monitor open at 115200 baud and copy its UID.
   - `SECRET_KEY` and `AP_PASS`: set your own values.
   - `REQUIRE_QR = false` lets a card alone unlock the latch, which is useful while testing the RFID and servo.
5. Upload. If the upload fails, unplug every jumper from the ESP32 and try again, holding **BOOT** while it connects.

## Using the QR unlock

1. Join the phone to the Wi-Fi network **ColdChain-Box** and turn mobile data off.
2. Tap an authorised card on the RC522. A QR code appears on the OLED for 30 s.
3. Scan it with the phone camera and open the link (`http://192.168.4.1/u?t=...`). The servo latch opens for 5 s.

The code is a short HMAC-SHA256 token tied to the card and the time it was issued. It works once, and three wrong attempts cancel it. The button on GPIO 33 also cancels a QR that is showing.

## Event log

Each line of `/log.csv` is `timestamp,event,detail`. Events include `BOOT`, `TEMP_BREACH`, `TEMP_NORMAL`, `SENSOR_FAULT`, `SENSOR_OK`, `DOOR_OPEN`, `DOOR_CLOSED`, `SHOCK_Y`, `TILT`, `TILT_CLEARED`, `ACCESS_GRANTED`, `ACCESS_DENIED`, `QR_SHOWN`, `QR_UNLOCK`, `QR_REJECTED`, `QR_CANCELLED`, `UNLOCKED`, `LOCKED` and `ACKNOWLEDGED`. If there is no SD card, events go to the Serial Monitor only.

## Testing checklist

1. The Serial Monitor shows 2 DS18B20 sensors, a valid RC522 version register and no "not found" messages.
2. An I²C scan finds `0x3C`, `0x57`, `0x68` and `0x69`.
3. Opening and closing the lid logs `DOOR_OPEN` and `DOOR_CLOSED`.
4. Warming one probe above 8 °C turns on the red LED and buzzer, and the button silences it.
5. Tapping the MPU6050 logs `SHOCK_Y`, and tilting it past 30° logs `TILT`.
6. A valid card shows the QR, and scanning it moves the servo.
7. Remove the SD card and check that `log.csv` holds the events.

## Limitations

- The temperature threshold (8 °C) is illustrative. Real products need their own limits and calibration.
- The security is demo-grade: the secret key and Wi-Fi password sit in the firmware, and the unlock link uses plain HTTP on a local hotspot.
- The servo latch is a prototype mechanism, not a secure lock.
- The QR unlock uses the ESP32's local hotspot, so it involves a small web server on the device.

## References

1. S. Jiang, S. Jia and H. Guo, "Internet of Things (IoT)-enabled framework for a sustainable vaccine cold chain management system," *Heliyon*, vol. 10, no. 7, e28910, 2024.
2. U. N. Adilah, A. Hendrawan, M. Arman, N. Khakim and R. Aziz, "Design of a temperature and humidity monitoring system based on the Internet of Things for cold chain vaccine storage," *JOKI*, vol. 17, no. 2, pp. 103-112, 2025.
3. U. Kartoglu and H. Ames, "Ensuring quality and integrity of vaccines throughout the cold chain: the role of temperature monitoring," *Expert Review of Vaccines*, vol. 21, no. 6, pp. 799-810, 2022.
4. ColdSync-1, project reference repository: https://github.com/Stanvi09/ColdSync-1
5. Analog Devices, "DS18B20 Programmable Resolution 1-Wire Digital Thermometer," datasheet.

Here is the chat link: 
https://claude.ai/share/3a894968-8855-4377-8457-a83d7f1f8872

