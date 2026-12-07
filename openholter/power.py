"""Keep the computer awake while recording (or while the app runs).

- macOS:   caffeinate(8) -i -s, tied to our PID so it exits if we die; only -s when on the charger
           (caffeinate -s holds only while the Mac runs on AC power)
- Windows: SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED) held by a small
           dedicated thread (the flag is per thread and the HTTP handlers run on a pool)
- Linux:   systemd-inhibit --what=sleep:idle around a process that exits with ours
The display may still turn off; only system sleep is blocked. With `ac_only`, Windows and Linux
check the power source every 30 seconds and hold only while it is AC.
"""
from __future__ import annotations

import logging
import os
import shutil
import subprocess
import sys
import threading
from typing import Optional

log = logging.getLogger(__name__)

ES_CONTINUOUS = 0x80000000
ES_SYSTEM_REQUIRED = 0x00000001


def on_ac_power() -> bool:
    """The computer runs on the charger (or has no battery). Unknown counts as yes."""
    if sys.platform == "win32":
        import ctypes

        class Status(ctypes.Structure):
            _fields_ = [("ACLineStatus", ctypes.c_ubyte), ("BatteryFlag", ctypes.c_ubyte),
                        ("BatteryLifePercent", ctypes.c_ubyte), ("SystemStatusFlag", ctypes.c_ubyte),
                        ("BatteryLifeTime", ctypes.c_ulong), ("BatteryFullLifeTime", ctypes.c_ulong)]
        st = Status()
        if not ctypes.windll.kernel32.GetSystemPowerStatus(ctypes.byref(st)):  # type: ignore[attr-defined]
            return True
        return st.ACLineStatus != 0
    if sys.platform == "darwin":
        try:
            out = subprocess.run(["pmset", "-g", "batt"], capture_output=True, text=True, timeout=5).stdout
            return "Battery Power" not in out
        except Exception:
            return True
    from pathlib import Path
    mains = [d for d in Path("/sys/class/power_supply").glob("*") if (d / "type").exists()
             and (d / "type").read_text().strip() == "Mains"]
    if not mains:
        return True
    return any((d / "online").exists() and (d / "online").read_text().strip() == "1" for d in mains)


class SleepGuard:
    def __init__(self) -> None:
        self._proc: Optional[subprocess.Popen] = None
        self._thread: Optional[threading.Thread] = None
        self._stop = threading.Event()
        self._watch: Optional[threading.Thread] = None
        self._watch_stop = threading.Event()
        self.ac_only = False

    @property
    def active(self) -> bool:
        if self._thread is not None:
            return self._thread.is_alive()
        return self._proc is not None and self._proc.poll() is None

    @property
    def supported(self) -> bool:
        if sys.platform == "darwin":
            return shutil.which("caffeinate") is not None
        if sys.platform == "win32":
            return True
        return shutil.which("systemd-inhibit") is not None

    def hold(self, ac_only: bool = False) -> None:
        """Keep the computer awake until release(); with ac_only only while on the charger."""
        if ac_only != self.ac_only:
            self.release()
        self.ac_only = ac_only
        if ac_only and sys.platform != "darwin":
            if self._watch is None or not self._watch.is_alive():
                self._watch_stop.clear()
                self._watch = threading.Thread(target=self._watch_power, name="sleep-guard-ac", daemon=True)
                self._watch.start()
            return
        self._hold_now()

    def _watch_power(self) -> None:
        while not self._watch_stop.is_set():
            try:
                if on_ac_power():
                    self._hold_now()
                else:
                    self._release_now()
            except Exception:
                log.exception("power source check")
            self._watch_stop.wait(30)
        self._release_now()

    def _hold_now(self) -> None:
        if self.active:
            return
        if sys.platform == "win32":
            self._hold_windows()
        elif sys.platform == "darwin":
            flags = ["-s"] if self.ac_only else ["-i", "-s"]
            self._spawn(["caffeinate", *flags, "-w", str(os.getpid())], "caffeinate")
        else:
            # `tail --pid` ends when we do, which releases the inhibitor lock
            self._spawn(["systemd-inhibit", "--what=sleep:idle", "--who=OpenHolter", "--why=Recording ECG", "--mode=block",
                         "tail", f"--pid={os.getpid()}", "-f", "/dev/null"], "systemd-inhibit")

    def _spawn(self, cmd: list, name: str) -> None:
        exe = shutil.which(cmd[0])
        if not exe:
            log.warning("%s not found; system sleep is not prevented", name)
            return
        self._proc = subprocess.Popen([exe, *cmd[1:]])
        log.info("sleep prevention on (%s pid %s)", name, self._proc.pid)

    def _hold_windows(self) -> None:
        import ctypes

        self._stop.clear()

        def keep_awake() -> None:
            k32 = ctypes.windll.kernel32  # type: ignore[attr-defined]
            k32.SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED)
            self._stop.wait()
            k32.SetThreadExecutionState(ES_CONTINUOUS)

        self._thread = threading.Thread(target=keep_awake, name="sleep-guard", daemon=True)
        self._thread.start()
        log.info("sleep prevention on (SetThreadExecutionState)")

    def release(self) -> None:
        if self._watch is not None:
            self._watch_stop.set()
            self._watch.join(timeout=2)
            self._watch = None
        self._release_now()

    def _release_now(self) -> None:
        if self._thread is not None:
            self._stop.set()
            self._thread.join(timeout=2)
            self._thread = None
            log.info("sleep prevention off")
        if self._proc is not None:
            self._proc.terminate()
            self._proc = None
            log.info("sleep prevention off")
