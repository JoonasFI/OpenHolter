"""Validation of the breathing rate against PhysioNet recordings with a breathing reference.

BIDMC PPG and Respiration Dataset (53 ICU recordings of 8 min): ECG lead II at 125 Hz and every
breath annotated by hand by two people (ann1, ann2). It tests the two ECG-based sources (R-peak
height and RR intervals); it has no accelerometer.

The ECG is resampled to the H10's 130 Hz, beats come from the same detector as the analysis, and
each 60 s window is compared with the rate from annotator 1's breaths in the same window
(windows where the two annotators differ by more than 2 breaths/min are left out: the reference
itself is unsure there).
"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any, Dict, List, Optional

import numpy as np

from . import respiration as RESP
from .beats import detect_r_peaks
from .validation import read_atr, read_header, read_signal, resample

FS = 130.0


def _ref_rate(times: np.ndarray, a: float, b: float) -> Optional[float]:
    t = times[(times >= a) & (times < b)]
    if len(t) < 4:
        return None
    return float(60.0 / np.median(np.diff(t)))


def run_bidmc_record(db: Path, rec: str) -> Dict[str, Any]:
    h = read_header(db / f"{rec}.hea")
    lead = next((s["desc"] for s in h["signals"] if s["desc"].rstrip(",") == "II"), "")
    uv, _ = read_signal(db, h, lead)
    x = resample(uv, h["fs"], FS)
    t = np.arange(len(x)) / FS
    r, base = detect_r_peaks(t, x, FS)
    bt = t[r]
    amp = base[r].astype(float)
    rr = np.full(len(bt), np.nan)
    rr[1:] = np.diff(bt) * 1000
    # no beat classes here: leave out beats whose RR is more than 20 % off the local median
    med = np.array([np.nanmedian(rr[max(1, i - 8):i + 9]) if i else np.nan for i in range(len(rr))])
    ectopic = np.zeros(len(bt), dtype=bool)
    ectopic[1:] = np.abs(rr[1:] - med[1:]) > 0.2 * med[1:]
    duration = len(x) / FS
    rows = RESP.estimate(bt, rr, amp, ectopic, None, None, duration)

    s, _, aux = read_atr(db / f"{rec}.breath")
    s = np.asarray(s) / h["fs"]
    a1 = s[np.array([x == "ann1" for x in aux], dtype=bool)]
    a2 = s[np.array([x == "ann2" for x in aux], dtype=bool)]
    out = []
    for row in rows:
        a, b = row["t"] - RESP.WIN_S / 2, row["t"] + RESP.WIN_S / 2
        r1, r2 = _ref_rate(a1, a, b), _ref_rate(a2, a, b)
        if r1 is None or (r2 is not None and abs(r1 - r2) > 2.0):
            continue
        out.append({"t": row["t"], "ref": round(r1, 1), "rate": row["rate"], "quality": row["quality"],
                    "amp": row["sources"].get("amp", [None])[0], "rsa": row["sources"].get("rsa", [None])[0]})
    return {"record": rec, "beats": int(len(bt)), "windows": out}


def _stats(pairs: List[tuple]) -> Dict[str, Any]:
    est = [(e, r) for e, r in pairs if e is not None]
    n = len(pairs)
    if not est:
        return {"windows": n, "coverage": 0.0}
    err = np.array([abs(e - r) for e, r in est])
    return {"windows": n, "coverage": round(len(est) / n, 3), "mae": round(float(err.mean()), 2),
            "within_2": round(float(np.mean(err <= 2)), 3), "within_4": round(float(np.mean(err <= 4)), 3)}


TUNE = [f"bidmc{i:02d}" for i in range(1, 27)]   # limits were set on these only
TEST = [f"bidmc{i:02d}" for i in range(27, 54)]   # untouched until the limits were locked


def validate_bidmc(db: Path, out: Path) -> Dict[str, Any]:
    from . import __version__
    recs = [ln.strip() for ln in (db / "RECORDS").read_text().split() if ln.strip()]
    rows = []
    for rec in recs:
        try:
            rows.append(run_bidmc_record(db, rec))
        except Exception as e:  # one broken record must not stop the run
            rows.append({"record": rec, "error": str(e), "windows": []})
    wins = [w for r in rows for w in r["windows"]]
    result = {
        "openholter_version": __version__, "resp_version": RESP.RESP_VERSION,
        "database": "BIDMC PPG and Respiration Dataset 1.0.0 (PhysioNet)", "fs_hz": FS,
        "window_s": RESP.WIN_S, "step_s": RESP.STEP_S,
        "summary": {
            "records": len(recs),
            "test_half": _stats([(w["rate"], w["ref"]) for r in rows if r["record"] in TEST for w in r["windows"]]),
            "tune_half": _stats([(w["rate"], w["ref"]) for r in rows if r["record"] in TUNE for w in r["windows"]]),
            "all": _stats([(w["rate"], w["ref"]) for w in wins]),
            "combined_good": _stats([(w["rate"] if w["quality"] == "good" else None, w["ref"]) for w in wins]),
            "amp": _stats([(w["amp"], w["ref"]) for w in wins]),
            "rsa": _stats([(w["rsa"], w["ref"]) for w in wins]),
        },
        "records": rows,
    }
    out.mkdir(parents=True, exist_ok=True)
    (out / f"bidmc-resp-v{RESP.RESP_VERSION}-results.json").write_text(json.dumps(result, indent=1))
    return result


# ---------------------------------------------------------------------------- CEBS (chest accelerometer)
#
# CEBS (Combined measurement of ECG, Breathing and Seismocardiograms): 20 healthy volunteers lying
# supine, each with a ~5 min rest and a ~5 min after-music recording (b, p). A thoracic belt
# (piezoelectric) records breathing; an accelerometer on the sternum (SCG, one axis, dorso-ventral)
# stands in for the H10's accelerometer. It tests the chest-movement source; the belt gives the
# reference. Limitations: one axis instead of three, the sternum instead of the strap's left side,
# and only supine rest.

def _block_mean(x: np.ndarray, k: int) -> np.ndarray:
    n = len(x) // k * k
    return x[:n].reshape(-1, k).mean(axis=1)


def _movavg(x: np.ndarray, k: int) -> np.ndarray:
    k = max(1, int(k))
    c = np.cumsum(np.concatenate([[0.0], np.pad(x, (k // 2, k - k // 2 - 1), mode="edge")]))
    return (c[k:] - c[:-k]) / k


def _belt_breaths(resp: np.ndarray, fs: float) -> np.ndarray:
    """Breath times from the belt: upward crossings of the smoothed, drift-free signal, with
    hysteresis so small wobbles are not counted."""
    x = _movavg(resp - _movavg(resp, int(8 * fs)), int(0.8 * fs))
    h = 0.25 * np.std(x)
    out, armed = [], False
    for i in range(1, len(x)):
        if x[i] < -h:
            armed = True
        elif armed and x[i] > h:
            out.append(i / fs)
            armed = False
    return np.array(out)


def _matches_header(db: Path, rec: str) -> bool:
    """The data file's per-signal checksums agree with its header (format 16). In CEBS 1.0.0, 19 of
    the rest recordings' data files (b002-b020) are byte-for-byte copies of the after-music ones
    (p002-p020) and fail this check; without it those subjects would be counted twice."""
    lines = [ln.split() for ln in (db / f"{rec}.hea").read_text().splitlines()[1:] if ln and not ln.startswith("#")]
    n = len(lines)
    x = np.fromfile(db / f"{rec}.dat", dtype="<i2")
    if n == 0 or len(x) % n:
        return False
    x = x.reshape(-1, n).astype(np.int64)
    got = [int((c.sum() + 32768) % 65536 - 32768) for c in x.T]
    return got == [int(ln[6]) for ln in lines]


def run_cebs_record(db: Path, rec: str) -> Dict[str, Any]:
    h = read_header(db / f"{rec}.hea")
    fs = h["fs"]
    k = int(round(fs / 10))  # to 10 Hz, like the H10 accelerometer after averaging
    resp = _block_mean(read_signal(db, h, "RESP")[0], k)
    scg = _block_mean(read_signal(db, h, "SCG")[0], k)
    ecg, _ = read_signal(db, h, "II")
    x = resample(ecg, fs, FS)
    t = np.arange(len(x)) / FS
    r, base = detect_r_peaks(t, x, FS)
    bt = t[r]
    amp = base[r].astype(float)
    rr = np.full(len(bt), np.nan)
    rr[1:] = np.diff(bt) * 1000
    med = np.array([np.nanmedian(rr[max(1, i - 8):i + 9]) if i else np.nan for i in range(len(rr))])
    ectopic = np.zeros(len(bt), dtype=bool)
    ectopic[1:] = np.abs(rr[1:] - med[1:]) > 0.2 * med[1:]
    duration = len(resp) / 10.0
    rows = RESP.estimate(bt, rr, amp, ectopic, None, None, duration)
    breaths = _belt_breaths(resp, 10.0)
    fused = []
    for row in rows:  # every window, with or without a reference: the neighbour check needs them all
        a, b = row["t"] - RESP.WIN_S / 2, row["t"] + RESP.WIN_S / 2
        seg = scg[int(a * 10):int(b * 10)]
        ar, aq = RESP.peak_rate(seg, 10.0)
        src = {kk: tuple(v) for kk, v in row["sources"].items()}
        acc = ar is not None and aq >= RESP.Q_MIN["acc"]
        if acc:
            src["acc"] = (ar, aq)
        rate, quality = RESP._fuse(src, False)
        fused.append({"t": row["t"], "rate": rate, "quality": quality,
                      "acc": round(ar, 1) if acc else None, "acc_q": round(aq, 2), "ecg_only": row["rate"]})
    RESP._neighbour_check(fused)
    out = []
    for w in fused:
        ref = _ref_rate(breaths, w["t"] - RESP.WIN_S / 2, w["t"] + RESP.WIN_S / 2)
        if ref is not None:
            w.pop("outlier", None)
            out.append({"t": w["t"], "ref": round(ref, 1), **{k: v for k, v in w.items() if k != "t"}})
    return {"record": rec, "windows": out}


def validate_cebs(db: Path, out: Path) -> Dict[str, Any]:
    """Tuning set: rest and after-music recordings (b, p). Clean test: the long recordings during
    music (m), opened only after the method was locked."""
    from . import __version__
    found = sorted(p.stem for p in db.glob("*.hea") if p.stem[0] in "bpm")
    excluded = [r for r in found if not _matches_header(db, r)]
    recs = [r for r in found if r not in excluded]
    rows = []
    for rec in recs:
        try:
            rows.append(run_cebs_record(db, rec))
        except Exception as e:
            rows.append({"record": rec, "error": str(e), "windows": []})
    def part(prefix: str) -> Dict[str, Any]:
        wins = [w for r in rows if r["record"][0] in prefix for w in r["windows"]]
        return {"records": sum(1 for r in rows if r["record"][0] in prefix),
                "all_sources": _stats([(w["rate"], w["ref"]) for w in wins]),
                "chest_movement": _stats([(w["acc"], w["ref"]) for w in wins]),
                "ecg_only": _stats([(w["ecg_only"], w["ref"]) for w in wins])}
    result = {
        "openholter_version": __version__, "resp_version": RESP.RESP_VERSION,
        "database": "CEBS: Combined measurement of ECG, Breathing and Seismocardiograms 1.0.0 (PhysioNet)",
        "window_s": RESP.WIN_S, "step_s": RESP.STEP_S,
        "summary": {
            "excluded": {"records": excluded, "reason": "data file does not match its header checksums (a copy of another recording in the published dataset)"},
            "tune_rest_and_after_music": part("bp"),
            "test_long_during_music": part("m"),
        },
        "records": rows,
    }
    out.mkdir(parents=True, exist_ok=True)
    (out / f"cebs-resp-v{RESP.RESP_VERSION}-results.json").write_text(json.dumps(result, indent=1))
    return result
