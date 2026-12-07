"""Entry point of the packaged desktop app (PyInstaller)."""
import multiprocessing

if __name__ == "__main__":
    multiprocessing.freeze_support()  # the analysis and the PDF report run in spawned processes
    from openholter.desktop import main
    main()
