# QR unlock (Option A): setup and demo steps

## What changed
- No new hardware and no new wiring. The OLED, RC522, servo, RTC and SD wiring is unchanged.
- Use `ColdChain_Monitor_QR.ino` (put it in a folder with the same name).
- New library: **QRCode** by Richard Moore (search "QRCode ricmoo" in Library Manager).

## How the unlock works
1. The box starts its own Wi-Fi hotspot: **ColdChain-Box**, password **coldchain123** (change both at the top of the sketch).
2. A valid RFID card tap shows a QR code on the OLED for 30 seconds.
3. The phone scans it, opens `http://192.168.4.1/u?t=XXXXXXXX`, and the servo opens the latch for 5 seconds.
4. Each QR works once and only for the card that was just tapped. After 3 wrong codes, the QR is cancelled.
5. The button on GPIO 33 cancels a QR that is showing.

Set `REQUIRE_QR = false` to unlock with the card alone while you test the RFID and servo first.

## Phone setup (do this before the demo)
1. Join the Wi-Fi **ColdChain-Box** on the phone.
2. If the phone warns "no internet, stay connected?", choose **stay connected**.
3. **Turn off mobile data** while testing. Otherwise some phones send the link over mobile data and it never reaches the box.
4. Scan the OLED QR with the normal camera app, then tap the link.
5. If the browser warns the page isn't secure, continue. It is plain HTTP on a local network.

## If the QR won't scan
- Raise the OLED brightness, hold the phone 15-25 cm away, and dim the room lights.
- The quiet margin around the code is small, so try a slightly different angle.
- Check the Serial Monitor: it prints the hotspot IP (should be 192.168.4.1) and logs `QR_SHOWN`, `QR_UNLOCK` or `QR_REJECTED`.
- If the link opens but says "Denied", the code expired (30 s) or the card was tapped again, which makes a new code.

## Limits to mention in your presentation
- Demo-grade security: the secret key and Wi-Fi password are in the firmware, and the traffic is plain HTTP.
- The code is bound to the card and the time it was made, and works once.
- The hotspot is the part that overlaps with lab experiment 8 (client and server communication).
