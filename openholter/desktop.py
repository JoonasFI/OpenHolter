"""Desktop app: the same service as `openholter run`, with an icon in the menu bar (macOS) or the
notification area (Windows, Linux). The icon shows the state, opens the interface in the browser,
switches start at login on and off, and quits. Everything stays on this computer.

The service runs in a thread of its own with its own event loop; the icon must own the main thread
(macOS requires it).
"""
from __future__ import annotations

import asyncio
import logging
import multiprocessing
import os
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
import webbrowser
from pathlib import Path
from typing import Any, Callable, Optional

from . import __version__
from .config import load_config

log = logging.getLogger("openholter.desktop")

LAUNCH_AGENT_LABEL = "fi.wilska.openholter.app"  # not the label of scripts/install-launchagent.sh
PROJECT_URL = "https://github.com/JoonasFI/OpenHolter"  # opened only when the user picks "More information"
BACKGROUND_ARG = "--background"  # given by start at login: do not open the browser


# ---------------------------------------------------------------------------- language

def ui_lang() -> str:
    """The user's interface language, Finnish or English."""
    langs = []
    if sys.platform == "darwin":
        try:
            from Foundation import NSLocale  # type: ignore
            langs = [str(x) for x in NSLocale.preferredLanguages()]
        except Exception:
            pass
    elif sys.platform == "win32":
        try:
            import ctypes
            import locale
            langs = [locale.windows_locale.get(ctypes.windll.kernel32.GetUserDefaultUILanguage(), "")]
        except Exception:
            pass
    langs += [os.environ.get(k, "") for k in ("LC_ALL", "LC_MESSAGES", "LANG")]
    for lang in langs:
        if lang:
            return "fi" if lang.lower().startswith("fi") else "en"
    return "fi"


LANG = ui_lang()


def t(fi: str, en: str) -> str:
    return fi if LANG == "fi" else en


STATES = {
    "starting": ("Käynnistyy…", "Starting…"),
    "scanning": ("Etsitään vyötä", "Looking for the strap"),
    "connecting": ("Yhdistetään", "Connecting"),
    "streaming": ("Vyö yhdistetty", "Strap connected"),
    "error": ("Virhe, yritetään uudelleen", "Error, retrying"),
    "off": ("Vyön haku pois", "Strap search off"),
}


def state_text(status: Optional[dict]) -> str:
    if status is None:
        return t("Käynnistyy…", "Starting…")
    if status.get("recording"):
        return t("Tallennetaan", "Recording")
    if str(status.get("detail", "")).startswith("vyö lepää"):  # the collector's rest after letting an unworn strap go
        return t("Vyö lepää", "Strap resting")
    fi, en = STATES.get(status.get("state", ""), (status.get("state", ""), status.get("state", "")))
    return t(fi, en)


# ---------------------------------------------------------------------------- start at login

def _app_command() -> list:
    """The command that starts this app, for start at login."""
    if getattr(sys, "frozen", False):
        return [sys.executable, BACKGROUND_ARG]
    return [sys.executable, "-m", "openholter.desktop", BACKGROUND_ARG]


def _launch_agent() -> Path:
    return Path(f"~/Library/LaunchAgents/{LAUNCH_AGENT_LABEL}.plist").expanduser()


def _autostart_desktop_file() -> Path:
    base = os.environ.get("XDG_CONFIG_HOME") or str(Path("~/.config").expanduser())
    return Path(base) / "autostart" / "openholter.desktop"


def login_item_enabled() -> bool:
    if sys.platform == "darwin":
        return _launch_agent().exists()
    if sys.platform == "win32":
        import winreg
        try:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Microsoft\Windows\CurrentVersion\Run") as k:
                winreg.QueryValueEx(k, "OpenHolter")
            return True
        except OSError:
            return False
    return _autostart_desktop_file().exists()


