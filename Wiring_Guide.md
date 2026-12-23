# Wiring Guide: Cold Chain Monitor (solderless, servo latch)

## Power rails
- Power the ESP32 from laptop USB.
- **3V3 rail:** OLED, DS3231, MPU6050, RC522, DS18B20 probes, buzzer module (if 3-pin 3.3 V type).
- **5V rail (ESP32 VIN pin):** SD card module VCC and the servo only.
- Join every GND. Never put 5 V on a GPIO or on the RC522.
- Place a 470-1000 uF capacitor across the 5V and GND rails near the servo (long leg to +, striped side to -).

## Pin table

| ESP32 pin | Connects to |
|---|---|
| GPIO 4 | DS18B20 DATA (both probes); 4.7 kΩ between DATA and 3V3 |
| GPIO 21 (SDA) | OLED SDA, DS3231 SDA, MPU6050 SDA |
| GPIO 22 (SCL) | OLED SCL, DS3231 SCL, MPU6050 SCL |
| GPIO 25 | Green LED anode via 220 Ω (cathode to GND) |
| GPIO 32 | Red LED anode via 220 Ω (cathode to GND) |
| GPIO 26 | Buzzer IO (active 3-pin module) |
| GPIO 18 | SCK to SD module SCK and RC522 SCK |
| GPIO 19 | MISO to SD module MISO and RC522 MISO |
| GPIO 23 | MOSI to SD module MOSI and RC522 MOSI |
| GPIO 5 | SD module CS |
| GPIO 14 | RC522 SDA (this is its SS/CS pin) |
| GPIO 16 | RC522 RST |
| GPIO 27 | Door sensor NO terminal (COM to GND) |
| GPIO 33 | Push button (other leg to GND) |
| GPIO 13 | Servo signal (orange/yellow wire) |

## Per-module connections

**DS18B20 x2:** red to 3V3, black to GND, yellow/white to GPIO 4. Colours vary, so check the probe's documentation.

**OLED (SSD1306, 0x3C):** VCC to 3V3, GND to GND, SDA to 21, SCL to 22.

**DS3231 (RTC 0x68, EEPROM 0x57):** VCC to 3V3, GND to GND, SDA to 21, SCL to 22. Insert the CR2032. Leave SQW and 32K unconnected.

**MPU6050 (0x69):** VCC to 3V3, GND to GND, SDA to 21, SCL to 22, **AD0 to 3V3** (this moves it off 0x68). Leave INT unconnected.

**microSD module:** VCC to **VIN (5 V)**, GND to GND, MISO to 19, MOSI to 23, SCK to 18, CS to 5. Format the card FAT32 (32 GB or smaller).

**RC522:** 3.3V to **3V3 only**, GND to GND, RST to 16, SDA to 14, SCK to 18, MOSI to 23, MISO to 19. Leave IRQ unconnected.

**Door sensor (3 terminals):** COM to GND, NO to GPIO 27. Magnet next to the sensor (door closed) reads LOW; door open reads HIGH.

**Servo (SG90):** brown to GND, red to VIN (5 V), signal to GPIO 13.

**Buzzer:** if it is the 3-pin module (GND, IO, VCC): VCC to 3V3, GND to GND, IO to GPIO 26. If it is a bare 2-wire buzzer, do **not** connect it to GPIO 26 directly; it needs a transistor driver.

## Software setup
1. Arduino IDE with the ESP32 board package, board **ESP32 Dev Module**, 115200 baud.
2. Library Manager: OneWire, DallasTemperature, Adafruit SSD1306, Adafruit GFX, RTClib (Adafruit), MFRC522 (miguelbalboa), ESP32Servo.
3. Put `ColdChain_Monitor.ino` inside a folder named `ColdChain_Monitor` and open it.

## First-run checklist
1. Open the Serial Monitor. You should see the sensor count (2), the RC522 version register (not 0x00 or 0xFF) and no "not found" messages.
2. **Add your cards:** tap each card, copy the printed UID into `AUTH_UIDS`, re-upload.
3. **Fix probe labels (optional):** copy the two printed addresses into `AIR_ADDR` and `PAYLOAD_ADDR` and set `USE_FIXED_ADDR = true`.
4. Test the door: bring the magnet near and away; `DOOR_OPEN` and `DOOR_CLOSED` should appear.
5. Test access: a valid card moves the servo to 90 degrees for 5 s (it stays open while the door is open); an unknown card gives three beeps.
6. Test shock: tap the MPU6050 firmly (it logs `SHOCK`); tilt the board past 45 degrees (it logs `TILT`).
7. Test the alert: warm one probe in your hand to pass 8 °C. The red LED and buzzer start, the button silences the buzzer.
8. Power off, remove the SD card, and open `log.csv` on a computer to check the records.

## Troubleshooting
- **RC522 reads nothing after the SD card is added:** the RC522 MISO line is known to interfere on a shared bus. Move the SD module to its own SPI pins (HSPI) or use a separate bus.
- **ESP32 resets when the servo moves:** add or enlarge the capacitor, or power the servo from a power bank with the ground joined to the ESP32.
- **MPU6050 not found:** check that AD0 is wired to 3V3 and the address in the code is 0x69.
- **RTC time wrong:** upload again right after compiling, or if the coin cell is flat or missing, the time resets at every power-off.
- **Servo does not hold the latch:** adjust `SERVO_LOCKED_DEG` and `SERVO_UNLOCKED_DEG` to suit your arm.
