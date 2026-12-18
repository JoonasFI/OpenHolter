"""Morning analysis: runs in a separate low-priority process, once a day or on demand.

Results go to sessions/<id>/cache/analysis-v<N>.json and can always be recomputed from
the raw recording. Version 1 covers posture and heart rate; ectopic beat (VES) detection
is added in stage 5 and bumps the version, which makes the scheduler redo old nights.
"""
from __future__ import annotations

import asyncio
import json
import logging
import multiprocessing as mp
import os
import time
from collections import deque
from concurrent.futures import ProcessPoolExecutor
from datetime import datetime
from pathlib import Path
from typing import Any, Deque, Dict, Optional

import numpy as np

from . import posture as P
from .storage import list_session_dirs, read_meta, write_json_atomic

log = logging.getLogger(__name__)

ANALYSIS_VERSION = 8  # 4: premature beats from ECG R peaks + QRS morphology; 5: AF episodes, runs, adaptive threshold;
# 6: local-threshold QRS detector with search-back, P wave required to be absent for an AF episode;
# 7: HRV from the ECG's R peaks (sub-sample timing), without the extra beats the ECG found;
# 8: extra beats next to noisy beats, VES by shape alone seen only once, and premature beats the
#    strap's own detector did not see, set aside (noise_filter); clean signal time for the rates


def result_path(session_dir: Path) -> Path:
    return session_dir / "cache" / f"analysis-v{ANALYSIS_VERSION}.json"


def beats_path(session_dir: Path) -> Path:
    """Every R peak of the recording (ms from the start), for the viewer's RR plot."""
    return session_dir / "cache" / f"beats-v{ANALYSIS_VERSION}.json"


def read_beats(session_dir: Path) -> Optional[Dict[str, Any]]:
    try:
        return json.loads(beats_path(session_dir).read_text())
    except (OSError, ValueError):
        return None


def write_beats(session_dir: Path, r_peaks: np.ndarray) -> Dict[str, Any]:
    out = {"version": ANALYSIS_VERSION, "t_ms": [int(round(float(x) * 1000)) for x in r_peaks]}
    write_json_atomic(beats_path(session_dir), out)
    return out


def compute_beats(session_dir: Path) -> Dict[str, Any]:
    """R peaks for a recording analysed before beat lists were saved: the same detector as the analysis."""
    from .beats import classify_beats
    from .sessions import assemble

    s = assemble(session_dir)
    if len(s.ecg_uv) <= s.ecg_fs * 120:
        return write_beats(session_dir, np.zeros(0))
    res = classify_beats(s.ecg_t, s.ecg_uv, s.ecg_fs, s.duration, s.no_contact)
    return write_beats(session_dir, np.asarray(res.get("r_peaks", np.zeros(0)), dtype=float))


def progress_path(session_dir: Path) -> Path:
    return session_dir / "cache" / "analysis.progress"


def noise_filter_setting(home: Path) -> bool:
    """The noise filter switch from config.json (the worker process has no Config object)."""
    try:
        return bool(json.loads((home / "config.json").read_text()).get("noise_filter", True))
    except (OSError, ValueError, AttributeError):
        return True


def read_result(session_dir: Path) -> Optional[Dict[str, Any]]:
    try:
        return json.loads(result_path(session_dir).read_text())
    except (OSError, ValueError):
        return None


# --------------------------------------------------------------------------- worker (separate process)

def _lower_priority() -> None:
    try:
        os.nice(10)
    except (OSError, AttributeError):  # os.nice does not exist on Windows
        pass
    # one core is plenty and keeps a small home server's fan quiet
    for var in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "VECLIB_MAXIMUM_THREADS", "MKL_NUM_THREADS"):
        os.environ[var] = "1"