def set_login_item(on: bool) -> None:
    cmd = _app_command()
    if sys.platform == "darwin":
        import plistlib
        p = _launch_agent()
        if on:
            p.parent.mkdir(parents=True, exist_ok=True)
            # Only at login: no KeepAlive, so quitting from the menu really quits.
            p.write_bytes(plistlib.dumps({"Label": LAUNCH_AGENT_LABEL, "ProgramArguments": cmd,
                                          "RunAtLoad": True, "ProcessType": "Interactive"}))
        elif p.exists():
            p.unlink()
    elif sys.platform == "win32":
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Microsoft\Windows\CurrentVersion\Run", 0,
                            winreg.KEY_SET_VALUE) as k:
            if on:
                winreg.SetValueEx(k, "OpenHolter", 0, winreg.REG_SZ, subprocess.list2cmdline(cmd))
            else:
                try:
                    winreg.DeleteValue(k, "OpenHolter")
                except OSError:
                    pass
    else:
        p = _autostart_desktop_file()
        if on:
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text("[Desktop Entry]\nType=Application\nName=OpenHolter\n"
                         f"Exec={' '.join(cmd)}\nX-GNOME-Autostart-enabled=true\n")
        elif p.exists():
            p.unlink()


# ---------------------------------------------------------------------------- service thread

class Service:
    """Runs `openholter run` in a background thread and can stop it."""

    def __init__(self, cfg: Any) -> None:
        self.cfg = cfg
        self.collector: Any = None
        self.loop: Optional[asyncio.AbstractEventLoop] = None
        self.stop_event: Optional[asyncio.Event] = None
        self.ready = threading.Event()
        self.failed: Optional[BaseException] = None
        self.thread = threading.Thread(target=self._main, name="openholter-service", daemon=True)

    def start(self) -> None:
        self.thread.start()

    def _main(self) -> None:
        from .__main__ import _run

        def on_ready(collector: Any, loop: asyncio.AbstractEventLoop, stop: asyncio.Event) -> None:
            self.collector, self.loop, self.stop_event = collector, loop, stop
            self.ready.set()

        async def serve() -> None:
            await _run(self.cfg, False, stop=asyncio.Event(), on_ready=on_ready, local_only=True)

        try:
            asyncio.run(serve())
        except BaseException as e:  # shown in the menu; the log has the traceback
            log.exception("service stopped")
            self.failed = e
            self.ready.set()

    def status(self) -> Optional[dict]:
        try:
            return self.collector.status() if self.collector else None
        except Exception:
            return None

    def stop(self, timeout: float = 15.0) -> None:
        if self.loop and self.stop_event:
            self.loop.call_soon_threadsafe(self.stop_event.set)
        self.thread.join(timeout)


def url(cfg: Any) -> str:
    return f"http://127.0.0.1:{cfg.port}/"  # the desktop app listens on this computer only


def already_running(cfg: Any) -> bool:
    """Another OpenHolter (the app or the command-line service) already answers on the port."""
    try:
        with urllib.request.urlopen(url(cfg) + "api/status", timeout=1.5):
            return True
    except urllib.error.HTTPError:
        return True  # e.g. 401 behind the password: something is there
    except Exception:
        return False


def _app_browser() -> Optional[str]:
    """A Chromium browser that can open a page as an app window (--app): Edge is on every Windows 10/11."""
    import shutil
    if sys.platform == "win32":
        roots = [os.environ.get(k, "") for k in ("PROGRAMFILES(X86)", "PROGRAMFILES", "LOCALAPPDATA")]
        for root in filter(None, roots):
            for rel in (r"Microsoft\Edge\Application\msedge.exe", r"Google\Chrome\Application\chrome.exe"):
                p = Path(root) / rel
                if p.exists():
                    return str(p)
        return None
    for name in ("microsoft-edge", "google-chrome", "chromium", "chromium-browser"):
        found = shutil.which(name)
        if found:
            return found
    return None


def open_app_window(cfg: Any) -> None:
    """The interface in a window of its own, without the browser's address bar and tabs, where
    possible; otherwise in the default browser."""
    exe = _app_browser()
    if exe:
        try:
            subprocess.Popen([exe, f"--app={url(cfg)}"])
            return
        except OSError:
            log.exception("app window")
    webbrowser.open(url(cfg))


