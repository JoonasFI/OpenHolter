"""Entry point of the packaged desktop app (PyInstaller)."""
import multiprocessing
import os
import sys

if __name__ == "__main__":
    # A windowed Windows app has no console: sys.stdout and sys.stderr are None, and any library
    # that writes to them or asks isatty() would fail. The log file is the record anyway.
    for name in ("stdout", "stderr"):
        if getattr(sys, name) is None:
            setattr(sys, name, open(os.devnull, "w"))
    multiprocessing.freeze_support()  # the analysis and the PDF report run in spawned processes
    from openholter.desktop import main
    main()
