#!/bin/sh
# Build and flash the band, no buttons needed.
#
# The running app shows up as "OpenHolter band" (TinyUSB: a disk + a serial port). "B" on
# its serial port hands the USB socket to the ESP32's own USB-Serial-JTAG (shows up as
# "USB JTAG_serial debug unit"); esptool then resets the chip into download mode through
# it and flashes. A restart from software cannot enter download mode on this board.
#
# If the app does not answer (stuck): cable out, hold PWR (2 o'clock, USB down) until the
# screen goes off, hold BOOT (5 o'clock) and press PWR ~1 s, release, plug the cable, run
# this again.
#   tools/flash.sh
set -e
cd "$(dirname "$0")/../firmware"
. ~/esp/esp-idf-v5.5/export.sh >/dev/null 2>&1
idf.py build >/dev/null
cd build
exec ~/.espressif/python_env/idf5.5_py3.9_env/bin/python - <<'PYEOF'
import glob, os, subprocess, sys, time
import serial

PY = os.path.expanduser("~/.espressif/python_env/idf5.5_py3.9_env/bin/python")

def jtag_port():
    ports = [p for p in glob.glob("/dev/cu.usbmodem*") if not p.endswith("1234561")]
    return ports[0] if ports else None

port = jtag_port()
for attempt in range(3):
    if port:
        break
    app = glob.glob("/dev/cu.usbmodem1234561")
    if app:
        try:
            s = serial.Serial(app[0], 115200, timeout=0.2)   # DTR/RTS left alone: no reset
            s.write(b"B\n")
            time.sleep(0.2)
            s.close()
            print("USB handed over by the app")
        except Exception as e:
            print(app[0], e)
    t = time.time()
    while time.time() - t < 5 and not port:
        time.sleep(0.05)
        port = jtag_port()
if not port:
    sys.exit("The board did not show its USB-Serial-JTAG port. If it is stuck: cable out, hold PWR "
             "(2 o'clock) until the screen goes off, hold BOOT (5 o'clock) + press PWR ~1 s, release, "
             "plug the cable, run this again.")
print("flashing on", port)
r = subprocess.run([PY, "-m", "esptool", "--chip", "esp32s3", "-p", port, "-b", "460800",
                    "--before", "default_reset", "--after", "hard_reset", "write_flash", "@flash_args"])
sys.exit(r.returncode)
PYEOF