def run_analysis(session_dir_str: str, home_str: str) -> Dict[str, Any]:
    from .sessions import assemble, summarize

    d, home = Path(session_dir_str), Path(home_str)
    (d / "cache").mkdir(exist_ok=True)
    prog = progress_path(d)

    def step(x: float) -> None:
        prog.write_text(f"{x:.2f}")

    t_start = time.time()
    step(0.05)
    s = assemble(d)
    step(0.35)
    summary = summarize(s)
    step(0.55)
    store = P.CalibrationStore(home)
    cal, how = store.for_session(d, s.meta)
    sec = P.per_second(s.acc_t, s.acc_mg, s.duration)
    posture: Dict[str, Any] = {"calibrated": False}
    cls = None
    if cal is not None:
        cal = P.oriented(cal, sec)  # built-in axes: turned if the strap was worn upside down
        r = P.classify_night(sec, cal)
        cls = r["cls"]
        times = P.time_per_class(cls)
        lying_total = sum(times[p] for p in P.LYING) or 1
        posture = {
            "calibrated": True,
            "calibration_id": cal.id,
            "calibration_how": how,
            "upside_down": bool(cal.meta.get("flipped")),
            "seconds": times,
            "share_of_lying": {p: round(times[p] / lying_total, 4) for p in P.LYING},
            "transitions": int(np.sum(np.diff(cls[(cls >= 0) & (cls != P.MOVING)]) != 0)) if len(cls) else 0,
            "warnings": r["warnings"],
        }
    step(0.75)

    # heart rate per posture and per clock hour, from the strap's 1 Hz HR
    hr_post: Dict[str, Any] = {}
    if cls is not None and len(s.hr_t):
        i = np.clip(s.hr_t.astype(int), 0, len(cls) - 1)
        c = cls[i]
        for k, name in enumerate(P.CLASS_NAMES):
            v = s.hr_bpm[(c == k) & (s.hr_bpm > 0)]
            if len(v) >= 30:
                hr_post[name] = {"mean": round(float(v.mean()), 1), "min": int(v.min()), "max": int(v.max())}
    t0 = s.meta["started_wall_ns"] / 1e9
    hours = []
    if len(s.hr_t):
        wall = t0 + s.hr_t
        hour_start = np.floor(wall / 3600) * 3600
        for h in np.unique(hour_start):
            m = (hour_start == h) & (s.hr_bpm > 0)
            if m.sum() < 60:
                continue
            row: Dict[str, Any] = {"hour": datetime.fromtimestamp(h).strftime("%H:00"),
                                   "hr_mean": round(float(s.hr_bpm[m].mean()), 1), "minutes": round(m.sum() / 60, 1)}
            if cls is not None:
                idx = np.clip(s.hr_t[m].astype(int), 0, len(cls) - 1)
                cc = cls[idx]
                cc = cc[(cc >= 0) & (cc != P.MOVING)]
                if len(cc):
                    row["posture"] = P.CLASS_NAMES[int(np.bincount(cc, minlength=6).argmax())]
            hours.append(row)

    step(0.85)
    if len(s.ecg_uv) > s.ecg_fs * 120:
        ect = ectopy_ecg(s.ecg_t, s.ecg_uv, s.ecg_fs, s.duration, s.no_contact, cls, t0, noise_filter_setting(home),
                         s.rr_t, s.rr_ms)
    else:
        ect = ectopy(s.rr_t, s.rr_ms, cls, t0)

    r_peaks = ect.pop("_r_peaks", None)
    hrv = None
    if r_peaks is not None and len(r_peaks) > 100:
        hrv = heart_rate_variability_ecg(refine_peaks(s.ecg_t, s.ecg_uv, s.ecg_fs, np.asarray(r_peaks, dtype=float)),
                                         ect.get("events"), ect.get("af_episodes"), cls)
        if hrv["rmssd_median"] is None:  # e.g. an ECG too noisy for its beats: the strap's own RR
            hrv = None
    if hrv is None:
        hrv = heart_rate_variability(s.rr_t, s.rr_ms, cls)
    if r_peaks is not None:
        write_beats(d, np.asarray(r_peaks, dtype=float))
    result = {
        "version": ANALYSIS_VERSION,
        "created_at": datetime.now().astimezone().isoformat(timespec="seconds"),
        "runtime_s": round(time.time() - t_start, 1),
        "summary": {k: v for k, v in summary.items() if k not in ("hr_spark", "gaps")},
        "posture": posture,
        "hr_by_posture": hr_post,
        "hours": hours,
        "hrv": hrv,
        "ectopy": ect,  # premature beats from the ECG (fallback: strap RR)
        "ves": None,  # stage 5: ECG morphology
    }
    write_json_atomic(result_path(d), result)
    step(0.92)
    # breathing reads the beats and extra beats saved above; the recovery estimate reads breathing
    try:
        from .respiration import compute_respiration
        resp = compute_respiration(d)
    except Exception:  # breathing is an extra: the analysis stands without it
        log.exception("breathing rate for %s", d.name)
        resp = None
    result["recovery"] = recovery_windows(hrv, sec, resp)
    write_json_atomic(result_path(d), result)
    step(1.0)
    prog.unlink()
    return {"runtime_s": result["runtime_s"]}


