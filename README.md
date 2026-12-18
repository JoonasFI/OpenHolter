# OpenHolter

**An open-source ECG recorder for the Polar H10 chest strap: every beat analysed, every result openly validated.**

🇫🇮 [Suomeksi](README.fi.md)

**Latest version: 0.8.0 (analysis version 8).** [What changed](CHANGELOG.md) · [Releases](https://github.com/JoonasFI/OpenHolter/releases)

![Live view](docs/screenshots/en/live.png)

OpenHolter turns a Polar H10 heart-rate strap and a computer into a Holter-style ECG recorder.
The strap streams its single-lead ECG (130 Hz) and accelerometer over Bluetooth; the computer records for as long as you like,
finds every heartbeat in the ECG, flags extra beats (VES/SVES), tells you which body posture they happen in,
and gives you a PDF report with the full ECG for your doctor. All data stays on your own computer: no cloud, no account, no telemetry.

> [!IMPORTANT]
> **For research and personal use only. Not a medical device.**
>
> OpenHolter is an open-source research project. It is not intended to diagnose, treat, monitor or prevent any disease,
> and its results do not replace a doctor's assessment. Do not change your medication or treatment based on them.
> OpenHolter cannot detect a heart attack and does not alert you to dangerous arrhythmias.
>
> **If you have heart symptoms, such as chest pain or pressure, shortness of breath, fainting or dizziness, contact a doctor.
> In an emergency, call your local emergency number (112 in Europe, 911 in the US).**
>
> The raw ECG is always kept in full, so the automatic analysis is an extra layer that never replaces looking at the trace.

## Results at a glance

The beat analysis has been tested the way commercial arrhythmia algorithms are: against cardiologist-labelled reference
databases, following ANSI/AAMI EC57: the [MIT-BIH Arrhythmia Database](https://physionet.org/content/mitdb/1.0.0/), the
[St Petersburg INCART 12-lead Arrhythmia Database](https://physionet.org/content/incartdb/1.0.0/), the
[MIT-BIH Supraventricular Arrhythmia Database](https://physionet.org/content/svdb/1.0.0/) (SVDB) and the
[MIT-BIH Atrial Fibrillation Database](https://physionet.org/content/afdb/1.0.0/) (AFDB), all from PhysioNet.
Analysis version 6 was tuned only on half of MIT-BIH (DS1). **SVDB and AFDB are the clean test:** they were opened only after the
parameters were locked. MIT-BIH and INCART had been seen with the previous version, so their figures are probably optimistic.

| Sensitivity / precision | **SVDB, clean test** (78 recordings) | MIT-BIH (44 recordings) | INCART (75 recordings) |
|---|---:|---:|---:|
| **Beat (QRS) detection** | **99.9 % / 99.4 %** | 99.9 % / 99.7 % | 99.8 % / 99.0 % |
| **VES** (ventricular extra beats) | **59.6 % / 79.5 %** | 82.4 % / 90.8 % | 78.1 % / 89.9 % |
| VES, typical single beat + pause | 88.5 % | 96.0 % | 92.3 % |
| **SVES** (supraventricular extra beats) | **53.6 % / 75.1 %** | 32.9 % / 69.4 % | 87.6 % / 66.3 % |
| SVES, typical single beat + pause | 90.8 % | 90.0 % | 98.0 % |

Atrial fibrillation on AFDB, clean test (233 hours, second by second): **80.7 % / 99.1 %**.

- **Beats are found reliably**: 99.8–99.9 % of all heartbeats, with few false detections.
- **Typical single extra beats**, the most common kind, are found in about 9 out of 10 cases.
- **Overall VES and SVES counts are still indicative**: on the clean test about 60 % of VES and 54 % of SVES beats were found, and
  about 8 out of 10 VES marks and 3 out of 4 SVES marks were right. See [Known weaknesses](#known-weaknesses-and-what-comes-next).

**New in analysis version 6:** a new beat detector, whose threshold follows the latest beats, took QRS sensitivity on MIT-BIH from 97.4 % to
99.9 %. On the clean test, typical single SVES rose from 63 % to 91 %. Atrial fibrillation now requires a missing P wave, which took
its precision on the clean test from 95 % to 99 %. Overall VES did not improve on the clean test (61.9 / 82.2 % → 59.6 / 79.5 %).

Full method, per-record tables and how to rerun the test yourself: [docs/VALIDATION.en.md](docs/VALIDATION.en.md).
The numbers are for the algorithm on reference Holter recordings; the H10's chest lead is different (see below).

## New in 0.8.0

Happy holidays! This is the biggest update so far. [All changes](CHANGELOG.md)

**A recorder of your own.** OpenHolter now also runs on a small round device, the Waveshare ESP32-S3-Touch-AMOLED-1.75C. It is a good
way to build a separate recorder that moves with you: screen, Bluetooth, memory and battery management are on one board, and nothing
needs soldering. Record on the move, then connect it over USB and analyse the recording on your computer. Beta, built from source:
[the round recorder](device/README.md).

[![The round recorder](device/docs/device.png)](device/README.md)

**One look on every screen.** The desktop app, the browser and the round recorder share a new design system.
[See how it works](docs/DESIGN.md).

**Coming: an iPhone recorder** that works together with OpenHolter on your computer.

## ECG review

*All screenshots use the built-in simulator, not real patient data.*

![ECG review](docs/screenshots/en/viewer.png)

ECG review shows a whole recording on one screen of about 15 inches, and it is built for finding the abnormal parts quickly.
Open it with the **Review ECG** button on a recording's page.

- **Numbered findings:** runs, couplets, VES, SVES, irregular rhythm, the longest pauses and the heart-rate extremes, in time order.
  Filters, go to a number (#), and N/P for next and previous.
- **The whole night at a glance:** posture, heart rate and the RR intervals as dots or as a density map. Extra beats and pauses stand
  out from the whole night.
- **Zoom ladder:** whole night → 10 min → 2 min → ECG. Boxes show what the next level magnifies, and every level can be dragged.
- **The ECG at full resolution:** beat classes (N, V, S) and RR intervals between the beats, calipers (ms and /min, snapping to R peaks),
  gain 5, 10 or 20 mm/mV, playback at 1–30×, and a stop or a smooth slow-down at findings.
- **Posture** as a 3D figure and as an arrow at the centre line.
- **Beat shapes:** beats grouped by shape (usual, unusual, each VES shape and SVES) with the median shape and examples.
- **Eye-saver mode** for long reading sessions, and keyboard shortcuts for everything (? for help).

![Beat shapes and eye-saver mode](docs/screenshots/en/viewer-shapes.png)

## Screenshots

*All screenshots use the built-in simulator, not real patient data.*

| | |
|---|---|
| ![A recording](docs/screenshots/en/recording.png) | ![Recordings and trends](docs/screenshots/en/recordings.png) |
| **A recording:** posture, heart rate and ECG timeline, symptom marks, the ECG at full resolution with VES marked, and the analysis by posture. | **Recordings and trends** across recordings. |
| ![PDF report](docs/screenshots/en/pdf.png) | ![Settings](docs/screenshots/en/settings.png) |
| **PDF report** for your doctor: summary, ECG strips at 25 mm/s and full disclosure of the whole recording. | **Settings:** theme, lock your own strap, automatic recording, sleep prevention, when to analyse, trash. |
| ![Posture calibration](docs/screenshots/en/calibration.png) | ![Phone](docs/screenshots/en/mobile.png) |
| **Posture calibration** with a 3D figure; the phone works as a remote control. | **On the phone:** contact, recording and heart rate at a glance; press *Mark symptom* when you feel something. |
| ![Light theme](docs/screenshots/en/light.png) | |
| **Light theme:** automatic with the operating system, or pick dark or light. | |

## Features

- **Live view:** ECG sweep, heart rate, RR intervals, electrode contact and Bluetooth link quality, and a 3D figure of your posture.
  Nothing is shown until the strap reports skin contact.
- **Automatic recording** when the strap is put on (10 s of steady skin contact), automatic stop when it is taken off. Can be switched off.
- **Analysis** (daily, never during a recording, or from a button): R peaks from the ECG, premature beats classified as VES/SVES by QRS shape,
  couplets, runs and bigeminy, extra beats by posture and by hour, HRV (RMSSD/SDNN).
  Irregular-rhythm episodes (compatible with atrial fibrillation) and runs of ≥ 3 extra beats are reported (indicative).
- **Posture** from the accelerometer, with a guided calibration and retro-calibration from a recording.
- **Breathing rate** in one-minute windows from chest movement, R-peak height and RR intervals (indicative). In a clean test on CEBS 92 % of estimates were within 2 /min of the reference, see [validation](docs/VALIDATION.en.md#breathing-rate-method-version-2).
- **Symptom marker:** "Mark symptom", which can be undone for five seconds. The recording shows what the ECG did at that moment.
- **ECG review:** the whole recording on one screen, numbered findings, RR plot, zoom ladder, calipers and beat shapes (see above).
- **ECG playback:** play a recording at 1–30× speed, optionally stopping or slowing down at every extra beat and symptom mark. The exact time is shown above the centre line.
- **PDF report:** summary, ECG strips (symptom marks, runs, couplets, extra-beat examples and hourly samples) and full disclosure.
- **Trends** across recordings, **trash** with 30-day retention, **settings** in the browser.
- **Finnish and English** user interface and PDF (switch in the top bar).
- **Analysis improves retroactively:** it is always recomputed from the raw data, so a better version also re-analyses old recordings.
- **Validated openly** against the MIT-BIH, INCART, SVDB and AFDB databases.

## Known weaknesses and what comes next

We publish the weaknesses with the same care as the strengths. In version 6:

- **The VES count is probably too low, and some marks are wrong.** On the clean test about 40 % of VES beats were missed and about 1 in 5
  marks was false. The result varies a lot by dataset (MIT-BIH finds 82 %).
- **The SVES count can be wrong in both directions.** On the clean test about half were found, and about 1 in 4 marks was false.
  Recordings where an atrial beat is the dominant rhythm (MIT-BIH 232, SVDB 822) go almost entirely undetected. A single fault can also
  reject a whole run: in SVDB record 865 about 1,000 beats went unmarked.
- **Irregular-rhythm (atrial fibrillation) detection is indicative only.** False alarms are rare on the clean test, but over half of the
  fibrillation was missed in 5 of its 23 recordings. On INCART it found 28 %, and on MIT-BIH 1 in 4 reported beats was false.
- **Different device, different lead.** The reference databases were recorded with Holter devices using limb leads.
  The H10 records one chest lead at 130 Hz, which shows P waves and QRS shape less clearly than a 12-lead ECG.
  The accuracy with the strap itself has not yet been measured against a reference.
- **No ST analysis.** Polar gives the H10's ECG bandwidth as 0.7–40 Hz. A high-pass filter that high distorts the ST segment
  (diagnostic ECG uses 0.05 Hz), so ST elevation or depression cannot be judged from the strap's ECG. OpenHolter does not
  analyse ST, and an apparent ST change in the trace should not be read as one. Beat detection is not affected.
- **What this means in practice:** the automatic marks guide where to look; they do not replace looking.
  A missed extra beat is still in the trace, just not highlighted. That is why the full ECG is in the report and why
  symptom marks matter: they point to the moments worth checking.

**Plan for the next version:**

1. **Runs that survive one fault:** a single problem beat must no longer reject a whole run (SVDB 865).
2. **Better atrial fibrillation detection:** fewer missed episodes, also where the ventricular response is fairly even.
3. **Fewer missed and false VES:** several beat templates per recording instead of one, and better detection of ventricular runs.
4. **Validation with the strap itself:** recordings with the H10 worn together with a clinical Holter, compared beat by beat.
   The P-wave limit in particular has been checked only on Holter leads.
5. **Same rules as now:** tuning only on DS1, a new untouched test dataset used once after the parameters are locked, and every
   result published, including the ones that get worse.

Contributions to any of these are very welcome, see [CONTRIBUTING.md](CONTRIBUTING.md).

## Testers wanted: your own H10

All testing with a real strap so far has used one person's recordings. If you have a Polar H10, please try OpenHolter and tell us
how it works for you. Most valuable:

- **Do installation and recording work** on your computer (macOS, Windows or Linux, the machine and the H10's firmware version)?
- **Do the beats look right:** is every beat found, and do the VES and SVES marks fall on the right beats when you look at the ECG yourself?
- **Beat shapes:** how many beats end up as "unusual shape"? The limits were set on one person's recordings.
- **Clinical comparison:** if you wore a doctor's Holter at the same time, what it found compared with OpenHolter is the most valuable of all.

Report back in the [GitHub issues](https://github.com/JoonasFI/OpenHolter/issues). **Please don't post your ECG or other health data
publicly.** Counts, times and a description are enough. If you'd like to share a recording for development, let's agree on that separately.

## Structure

```
openholter/
  pmd.py         Polar PMD protocol: commands, frame decoding (ECG int24 µV, ACC int16 mG), heart rate service
  collector.py   bleak connection, reconnection, watchdog, sessions, skin-contact logic, resume after a crash
  storage.py     session folders, hourly gzip chunks, metadata as JSON
  sessions.py    decoding a recording into a timeline, decimation, summaries
  beats.py       R-peak detection and extra-beat classification from the ECG
  analysis.py    analysis process: posture, extra beats, HRV, per posture / per hour
  marks.py       marks made by hand on detections (certain, noise)
  posture.py     calibration and posture classification
  report.py      PDF report (reportlab)
  validation.py  MIT-BIH validation (own WFDB readers)
  live.py        live buffers and WebSocket fan-out
  server.py      FastAPI + basic auth
  i18n.py        server-side language (error messages, PDF)
  power.py       sleep prevention on macOS, Windows and Linux
  simulator.py   synthetic H10 for development (same bytes as the real strap)
  static/        user interface (no build step, no CDN); i18n.js + i18n-en.js for languages
design/          colours, sizes and durations shared by every surface (tokens.json)
device/          the round ESP32-S3 recorder: firmware, interface and simulator
scripts/         deploy, LaunchAgent install/uninstall, Blender script for the 3D figure
tests/           protocol, storage, analysis and report tests
docs/            validation report and results
```

One process runs both the collector and the web server in a single asyncio loop. Analyses and PDFs run in a
separate low-priority process.

### Storage format

```
~/openholter-data/
  config.json
  logs/openholter.log                rotated, 5 × 5 MB
  calibrations/                      one file per posture calibration
  sessions/2026-10-28_231900/
    meta.json                        start/end, device, settings, connection periods and gaps, events
    chunk-0000.rec.gz                one per hour, raw BLE notifications + timestamps
    cache/                           derived data, can be deleted at any time
```

Every record holds the wall-clock time (`time.time_ns`), a monotonic time and the raw PMD or HR notification as it was received.
Sample timing comes from the H10's own clock, not from an assumed 130 Hz: Polar specifies 130 Hz ± 2 % (± 5 % at extreme
temperatures), so the actual rate is measured from the strap's timestamps for every connection. The strap's clock also drifts
against the computer's and resets when the strap switches off, so wall-clock time is fitted to it per connection with a linear
drift correction. Over a night the error stays within a fraction of a second instead of growing to minutes.
The gzip stream is flushed every 2 s, so a crash loses at most a couple of seconds, and even an unfinished file can be read.
About 2 MB per hour.

## Development (without a strap)

```bash
python3 -m venv .venv && .venv/bin/pip install -e .
export OPENHOLTER_HOME=/tmp/openholter-dev
.venv/bin/python -m openholter simulate-night --hours 7.5      # a ready simulated recording
.venv/bin/python -m openholter run --simulate                  # live simulator, http://localhost:8765
.venv/bin/python tests/test_pipeline.py
```

The simulator produces the same bytes as the H10, so the whole chain from the parser to the UI is exercised for real.
A simulated recording has posture changes, extra beats, an electrode coming loose and a Bluetooth gap; the true times
of the extra beats are written to `simulation_truth.json`.

## Installation: the Mac app (easiest)

1. Download `OpenHolter-<version>.dmg` from the [releases](https://github.com/JoonasFI/OpenHolter/releases) and drag OpenHolter to Applications.
   The app is signed and notarized by Apple. It needs an Apple Silicon Mac (M1 or newer).
2. Open OpenHolter. macOS asks for Bluetooth permission; allow it. The app also asks whether to start at login.
3. Moisten the strap's electrodes and put it on. The Live view opens in a window of its own, and recording starts once the strap is on the skin.

The app lives in the menu bar (an ECG trace icon). From there you can see its state and open the recordings folder and the log.
Recordings go to `~/Library/Application Support/OpenHolter` (or `~/openholter-data` if that already exists).
The Mac app is always visible on this computer only and has no local-network mode. To use OpenHolter from a phone's browser on your home network, install it as a background service (below).

A Windows app is coming. Until then, install on Windows through Python (below).

## Installation (macOS, as a background service)

For a separate computer that records on its own (a Mac mini on a shelf, say), without the app:

**1. Python.** Python 3.9 or newer. On macOS the Command Line Tools Python works; python.org's installer is fine too.

**2. Code.** From your main computer:

```bash
./scripts/deploy.sh <ssh-name-of-the-mac>
```

The script copies the code to `~/openholter`, creates `.venv` and installs the dependencies.

**3. First test in the Mac's own Terminal** (screen or Screen Sharing, not SSH). macOS asks for Bluetooth permission
from the app that started the process, and that cannot be granted over SSH:

```bash
cd ~/openholter && .venv/bin/python -m openholter doctor
.venv/bin/python -m openholter probe --seconds 20
```

Moisten the electrodes and put the strap on. `probe` prints the supported measurements and ECG, ACC and HR lines
(about 130 ECG samples/s and 50 ACC samples/s).

**4. Password for the UI (recommended):**

```bash
.venv/bin/python -m openholter set-password
```

Only a PBKDF2 hash is stored in `~/openholter-data/config.json` (permissions 600).
The background service is meant to be used with a browser on your home network, so it is visible on the local
network by default (`"host": "0.0.0.0"`). Set a password: without one anyone on the same network can see the
recordings. For this computer only: `"host": "127.0.0.1"` in `config.json`.

**5. Background service:**

```bash
./scripts/install-launchagent.sh
```

The agent starts at login and launchd restarts it if it crashes; an interrupted recording continues as the same session.
Turn on automatic login (System Settings → Users & Groups) so the agent also starts after a power cut.

**6. Open** `http://<mac>.local:8765` in a browser on your home network.

### Bluetooth permission

macOS records the Bluetooth permission (TCC) for the program responsible for the process:

| How it runs | Permission is asked for |
|---|---|
| In Terminal.app | **Terminal** |
| As a LaunchAgent | **the Python interpreter itself** (`…/Python.app`) |
| Over SSH | cannot be granted |

`openholter doctor` prints the exact Python.app path and the permission state. If the LaunchAgent cannot reach the strap:
System Settings → Privacy & Security → Bluetooth → add that `Python.app` (Cmd+Shift+G in the file dialog), then
`launchctl kickstart -k gui/$(id -u)/fi.wilska.openholter`.

### Sleep

By default (`prevent_sleep: "always"`; in the Mac app `"plugged"`, only on the charger) the app keeps the computer awake while it runs (macOS `caffeinate`, Windows
`SetThreadExecutionState`, Linux `systemd-inhibit`), so a strap put on later is noticed. The display may still turn off.
With `"recording"` sleep is prevented only during a recording.

## Installation (Windows)

> Windows support is new and **not yet tested with a real strap**. The code paths are there (Bluetooth through Windows'
> own Bluetooth LE stack, sleep prevention with `SetThreadExecutionState`), but please report what works and what does not.
> The computer needs Bluetooth 4.0 (LE); Windows 10 or 11.

**1. Python.** Install Python 3.9 or newer from [python.org](https://www.python.org/downloads/windows/).
In the installer, tick **Add python.exe to PATH**.

**2. Code.** Download the code (*Code → Download ZIP* on GitHub, or `git clone`), for example to `C:\OpenHolter`, and in PowerShell:

```powershell
cd C:\OpenHolter
py -m venv .venv
.venv\Scripts\pip install -e .
```

**3. First test.** Moisten the electrodes, put the strap on and run:

```powershell
.venv\Scripts\python -m openholter doctor
.venv\Scripts\python -m openholter probe --seconds 20
```

Expect about 130 ECG samples/s and 50 ACC samples/s. Windows does not ask for a separate Bluetooth permission for
programs, but Bluetooth must be on (Settings → Bluetooth & devices). There is no need to pair the strap.

**4. Password for the UI (recommended):**

```powershell
.venv\Scripts\python -m openholter set-password
```

**5. Start automatically at login** (Task Scheduler; `pythonw` runs without a console window):

```powershell
schtasks /Create /TN OpenHolter /SC ONLOGON /RL LIMITED /TR "C:\OpenHolter\.venv\Scripts\pythonw.exe -m openholter run"
schtasks /Run /TN OpenHolter
```

To remove it: `schtasks /Delete /TN OpenHolter /F`. The log is in `%USERPROFILE%\openholter-data\logs\openholter.log`.

**6. Open** `http://localhost:8765` on the same computer, or `http://<computer-name>:8765` on your home network.
When Windows Defender Firewall asks, allow Python on **private networks only**.

Differences from macOS: the Bluetooth signal strength (dBm) is not shown on Windows (the link quality still is),
and the data folder is `C:\Users\<you>\openholter-data`.

## Installation (Linux)

> Linux support is new and **not yet tested with a real strap**. Bluetooth goes through BlueZ (via bleak) and sleep
> prevention through `systemd-inhibit`. Please report what works and what does not.

**1. Packages.** Python 3.9 or newer with venv, and BlueZ (on most desktop distributions already installed). Debian/Ubuntu:

```bash
sudo apt install python3 python3-venv bluez
systemctl status bluetooth        # should be "active (running)"
```

**2. Code.** `git clone https://github.com/JoonasFI/OpenHolter.git ~/openholter` (or `./scripts/deploy.sh <host>` from another
computer over SSH), then:

```bash
cd ~/openholter && python3 -m venv .venv && .venv/bin/pip install -e .
```

**3. First test.** No separate Bluetooth permission is needed, and the strap does not need to be paired.
Moisten the electrodes, put the strap on and run:

```bash
.venv/bin/python -m openholter doctor
.venv/bin/python -m openholter probe --seconds 20
```

**4. Password for the UI (recommended):** `.venv/bin/python -m openholter set-password`

**5. Start automatically** as a systemd user service. Create `~/.config/systemd/user/openholter.service`:

```ini
[Unit]
Description=OpenHolter ECG recorder

[Service]
ExecStart=%h/openholter/.venv/bin/python -m openholter run
Environment=OPENHOLTER_NO_STDERR=1
Restart=on-failure
RestartSec=10

[Install]
WantedBy=default.target
```

```bash
systemctl --user daemon-reload
systemctl --user enable --now openholter
loginctl enable-linger "$USER"     # keep it running also when you are not logged in
journalctl --user -u openholter -f # status; the log file is ~/openholter-data/logs/openholter.log
```

**6. Open** `http://<computer>.local:8765` on your home network. If a firewall is on, allow port 8765 from your home
network only, for example `sudo ufw allow from 192.168.0.0/16 to any port 8765`.

Differences from macOS: the Bluetooth signal strength (dBm) is not shown (the link quality still is). Without an active
desktop session, preventing sleep may need extra permission from polkit; if the computer still sleeps, turn automatic
suspend off in the system settings.

## Use

- **Before recording:** put the strap on and check in the Live view that *Electrode contact* is *Good* and the ECG looks clean.
  Recording starts automatically.
- **During recording:** gaps (moving out of range) are logged and the connection comes back by itself.
  The session ends when the strap has not been seen for 10 minutes (`session_timeout_min`).
- **Afterwards:** the *Recordings* view shows heart rate, posture and the ECG overview with interference and missing contact coloured.
  Pick a moment to see the ECG at full resolution.

## Settings (`~/openholter-data/config.json`, most also in the browser)

| Key | Default | |
|---|---|---|
| `device_name_prefix` | `"Polar H10"` | first strap found |
| `device_address` | `null` | lock to one strap |
| `auto_record` | `true` | start recording when the strap is put on |
| `acc_sample_rate` / `acc_range_g` | `50` / `4` | H10: 25/50/100/200 Hz, 2/4/8 G |
| `session_timeout_min` | `10` | |
| `data_timeout_s` | `15` | reconnect if no data arrives |
| `release_unworn_s` / `rest_after_release_s` | `120` / `180` | an unworn strap is let go after 2 min and left alone for 3 min so it can sleep and save its battery; `0` = never |
| `prevent_sleep` | `"always"` | `always` / `recording` / `never` |
| `analysis_time` | `"12:00"` | daily analysis of finished recordings, `""` = button only |
| `host` / `port` | `0.0.0.0` / `8765` | the background service is visible on your home network, set a password; `127.0.0.1` = this computer only. The Mac app is always this computer only. **Do not expose the port to the internet.** |

The UI language is chosen per browser (FI/EN in the top bar).

## Troubleshooting

```bash
tail -f ~/openholter-data/logs/openholter.log
launchctl print gui/$(id -u)/fi.wilska.openholter | head -30
.venv/bin/python -m openholter doctor
```

- *Strap not found:* the H10 wakes up only when the electrodes are moist and it is on the skin. Polar Beat or another app
  may hold the connection; close it on your phone.
- *ECG start failed:* the H10 firmware may be old. Update it with Polar Flow.
- *Live shows "No contact":* moisten the electrodes. On dry skin the first minutes are often noisy.

## Translating

The Finnish text is the key. To add a language, copy `openholter/static/i18n-en.js`, translate the values, add the
language to `LANGS` in `i18n.js` and load the file in `index.html`. Server messages and the PDF use `tr(fi, en)` /
`T(fi, en)` in `openholter/i18n.py` and `openholter/report.py`.

## License

OpenHolter is free software under the [GNU Affero General Public License v3.0 or later](LICENSE) (AGPL-3.0-or-later).
If you run a modified version as a network service, you must offer its source code to its users.

Third-party parts: three.js (MIT, see `openholter/static/vendor/three.LICENSE`), Lucide icons (ISC, see
`openholter/static/LICENSE-lucide.txt`) and the Montserrat typeface (SIL OFL, see `openholter/static/fonts/OFL.txt`).
The round recorder's parts are listed in [device/THIRD_PARTY.md](device/THIRD_PARTY.md).

**Commercial licence.** If the AGPL does not suit your use (for example a closed product or service), a commercial
licence is available: contact the author (Joonas Wilska, joonas@wilska.fi).

Contributing: see [CONTRIBUTING.md](CONTRIBUTING.md).

*OpenHolter is not a medical device and is not intended for diagnosis or treatment decisions.*
