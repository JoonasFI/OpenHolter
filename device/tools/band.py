#!/usr/bin/env python3
"""Send one command line to the band over its USB serial port and print the answer.

    python3 tools/band.py '?'      clock, storage, recording, resume note
    python3 tools/band.py L        sessions with sizes
    python3 tools/band.py M        newest meta.json
    python3 tools/band.py R        restart
Opening the port does not reset the board."""
import glob
import sys
import time

import serial

cmd = sys.argv[1] if len(sys.argv) > 1 else "?"
ports = sorted(glob.glob("/dev/cu.usbmodem*"))
if not ports:
    sys.exit("no device found")
s = serial.Serial(ports[-1], 115200, timeout=0.3)
s.reset_input_buffer()
s.write(cmd.encode() + b"\n")
end, out = time.time() + 3, b""
while time.time() < end:
    out += s.read(4096)
    if b"OK " in out.split(b"\n")[-2:][0] if out.count(b"\n") else False:
        break
print(out.decode(errors="replace").rstrip())