def premature_beats(rr: np.ndarray) -> np.ndarray:
    """Indices i where beat i is premature with a compensatory pause (interim, RR only).

    Reference = local median of pair means (rr[i] + rr[i+1]) / 2: around an ectopic beat
    with a full compensatory pause the pair mean equals the normal interval, so the
    reference stays right even in bigeminy where every other beat is ectopic.
    """
    n = len(rr)
    if n < 12:
        return np.zeros(0, dtype=int)
    pair = (rr[:-1] + rr[1:]) / 2
    k = 15
    pad = np.pad(pair, k, mode="edge")
    ref = np.median(np.lib.stride_tricks.sliding_window_view(pad, 2 * k + 1), axis=1)  # len n-1
    short = rr[:-1] < 0.8 * ref
    pause = rr[1:] > 1.05 * ref
    total = (rr[:-1] + rr[1:]) / ref
    comp = (total > 1.75) & (total < 2.25)
    plausible = (rr[:-1] > 250) & (rr[1:] < 3000)
    return np.nonzero(short & pause & comp & plausible)[0]


def ectopy(rr_t: np.ndarray, rr_ms: np.ndarray, cls: Optional[np.ndarray], t0_wall: float) -> Dict[str, Any]:
    """Fallback when there is no usable ECG: premature beats from the strap's RR intervals."""
    order = np.argsort(rr_t, kind="stable")
    t, rr = rr_t[order], rr_ms[order]
    # the strap reports an interval when it ends: the premature beat is the end of rr[i]
    return _ectopy_summary(t, premature_beats(rr), cls, t0_wall, "rr_compensatory_pause")


def belt_view(rr_t: Optional[np.ndarray], rr_ms: Optional[np.ndarray], d: Dict[str, Any]) -> Optional[str]:
    """What the strap's own beat detector saw around a premature beat found in the ECG.

    "confirms": the strap reported the same short interval and pause (within 15 ms / 3 %).
    "clean": the strap's intervals in the 7 s around it are all within 15 % of their median and
    cover the time without gaps: no premature beat at all. A real premature beat would show either
    as a short interval or, if the strap missed it, as a double one, so this means the ECG
    detection was noise. None: no verdict (not premature, strap data missing or itself disturbed)."""
    if rr_t is None or rr_ms is None or not len(rr_ms) or not d.get("premature"):
        return None
    p, n = d.get("rr_ms"), d.get("pause_ms")
    if not p or not n:
        return None
    m = (rr_t > d["t"] - 3) & (rr_t < d["t"] + 4)
    b = rr_ms[m]
    if len(b) < 4 or abs(b.sum() / 1000 - 7) > 1.6:
        return None
    for a, c in zip(b[:-1], b[1:]):
        if abs(a - p) < max(15, 0.03 * p) and abs(c - n) < max(15, 0.03 * n):
            return "confirms"
    med = float(np.median(b))
    if np.all(np.abs(b - med) < 0.15 * med) and p < 0.85 * med:
        return "clean"
    return None


