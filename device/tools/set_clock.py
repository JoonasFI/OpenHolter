#!/usr/bin/env python3
"""Set the OpenHolter band's clock from this computer over USB (no reset).

    python3 tools/set_clock.py [/dev/cu.usbmodem1101]

The board has no real-time clock: after a power loss it must be set again.
Needs pyserial (the ESP-IDF Python has it)."""
import glob
import sys
import time

import serial

port = sys.argv[1] if len(sys.argv) > 1 else (sorted(glob.glob("/dev/cu.usbmodem*")) or [None])[0]
if not port:
    sys.exit("no device found")
# Leave DTR and RTS as the OS opens them (both on): changing them would reset the board.
s = serial.Serial(port, 115200, timeout=0.2)
s.reset_input_buffer()
s.write(f"T{time.time():.3f}\n".encode())
end = time.time() + 2
while time.time() < end:
    line = s.readline().decode(errors="replace").strip()
    if line.startswith(("OK", "ERR")):
        print(port, line)
        sys.exit(0 if line.startswith("OK") else 1)
sys.exit("no answer")