def open_folder(path: Path) -> None:
    if sys.platform == "darwin":
        subprocess.Popen(["open", str(path)])
    elif sys.platform == "win32":
        os.startfile(str(path))  # type: ignore[attr-defined]
    else:
        subprocess.Popen(["xdg-open", str(path)])


# ---------------------------------------------------------------------------- icon

def icon_image(template: bool) -> Any:
    """A small ECG trace. On macOS a template image (black on clear), which the menu bar
    colours for light and dark mode; elsewhere red, which shows on light and dark taskbars."""
    from PIL import Image, ImageDraw
    s = 64
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    pts = [(2, 36), (16, 36), (21, 30), (26, 36), (30, 36), (34, 8), (39, 56), (43, 36), (50, 36), (54, 31), (58, 36), (62, 36)]
    d.line(pts, fill=(0, 0, 0, 255) if template else (220, 40, 40, 255), width=6, joint="curve")
    return img


def run_tray(service: Service, cfg: Any, open_browser: bool) -> None:
    """The icon and its menu; `open_browser` opens the interface once the service is up."""
    if sys.platform == "darwin":
        from . import desktop_mac
        return desktop_mac.run(service, cfg, open_window=open_browser)
    import pystray
    from pystray import Menu, MenuItem as Item

    def label(_: Any) -> str:
        if service.failed:
            return t("Palvelu pysähtyi, katso loki", "Service stopped, see the log")
        return state_text(service.status())

    def do_open(*_: Any) -> None:
        open_app_window(cfg)

    def do_login(icon: Any, _: Any) -> None:
        try:
            set_login_item(not login_item_enabled())
        except Exception:
            log.exception("start at login")
        icon.update_menu()

    def do_quit(icon: Any, _: Any) -> None:
        icon.title = t("Lopetetaan…", "Quitting…")
        service.stop()
        icon.stop()

    menu = Menu(
        Item(t("Avaa OpenHolter", "Open OpenHolter"), do_open, default=True),
        Item(t("Avaa selaimessa", "Open in the browser"), lambda *_: webbrowser.open(url(cfg))),
        Item(label, None, enabled=False),
        Menu.SEPARATOR,
        Item(t("Käynnistä kirjautuessa", "Start at login"), do_login, checked=lambda _: login_item_enabled()),
        Item(t("Näytä tallenteiden kansio", "Show the recordings folder"), lambda *_: open_folder(cfg.home)),
        Item(t("Näytä loki", "Show the log"), lambda *_: open_folder(cfg.logs_dir)),
        Menu.SEPARATOR,
        Item(f"OpenHolter {__version__}", None, enabled=False),
        Item(t("Lisätietoja…", "More information…"), lambda *_: webbrowser.open(PROJECT_URL)),
        Menu.SEPARATOR,
        Item(t("Lopeta", "Quit"), do_quit),
    )
    icon = pystray.Icon("OpenHolter", icon_image(sys.platform == "darwin"), "OpenHolter", menu)

    def watch(icon: Any) -> None:
        icon.visible = True
        if open_browser:
            service.ready.wait(20)
            if not service.failed:
                do_open()
        last = None
        while service.thread.is_alive() or service.failed:
            text = label(None)
            if text != last:
                icon.title = f"OpenHolter: {text}"
                icon.update_menu()
                last = text
            time.sleep(2)

    icon.run(setup=watch)


# ---------------------------------------------------------------------------- main

def main(argv: Optional[list] = None) -> None:
    argv = sys.argv[1:] if argv is None else argv
    background = BACKGROUND_ARG in argv
    cfg = load_config()
    from .__main__ import setup_logging
    setup_logging(cfg, stderr=not getattr(sys, "frozen", False))
    if already_running(cfg):
        if not background:
            webbrowser.open(url(cfg))
        return
    log.info("desktop app %s, data in %s", __version__, cfg.home)
    service = Service(cfg)
    service.start()
    run_tray(service, cfg, open_browser=not background)


if __name__ == "__main__":
    multiprocessing.freeze_support()  # the analysis runs in spawned processes
    main()