def ectopy_ecg(ecg_t: np.ndarray, ecg_uv: np.ndarray, fs: float, duration: float, no_contact: Any,
               cls: Optional[np.ndarray], t0_wall: float, noise_filter: bool = True,
               rr_t: Optional[np.ndarray] = None, rr_ms: Optional[np.ndarray] = None) -> Dict[str, Any]:
    """Premature beats from R peaks detected in the ECG, with QRS morphology (beats.py).
    With the strap's own RR intervals, a premature beat the strap did not see at all is set aside
    as noise (reason "belt"), and one it saw the same way is marked belt: "confirms"."""
    from .beats import classify_beats

    res = classify_beats(ecg_t, ecg_uv, fs, duration, no_contact, noise_filter=noise_filter)
    for d in res["details"] + res.get("noise_events", []):
        v = belt_view(rr_t, rr_ms, d)
        if v:
            d["belt"] = v
    contradicted = [d for d in res["details"] if d.get("belt") == "clean"]
    if contradicted:
        res.setdefault("noise_events", []).extend({**d, "reason": "belt"} for d in contradicted)
        res["noise_events"].sort(key=lambda e: e["t"])
        if noise_filter:
            gone = {d["t"] for d in contradicted}
            res["details"] = [d for d in res["details"] if d["t"] not in gone]
            res["events"] = [x for x in res["events"] if x not in gone]
            res["runs"] = [x for x in res.get("runs", []) if not any(x["start"] - 0.01 <= v <= x["end"] + 0.01 for v in gone)]
    beats_t = res.get("r_peaks", np.zeros(0))
    ev = np.array(res["events"], dtype=float)
    idx = np.clip(np.searchsorted(beats_t, ev - 1e-6), 0, max(0, len(beats_t) - 1)) if len(beats_t) else np.zeros(0, int)
    out = _ectopy_summary(beats_t, idx.astype(int), cls, t0_wall, "ecg")
    out["events"] = [round(float(x), 3) for x in ev]
    out["details"] = res["details"]
    out["_r_peaks"] = beats_t  # saved to its own file, not into the result
    out["ves"] = sum(1 for d in res["details"] if d["kind"] == "ves")
    out["sves"] = sum(1 for d in res["details"] if d["kind"] == "sves")
    out["unclassified"] = sum(1 for d in res["details"] if d["kind"] == "premature")
    out["couplets"] = sum(1 for d in res["details"] if d.get("couplet")) // 2
    # v5: runs of >= 3 premature beats and irregular-rhythm (possible atrial fibrillation) episodes
    out["runs"] = res.get("runs", [])
    out["noise_filter"] = noise_filter
    out["noise_events"] = res.get("noise_events", [])
    out["t0_wall"] = t0_wall
    # time clean enough to judge extra beats in; per-hour rates use it (v8)
    if "clean_s" in res:
        out["clean_s"], out["noisy_s"], out["judged_s"] = res["clean_s"], res["noisy_s"], res["judged_s"]
    if cls is not None and len(cls):  # posture per detection, so that hand marks can adjust the counts
        for d in out["details"] + out["noise_events"]:
            c = int(cls[min(max(int(d["t"]), 0), len(cls) - 1)])
            d["posture"] = P.CLASS_NAMES[c] if c >= 0 else "unknown"
    out["af_episodes"] = res.get("af_episodes", [])
    out["af_seconds"] = round(sum(e["duration_s"] for e in out["af_episodes"]), 1)
    out["ves_morphology_only"] = sum(1 for d in res["details"] if d["kind"] == "ves" and not d.get("premature", True))
    return out


