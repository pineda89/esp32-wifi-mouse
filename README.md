# esp32-wifi-mouse

An ESP32 that joins your WiFi and pretends to be a **Bluetooth mouse**.
Move the cursor of any computer from your phone's browser, a script or `curl`,
with no software installed on the computer.

```
phone / script --WiFi (WebSocket, HTTP)--> ESP32 --BLE HID--> computer
```

## Hardware

Any classic ESP32 dev board (tested target: ESP32-WROOM-32, `esp32dev`).
Nothing to wire.

## Setup

1. `cp src/secrets.example.h src/secrets.h` and put your WiFi in it (2.4 GHz only).
2. `pio run -t upload && pio device monitor`
3. On the computer, pair the Bluetooth device **WiFi Mouse**.
4. Open `http://esp32-mouse.local` (or the IP printed on the serial monitor) on your phone.

## Touchpad

| Gesture | Action |
|---|---|
| 1 finger drag | move |
| tap | left click |
| 2 finger drag | scroll |
| 2 finger tap | right click |

Speed and scroll direction: `SPEED` and `SCROLL` at the top of `src/index.html`.

## API

WebSocket `ws://esp32-mouse.local/ws`, one text command per message:

| Command | Meaning |
|---|---|
| `m <dx> <dy>` | move by dx, dy |
| `s <n>` | scroll n steps (positive = up) |
| `c <l\|r\|m>` | click left / right / middle |

HTTP (any method, query parameters):

```sh
curl "http://esp32-mouse.local/move?dx=100&dy=-50"
curl "http://esp32-mouse.local/scroll?n=-3"
curl "http://esp32-mouse.local/click?b=r"
curl "http://esp32-mouse.local/status"   # {"ble":true} when a computer is connected
```

Commands sent while no computer is connected are dropped.

> **No authentication.** Anyone on your network can move and click your mouse.
> Use it on networks you trust.

## Notes

- WiFi and BLE share one 2.4 GHz radio; expect a few ms of extra latency.
- If the computer stops seeing the mouse after reflashing, remove the device
  from its Bluetooth settings and pair again.
