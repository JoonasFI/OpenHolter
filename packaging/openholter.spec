# PyInstaller recipe for the desktop app: `pyinstaller packaging/openholter.spec` from the repo root.
# macOS gives dist/OpenHolter.app, Windows and Linux dist/OpenHolter/.
import os
import sys
from pathlib import Path

from PyInstaller.utils.hooks import collect_data_files, collect_submodules

ROOT = Path(SPECPATH).parent
ICONS = Path(os.environ.get("OPENHOLTER_BUILD", Path.home() / "Library/Caches/openholter-build")) / "icons"
ICON = ICONS / ("OpenHolter.icns" if sys.platform == "darwin" else "OpenHolter.ico")
ICON = str(ICON) if ICON.exists() else None
SIGN = os.environ.get("OPENHOLTER_SIGN_IDENTITY", "")  # "Developer ID Application: …" for a release, empty = ad hoc
sys.path.insert(0, str(ROOT))
from openholter import __version__  # noqa: E402

hidden = collect_submodules("uvicorn") + collect_submodules("bleak")
if sys.platform == "darwin":
    hidden += ["AppKit", "Foundation", "WebKit", "openholter.desktop_mac"]
elif sys.platform == "win32":
    # bleak's Windows backend talks to the Bluetooth stack through the winrt projection packages
    hidden += ["pystray", "pystray._win32"] + collect_submodules("winrt")
else:
    hidden += ["pystray", "pystray._appindicator", "pystray._gtk", "pystray._xorg"]

a = Analysis(
    [str(ROOT / "packaging" / "openholter_app.py")],
    pathex=[str(ROOT)],
    datas=[(str(ROOT / "openholter" / "static"), "openholter/static")] + collect_data_files("reportlab"),
    hiddenimports=hidden,
    excludes=["tkinter", "scipy", "neurokit2", "wfdb", "pandas", "matplotlib", "IPython", "pytest"],
)
pyz = PYZ(a.pure)
exe = EXE(pyz, a.scripts, [], exclude_binaries=True, name="OpenHolter", console=False, icon=ICON,
          argv_emulation=False, codesign_identity=SIGN or None,
          entitlements_file=str(ROOT / "packaging" / "entitlements.plist") if SIGN else None)
coll = COLLECT(exe, a.binaries, a.datas, name="OpenHolter")
# Windows and Linux: the folder dist/OpenHolter/ with OpenHolter(.exe) inside; packaging/build_windows.ps1 zips it

if sys.platform == "darwin":
    app = BUNDLE(
        coll,
        name="OpenHolter.app",
        bundle_identifier="fi.wilska.openholter",
        icon=ICON,
        version=__version__,
        info_plist={
            "CFBundleName": "OpenHolter",
            "CFBundleDisplayName": "OpenHolter",
            "CFBundleShortVersionString": __version__,
            "CFBundleVersion": __version__,
            "LSUIElement": True,  # lives in the menu bar, no Dock icon
            "LSMinimumSystemVersion": "11.0",
            "NSHighResolutionCapable": True,
            "NSBluetoothAlwaysUsageDescription":
                "OpenHolter yhdistää Polar H10 -sykevyöhön Bluetoothilla ja tallentaa EKG:n tälle koneelle. "
                "OpenHolter connects to the Polar H10 strap over Bluetooth and records the ECG on this computer.",
        },
    )