def _ectopy_summary(t: np.ndarray, idx: np.ndarray, cls: Optional[np.ndarray], t0_wall: float, method: str) -> Dict[str, Any]:
    """Counts per posture / hour and bigeminy runs; t = every beat's time, idx = premature ones."""
    ev_t = t[idx] if len(idx) else np.zeros(0)
    out: Dict[str, Any] = {
        "method": method,
        "count": int(len(idx)),
        "beats": int(len(t)),
        "share": round(len(idx) / len(t), 6) if len(t) else None,
        "events": [round(float(x), 2) for x in ev_t],
    }
    # runs: bigeminy = premature beats on every other beat
    runs = 0
    if len(idx) >= 3:
        gaps = np.diff(idx)
        k = 0
        for g in gaps:
            k = k + 1 if g == 2 else 0
            if k == 2:  # three in alternation
                runs += 1
    out["bigeminy_runs"] = runs
    if cls is not None and len(cls):
        beat_cls = cls[np.clip(t.astype(int), 0, len(cls) - 1)]
        ev_cls = beat_cls[idx]
        seconds = P.time_per_class(cls)
        by: Dict[str, Any] = {}
        for k2, name in enumerate(P.CLASS_NAMES):
            n_beats = int(np.sum(beat_cls == k2))
            c = int(np.sum(ev_cls == k2))
            if n_beats == 0 and c == 0:
                continue
            # rates over very short stays (a 50 s bathroom trip) are noise: count only
            rate_ok = seconds[name] >= 60
            by[name] = {"count": c, "per_hour": round(c / (seconds[name] / 3600), 2) if rate_ok else None,
                        "share": round(c / n_beats, 6) if n_beats and rate_ok else None, "beats": n_beats}
        # beats with no posture at all (no ACC data) so that the rows always add up to the total
        unknown = int(np.sum(ev_cls < 0))
        if unknown:
            by["unknown"] = {"count": unknown, "per_hour": None, "share": None, "beats": int(np.sum(beat_cls < 0))}
        out["by_posture"] = by
    hours: Dict[str, int] = {}
    for x in ev_t:
        h = datetime.fromtimestamp(t0_wall + x).strftime("%H:00")
        hours[h] = hours.get(h, 0) + 1
    out["by_hour"] = hours
    return out


HRV_WINDOW_S = 300


def nn_mask(rr: np.ndarray) -> np.ndarray:
    """Normal-to-normal beats: plausible and within 20 % of the local median.

    Interim filter until stage 5 classifies beats from the ECG: an ectopic beat is short and
    its compensatory pause long, so both fall outside the band and are excluded.
    """
    ok = (rr > 300) & (rr < 2000)
    if len(rr) < 5:
        return ok
    k = 5
    pad = np.pad(rr, k, mode="edge")
    windows = np.lib.stride_tricks.sliding_window_view(pad, 2 * k + 1)
    med = np.median(windows, axis=1)
    return ok & (np.abs(rr - med) < 0.2 * med)


def heart_rate_variability(rr_t: np.ndarray, rr_ms: np.ndarray, cls: Optional[np.ndarray]) -> Dict[str, Any]:
    """RMSSD and SDNN in 5-minute windows from the strap's RR intervals (no usable ECG)."""
    if len(rr_ms) < 100:
        return {"windows": [], "source": "strap_rr", "filter": "median20"}
    order = np.argsort(rr_t, kind="stable")
    t, rr = rr_t[order], rr_ms[order]
    return _hrv_windows(t, rr, nn_mask(rr), cls, {"source": "strap_rr", "filter": "median20"})


def refine_peaks(ecg_t: np.ndarray, ecg_uv: np.ndarray, fs: float, r_peaks: np.ndarray) -> np.ndarray:
    """R-peak times between samples: a parabola through the peak sample and its neighbours.

    At 130 Hz one sample is 7.7 ms, coarse next to RMSSD values of 20 ms; the parabola brings
    the timing close to the strap's own 1 ms RR intervals (equal RMSSD in windows without extra beats).
    """
    from .beats import _movavg

    if len(r_peaks) == 0 or len(ecg_t) < 3:
        return np.asarray(r_peaks, dtype=float)
    x = ecg_uv.astype(np.float64)
    base = np.abs(x - _movavg(x, fs * 1.0))
    i = np.clip(np.searchsorted(ecg_t, r_peaks), 1, len(ecg_t) - 2)
    i = np.where(np.abs(ecg_t[i - 1] - r_peaks) < np.abs(ecg_t[i] - r_peaks), i - 1, i)
    i = np.clip(i, 1, len(ecg_t) - 2)
    y0, y1, y2 = base[i - 1], base[i], base[i + 1]
    den = y0 - 2 * y1 + y2
    off = np.zeros(len(i))
    ok = np.abs(den) > 1e-9
    off[ok] = np.clip(0.5 * (y0[ok] - y2[ok]) / den[ok], -0.5, 0.5)
    step = (ecg_t[i + 1] - ecg_t[i - 1]) / 2
    return ecg_t[i] + off * step


