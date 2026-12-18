# OpenHolter recorder: a round device of your own

🇫🇮 [Suomeksi](README.fi.md)

A small, separate ECG recorder for the Polar H10. It runs on the Waveshare ESP32-S3-Touch-AMOLED-1.75C, a ready-made
board with a round touch screen. The device connects to the strap over Bluetooth, shows the ECG and the heart rate, and
stores the recording in its own memory. Afterwards you move the recording to your computer over USB, and OpenHolter analyses it.

![Live, symptom mark and night theme](docs/device.png)

*The pictures are from the simulator, not real patient data.*

> [!IMPORTANT]
> **Beta, for research and personal use. Not a medical device.** The device does not diagnose, does not raise alarms and does not
> replace a doctor's assessment. In an emergency, call your local emergency number (112 in Europe, 911 in the US).
>
> This is an independent project. It is not a product of, or endorsed by, Waveshare or Polar.

## Why a separate recorder

A computer has to stay within Bluetooth range of the strap. A small device moves with you, so you can also record at work,
on a walk or while travelling, without keeping a computer nearby or using up your phone's battery. The board is a good fit for this:

- **Everything on one board:** screen, touch, Bluetooth, memory and battery management. No soldering and no separate parts.
- **Room for a recording:** 27 MB is reserved for recordings. One hour takes about 2 MB, so about 15 hours fit at a time. A full day does not.
- **A screen you can read at a glance:** recording state, heart rate and ECG, and a button for marking a symptom.
- **Open:** the recording format is [documented](../docs/FORMAT.en.md) and the firmware is in this folder, so you can change both.

| Part | |
|---|---|
| Board | Waveshare ESP32-S3-Touch-AMOLED-1.75C |
| Processor | ESP32-S3, 32 MB flash, 8 MB PSRAM |
| Screen | 1.75" round AMOLED, 466 × 466, CO5300 |
| Touch | CST9217 |
| Power management | AXP2101 |
| Strap | Polar H10 (ECG 130 Hz, accelerometer 50 Hz, heart rate) |

**Battery life:** we do not give a figure yet. It depends on the battery, the brightness and how often the screen is on.
If you build one, please tell us in the [issues](https://github.com/JoonasFI/OpenHolter/issues) which battery you used and how long it lasted.
Please do not post your ECG or other health data publicly.

## Use

1. Moisten the strap's electrodes and put it on. Choose your strap in the device's settings.
2. Press the start button, or let the recording start by itself after 10 seconds of steady skin contact.
3. Press *Merkitse oire* (Mark symptom) when you feel something. You can undo the mark for five seconds.
4. To stop, hold the status line at the top and confirm. The screen locks during a recording: hold the lock to open it.
5. Connect the device to the computer with a USB data cable. It shows up as the disk **OPENHOLTER**.
6. Drag the recording's folder from the disk onto OpenHolter's Recordings page, or choose Import there. Eject the disk before
   you unplug the cable.

The disk is available only when no recording is running.

To try the device without a strap, turn on *Demovyö* (Demo strap) at the end of the settings. It shows a simulated ECG, and its
recordings are marked "Demo".

## Known limits

- **Testing is still limited.** Pairing, live data and short recordings have been tried with a real device and a real H10. Not yet
  confirmed: moving a real strap's recording from the device into
  OpenHolter, recordings of many hours, reconnecting to the strap in the middle of a recording, turning the device off from the
  settings, and what happens when the battery runs out. Do not rely on it as your only recorder.
- Holding the PWR button cuts the power without closing the recording. The recording continues or is closed at the next start, and its
  last moments may be missing.
- If you eject the disk and record with the cable still connected, the disk comes back only when you plug the cable in again.
- Recordings are stored unencrypted on the device. Anyone who connects it to a computer can read them.
- The device's interface is in Finnish only for now.
- The board has no real-time clock. After a power loss the time must be set again, from the computer or by hand. If a recording
  started without the time set, OpenHolter marks its times as an estimate. The duration is still right.
- The limits for activity (still, walking, running) and upright posture have not been checked properly with a real strap.
- The firmware has to be built and flashed from source.

## Build and flash

You need macOS or Linux and [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/get-started/) 5.5 in
`~/esp/esp-idf-v5.5`. `tools/flash.sh` has been used on macOS only. First fetch the LVGL graphics library, which is not stored in this repository:

```bash
cd device
tools/get_lvgl.sh
```

Then build:

```bash
. ~/esp/esp-idf-v5.5/export.sh
idf.py -C firmware set-target esp32s3
idf.py -C firmware build
```

**The first time** the board still runs its factory program. Put it in download mode: unplug the cable, hold PWR until the
screen goes off, hold BOOT and press PWR for about a second, release both and plug the cable in. Flash with
`idf.py -C firmware flash`. With the USB socket down and the screen facing you, PWR is at 2 o'clock and BOOT at 5 o'clock.

**After that** no buttons are needed:

```bash
tools/flash.sh               # build, hand the USB socket over, flash
python3 tools/set_clock.py   # set the clock from this computer
python3 tools/band.py '?'    # clock, storage, recording
python3 tools/band.py L      # recordings with sizes
```

The Python tools need `pyserial`, which the ESP-IDF Python already has. If the app is stuck, use the download mode above and run
`tools/flash.sh`.

Flashing replaces the factory program. Move your recordings to the computer before you update.

## Try it without the device

The same interface and recorder run in a window on a computer, with a simulated strap:

```bash
brew install cmake pkg-config sdl2
tools/get_lvgl.sh
cmake -S . -B build && cmake --build build -j8
./build/holter_sim
```

Keys: `c` skin contact, `v` extra beat, `e` still → walk → run, `l` lying, `n` night theme, `s` sun theme, `d` Bluetooth link,
`u` USB cable, `b` low battery, `w` wake, `k` lock, `1/2/3` pages, `q` quit. `./build/holter_sim --help` lists the screenshot options.

## How it is built

| Path | What |
|---|---|
| `core/` | Portable C: Polar protocol, OpenHolter recording format, recordings, settings, activity, simulated strap |
| `ui/` | The interface on LVGL. Colours and sizes come from `ui/oh_tokens.h`, see the [design system](../docs/DESIGN.md) |
| `sim/` | The simulator window and screenshots |
| `firmware/main/` | The parts for this board: screen, touch, Bluetooth, USB, battery and storage |
| `firmware/components/esp_tinyusb/` | Espressif's component with two changes, see its `OPENHOLTER.md` |
| `tools/` | Flashing, clock and diagnostics over USB |

The device writes the same format as the desktop app: `meta.json` and hourly `chunk-NNNN.rec.gz` files. An interrupted recording
(a restart or a power cut) continues as the same recording.

## Licences

The recorder's own code is under the same licence as the rest of OpenHolter, AGPL-3.0-or-later. Third-party parts are listed in
[THIRD_PARTY.md](THIRD_PARTY.md).