def heart_rate_variability_ecg(r_peaks: np.ndarray, extra_beats: Any, af_episodes: Any,
                               cls: Optional[np.ndarray]) -> Dict[str, Any]:
    """RMSSD and SDNN from the ECG's R peaks. The intervals ending at an extra beat and the pause
    after it are left out by the beat classification (the 20 % median rule lets about one in five
    through), and so is irregular rhythm, where beat-to-beat variation is not HRV."""
    r = np.asarray(r_peaks, dtype=float)
    if len(r) < 101:
        return {"windows": [], "source": "ecg", "filter": "median20+ectopy"}
    t, rr = r[1:], np.diff(r) * 1000.0  # interval i ends at beat i + 1
    bad = np.zeros(len(rr), dtype=bool)
    ev = np.asarray(list(extra_beats or []), dtype=float)
    k = np.searchsorted(r, ev - 0.05)  # the extra beat's index in r
    k = k[(k < len(r)) & (np.abs(r[np.clip(k, 0, len(r) - 1)] - ev) < 0.1)]
    bad[k[k >= 1] - 1] = True  # the short interval ending at the extra beat
    bad[k[k < len(rr)]] = True  # the pause after it
    for e in af_episodes or []:
        bad |= (t >= e["start"]) & (t <= e["end"])
    nn = nn_mask(rr) & ~bad
    out = _hrv_windows(t, rr, nn, cls, {"source": "ecg", "filter": "median20+ectopy"})
    out["extra_beats_removed"] = int(np.sum(bad & nn_mask(rr)))  # what the 20 % rule alone would have kept
    return out


def _hrv_windows(t: np.ndarray, rr: np.ndarray, nn: np.ndarray, cls: Optional[np.ndarray],
                 how: Dict[str, Any]) -> Dict[str, Any]:
    pair = nn[1:] & nn[:-1]  # successive differences only between two normal beats
    d = np.diff(rr)
    windows = []
    for w0 in np.arange(0, t[-1], HRV_WINDOW_S):
        a, b = np.searchsorted(t, [w0, w0 + HRV_WINDOW_S])
        n = b - a
        if n < 150:
            continue
        sel = nn[a:b]
        p = pair[a:max(a, b - 1)]
        dd = d[a:max(a, b - 1)][p]
        if sel.mean() < 0.8 or len(dd) < 100:
            windows.append({"t": float(w0), "rmssd": None, "sdnn": None, "beats": int(n), "rejected": round(1 - float(sel.mean()), 3)})
            continue
        row = {"t": float(w0), "rmssd": round(float(np.sqrt(np.mean(dd ** 2))), 1),
               "sdnn": round(float(np.std(rr[a:b][sel], ddof=1)), 1), "beats": int(n),
               "hr": round(60000.0 / float(np.mean(rr[a:b][sel])), 1),
               "rejected": round(1 - float(sel.mean()), 3)}
        if cls is not None and len(cls):
            cc = cls[int(w0):int(min(len(cls), w0 + HRV_WINDOW_S))]
            cc = cc[(cc >= 0) & (cc != P.MOVING)]
            if len(cc) > HRV_WINDOW_S * 0.6:
                row["posture"] = P.CLASS_NAMES[int(np.bincount(cc, minlength=6).argmax())]
        windows.append(row)
    valid = [w for w in windows if w["rmssd"] is not None]
    by_posture: Dict[str, Any] = {}
    for name in P.CLASS_NAMES:
        vals = [w["rmssd"] for w in valid if w.get("posture") == name]
        if len(vals) >= 2:
            by_posture[name] = {"rmssd_median": round(float(np.median(vals)), 1), "windows": len(vals)}
    return {
        **how,
        "window_s": HRV_WINDOW_S,
        "rmssd_median": round(float(np.median([w["rmssd"] for w in valid])), 1) if valid else None,
        "sdnn_median": round(float(np.median([w["sdnn"] for w in valid])), 1) if valid else None,
        "rejected_share": round(1 - float(nn.mean()), 4),
        "by_posture": by_posture,
        "windows": windows,
    }


MOVING_SHARE_ACTIVE = 0.2  # a window with more of its seconds in movement than this is activity


def recovery_windows(hrv: Dict[str, Any], sec: Dict[str, np.ndarray],
                     resp: Optional[Dict[str, Any]]) -> Dict[str, Any]:
    """Per 5-minute window what a recovery/load estimate needs: heart rate, ln RMSSD, the share of
    seconds in movement (accelerometer), posture and breathing rate. Stage 2: values only."""
    moving = np.asarray(sec.get("moving", np.zeros(0)), dtype=bool)
    have = np.asarray(sec.get("have", np.zeros(0)), dtype=bool)
    rows_r = [r for r in ((resp or {}).get("rows") or []) if r.get("rate") is not None]
    rt = np.array([r["t"] for r in rows_r], dtype=float)
    rv = np.array([r["rate"] for r in rows_r], dtype=float)
    out = []
    for w in hrv.get("windows") or []:
        a, b = int(w["t"]), int(w["t"] + HRV_WINDOW_S)
        h = have[a:b] if len(have) else np.zeros(0, dtype=bool)
        row: Dict[str, Any] = {"t": w["t"], "hr": w.get("hr"), "rmssd": w["rmssd"],
                               "ln_rmssd": round(float(np.log(w["rmssd"])), 3) if w["rmssd"] else None,
                               "moving": round(float(moving[a:b][h].mean()), 3) if h.sum() > HRV_WINDOW_S * 0.5 else None}
        if w.get("posture"):
            row["posture"] = w["posture"]
        if len(rt):
            m = (rt >= a) & (rt < b)
            if m.sum() >= 3:
                row["breath"] = round(float(np.median(rv[m])), 1)
        out.append(row)
    return {"version": 1, "window_s": HRV_WINDOW_S, "source": hrv.get("source"), "windows": out}


# --------------------------------------------------------------------------- manager (server process)

class Analyzer:
    def __init__(self, cfg: Any, collector: Any):
        self.cfg = cfg
        self.collector = collector
        self.queue: Deque[str] = deque()
        self.running: Optional[str] = None
        self.errors: Dict[str, str] = {}
        self._wake = asyncio.Event()
        self._pool: Optional[ProcessPoolExecutor] = None
        self.state_path = cfg.home / "state.json"
        self.calibrations = P.CalibrationStore(cfg.home)
        self._last_purge = 0.0

    # ---- status

    def needs_analysis(self, d: Path, meta: Dict[str, Any]) -> bool:
        if meta.get("state") != "closed":
            return False
        # A new calibration does not mark old analyses out of date: postures follow it at the next
        # analysis (Analyse again, or choosing a calibration for the recording).
        res = read_result(d)
        if res is None:
            return True
        # the noise filter switched since: the ECG findings follow the setting
        e = (res.get("result") or res).get("ectopy") or {}
        return e.get("method") == "ecg" and e.get("noise_filter", True) != self.cfg.noise_filter

    def status(self, d: Path, meta: Dict[str, Any]) -> Dict[str, Any]:
        sid = d.name
        res = read_result(d)
        st: Dict[str, Any] = {"version": ANALYSIS_VERSION, "scheduled_at": self.cfg.analysis_time}
        if self.running == sid:
            try:
                st["progress"] = float(progress_path(d).read_text())
            except (OSError, ValueError):
                st["progress"] = 0.0
            st["state"] = "running"
        elif sid in self.queue:
            st["state"] = "queued"
        elif sid in self.errors:
            st["state"] = "error"
            st["error"] = self.errors[sid]
        elif meta.get("state") != "closed":
            st["state"] = "recording"
        elif res is None:
            st["state"] = "pending"
        else:
            st["state"] = "done"
        if res is not None:
            st["created_at"] = res.get("created_at")
        if st["state"] == "pending" and self._overdue():
            st["deferred"] = "recording" if self.collector.session is not None else "starting"
        return st

    def _overdue(self) -> bool:
        if not self.cfg.analysis_time:
            return False
        if self.cfg.analysis_time == "end":
            return True
        now = datetime.now()
        hh, mm = (int(x) for x in self.cfg.analysis_time.split(":"))
        return now >= now.replace(hour=hh, minute=mm, second=0, microsecond=0)

    # ---- control

    def request(self, session_id: str) -> None:
        self.errors.pop(session_id, None)
        if session_id != self.running and session_id not in self.queue:
            self.queue.append(session_id)
            self._wake.set()

    def request_all(self, only_needed: bool = True) -> int:
        n = 0
        for d in reversed(list_session_dirs(self.cfg.sessions_dir)):  # oldest first
            meta = read_meta(d) or {}
            if meta.get("state") == "closed" and (not only_needed or self.needs_analysis(d, meta)):
                self.request(d.name)
                n += 1
        return n

    async def run(self) -> None:
        loop = asyncio.get_running_loop()
        loop.create_task(self._scheduler())
        while True:
            if not self.queue:
                self._wake.clear()
                await self._wake.wait()
                continue
            sid = self.queue.popleft()
            d = self.cfg.sessions_dir / sid
            if not (d / "meta.json").exists():
                continue
            self.running = sid
            log.info("analysis started: %s", sid)
            try:
                if self._pool is None:
                    self._pool = ProcessPoolExecutor(1, mp_context=mp.get_context("spawn"), initializer=_lower_priority)
                info = await loop.run_in_executor(self._pool, run_analysis, str(d), str(self.cfg.home))
                log.info("analysis done: %s (%.1f s)", sid, info["runtime_s"])
            except Exception as e:  # keep the server alive, show the error in the UI
                log.exception("analysis failed: %s", sid)
                self.errors[sid] = str(e) or e.__class__.__name__
                if self._pool is not None:
                    self._pool.shutdown(wait=False, cancel_futures=True)
                    self._pool = None
            finally:
                self.running = None
                if not self.queue and self._pool is not None:
                    self._pool.shutdown(wait=False)  # free the worker's memory between runs
                    self._pool = None

    async def _scheduler(self) -> None:
        """Once a day at analysis_time, catch up on missed days, never during a recording."""
        while True:
            try:
                self._tick()
            except Exception:
                log.exception("scheduler")
            await asyncio.sleep(30)

    def _tick(self) -> None:
        if time.time() - self._last_purge > 3600:
            from .trash import Trash
            self._last_purge = time.time()
            n = Trash(self.cfg.home, self.cfg.sessions_dir).purge_expired()
            if n:
                log.info("trash: purged %d recording(s) older than 30 days", n)
        at = self.cfg.analysis_time
        if not at:
            return
        if at == "end":
            # as soon as a recording ends; a failed one waits for the button instead of retrying forever
            if self.collector.session is None and not self.queue and self.running is None:
                n = 0
                for d in reversed(list_session_dirs(self.cfg.sessions_dir)):
                    meta = read_meta(d) or {}
                    if meta.get("state") == "closed" and d.name not in self.errors and self.needs_analysis(d, meta):
                        self.request(d.name)
                        n += 1
                if n:
                    log.info("analysis after recording: %d queued", n)
            return
        now = datetime.now()
        hh, mm = (int(x) for x in at.split(":"))
        due = now.replace(hour=hh, minute=mm, second=0, microsecond=0)
        today = now.strftime("%Y-%m-%d")
        state = self._read_state()
        if now < due or state.get("last_scheduled_run") == today:
            return
        if self.collector.session is not None:
            return  # wait until the recording ends
        n = self.request_all(only_needed=True)
        log.info("scheduled analysis: %d night(s) queued", n)
        state["last_scheduled_run"] = today
        write_json_atomic(self.state_path, state)

    def _read_state(self) -> Dict[str, Any]:
        try:
            return json.loads(self.state_path.read_text())
        except (OSError, ValueError):
            return {}

    def shutdown(self) -> None:
        if self._pool is not None:
            self._pool.shutdown(wait=False, cancel_futures=True)
