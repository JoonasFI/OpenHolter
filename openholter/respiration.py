"""Breathing rate from the H10's own signals: chest movement, R-peak height and RR intervals.

Three independent estimates per window:

  acc   the strap sits round the chest, so every breath moves it: the accelerometer's main
        direction of change (PCA of the three axes) oscillates at the breathing rate.
  amp   ECG-derived respiration: breathing shifts the heart and changes the chest's
        impedance, so the R-peak height swings with each breath.
  rsa   respiratory sinus arrhythmia: the heart speeds up on inhaling and slows down on
        exhaling, so the RR intervals swing with each breath (weaker in older people and
        with very slow breathing).

Each is the strongest spectral peak in 0.1-0.7 Hz (6-42 breaths/min) of a 60 s window, with a
quality figure: the share of the band's power near that peak. The windows combine the sources
that agree; a window where they disagree, or where the body is moving, gets no rate.
numpy only: the Mac mini runs Apple's Python 3.9 without scipy.
"""
from __future__ import annotations

from typing import Any, Dict, List, Optional, Tuple

import numpy as np

RESP_VERSION = 2      # bump when the method changes: cached results are recomputed
WIN_S = 60.0          # window length
STEP_S = 30.0         # windows overlap by half
F_LO, F_HI = 0.10, 0.70   # 6-42 breaths/min
GRID_HZ = 4.0         # beat-based series are resampled to this rate
AGREE_BPM = 2.0       # two sources agree when their rates differ by at most this
# Breathing rate does not jump from one minute to the next: a window more than this far from the
# median of its neighbours (two windows, i.e. one minute, either side) is dropped. Set on the tuning
# data (BIDMC 01-26, CEBS rest and after-music recordings) before the long CEBS recordings were opened.
NEIGHBOUR_BPM = 4.0
NEIGHBOURS = 2
# Minimum peak quality per source to take part, and to stand alone when no other source agrees.
# The ECG limits were set on the first half of BIDMC (records 01-26) only and then locked; the second
# half is the test. The accelerometer has no public reference yet: its limits are provisional.
Q_MIN = {"acc": 0.30, "amp": 0.30, "rsa": 0.30}
Q_ALONE = {"acc": 0.40, "amp": 0.50, "rsa": 0.60}


def peak_rate(x: np.ndarray, fs: float) -> Tuple[Optional[float], float]:
    """Breaths/min at the strongest peak in the breathing band, and its quality (0..1)."""
    x = np.asarray(x, dtype=np.float64)
    n = len(x)
    if n < fs * 20 or not np.all(np.isfinite(x)):
        return None, 0.0
    t = np.arange(n)
    x = x - np.polyval(np.polyfit(t, x, 1), t)  # remove drift
    x = x * np.hanning(n)
    nfft = 1 << int(np.ceil(np.log2(n * 8)))  # zero padding: finer frequency grid
    p = np.abs(np.fft.rfft(x, nfft)) ** 2
    f = np.fft.rfftfreq(nfft, 1 / fs)
    band = (f >= F_LO) & (f <= F_HI)
    if not band.any() or p[band].sum() <= 0:
        return None, 0.0
    fb, pb = f[band], p[band]
    i = int(np.argmax(pb))
    # a maximum on the edge of the band is the slope of something outside it (slow movement, drift
    # below 6/min, or noise above 42/min), not a breathing peak
    if fb[i] <= F_LO + 0.015 or fb[i] >= F_HI - 0.015:
        return None, 0.0
    near = np.abs(fb - fb[i]) <= 0.03
    return float(fb[i] * 60), float(pb[near].sum() / pb.sum())


def _resample_events(t: np.ndarray, v: np.ndarray, a: float, b: float) -> Optional[np.ndarray]:
    """Irregular beat series on a regular GRID_HZ grid over [a, b)."""
    m = (t >= a - 2) & (t < b + 2) & np.isfinite(v)
    if m.sum() < (b - a) * 0.6:  # fewer than ~36 beats a minute of usable values
        return None
    grid = np.arange(a, b, 1 / GRID_HZ)
    return np.interp(grid, t[m], v[m])


def acc_series(acc_t: np.ndarray, acc_mg: np.ndarray, fs_out: float = 10.0) -> Tuple[np.ndarray, np.ndarray]:
    """Accelerometer averaged down to fs_out (breathing is slow; this also removes most noise)."""
    if len(acc_t) == 0:
        return np.zeros(0), np.zeros((0, 3))
    base = int(np.floor(acc_t[0] * fs_out))
    k = np.floor(acc_t * fs_out).astype(np.int64) - base
    n = int(k[-1]) + 1
    sums = np.zeros((n, 3))
    cnt = np.zeros(n)
    np.add.at(sums, k, acc_mg.astype(np.float64))
    np.add.at(cnt, k, 1)
    ok = cnt > 0
    t = (np.nonzero(ok)[0] + base) / fs_out
    return t, sums[ok] / cnt[ok, None]


def acc_window(t: np.ndarray, xyz: np.ndarray, a: float, b: float, fs: float = 10.0) -> Tuple[Optional[float], float, bool]:
    """(rate, quality, moving) for one window of the averaged accelerometer."""
    m = (t >= a) & (t < b)
    if m.sum() < (b - a) * fs * 0.8:
        return None, 0.0, False
    w = xyz[m] - xyz[m].mean(axis=0)
    # moving: the direction of gravity changes a lot (turning over, getting up), far beyond breathing
    moving = bool(np.max(np.sqrt(np.sum((xyz[m] - np.median(xyz[m], axis=0)) ** 2, axis=1))) > 150)
    # 3x3 covariance (einsum, not matmul: numpy + Accelerate on older macOS emits spurious FP warnings)
    c = np.einsum("ni,nj->ij", w, w) / len(w)
    vals, vecs = np.linalg.eigh(c)
    s = np.sum(w * vecs[:, -1], axis=1)  # the main direction of movement
    r, q = peak_rate(s, fs)
    return r, q, moving


def estimate(beat_t: np.ndarray, rr_ms: np.ndarray, r_amp: np.ndarray, ectopic: np.ndarray,
             acc_t: Optional[np.ndarray], acc_xyz: Optional[np.ndarray], duration: float,
             win: float = WIN_S, step: float = STEP_S) -> List[Dict[str, Any]]:
    """Windowed breathing rate. beat_t: R peaks (s); rr_ms: RR before each beat (NaN where not
    usable); r_amp: R-peak height; ectopic: bool per beat (extra beats and the beat after them are
    left out, they distort both ECG-based estimates)."""
    rr = np.asarray(rr_ms, dtype=np.float64).copy()
    amp = np.asarray(r_amp, dtype=np.float64).copy()
    bad = np.asarray(ectopic, dtype=bool).copy()
    bad[1:] |= bad[:-1]
    rr[bad] = np.nan
    amp[bad] = np.nan
    out: List[Dict[str, Any]] = []
    a = 0.0
    while a + win <= duration + 1e-6:
        b = a + win
        row: Dict[str, Any] = {"t": round(a + win / 2, 1)}
        src: Dict[str, Tuple[float, float]] = {}
        moving = False
        if acc_t is not None and acc_xyz is not None and len(acc_t):
            r, q, moving = acc_window(acc_t, acc_xyz, a, b)
            if r is not None and q >= Q_MIN["acc"] and not moving:
                src["acc"] = (r, q)
        for name, series in (("amp", amp), ("rsa", rr)):
            g = _resample_events(beat_t, series, a, b)
            if g is not None:
                r, q = peak_rate(g, GRID_HZ)
                if r is not None and q >= Q_MIN[name]:
                    src[name] = (r, q)
        row["sources"] = {k: [round(v[0], 1), round(v[1], 2)] for k, v in src.items()}
        row["moving"] = moving
        row["rate"], row["quality"] = _fuse(src, moving)
        out.append(row)
        a += step
    _neighbour_check(out)
    return out


def _neighbour_check(rows: List[Dict[str, Any]]) -> None:
    rates = [r["rate"] for r in rows]
    for i, r in enumerate(rows):
        if rates[i] is None:
            continue
        nb = [rates[j] for j in range(max(0, i - NEIGHBOURS), min(len(rows), i + NEIGHBOURS + 1))
              if j != i and rates[j] is not None]
        if nb and abs(rates[i] - float(np.median(nb))) > NEIGHBOUR_BPM:
            r["rate"], r["quality"], r["outlier"] = None, "none", True


def _fuse(src: Dict[str, Tuple[float, float]], moving: bool) -> Tuple[Optional[float], str]:
    """One rate from the sources that agree: "good" when two or more agree, "fair" when one source
    alone is very clear, otherwise no rate."""
    if moving or not src:
        return None, "none"
    names = list(src)
    best: List[str] = []
    for n in names:  # the largest group agreeing with one source
        grp = [m for m in names if abs(src[m][0] - src[n][0]) <= AGREE_BPM]
        if len(grp) > len(best) or (len(grp) == len(best) and sum(src[m][1] for m in grp) > sum(src[m][1] for m in best)):
            best = grp
    if len(best) >= 2:
        w = np.array([src[m][1] for m in best])
        return round(float(np.sum(w * np.array([src[m][0] for m in best])) / w.sum()), 1), "good"
    alone = [m for m in names if src[m][1] >= Q_ALONE[m]]
    if alone:
        m = max(alone, key=lambda k: src[k][1] - Q_ALONE[k])
        return round(src[m][0], 1), "fair"
    return None, "none"


def summarize(rows: List[Dict[str, Any]]) -> Dict[str, Any]:
    r = np.array([x["rate"] for x in rows if x["rate"] is not None], dtype=float)
    if not len(r):
        return {"windows": len(rows), "covered": 0.0}
    return {"windows": len(rows), "covered": round(len(r) / max(1, len(rows)), 3),
            "median": round(float(np.median(r)), 1), "p10": round(float(np.percentile(r, 10)), 1),
            "p90": round(float(np.percentile(r, 90)), 1)}


# ---------------------------------------------------------------------------- a recording

def resp_path(session_dir: Any) -> Any:
    from .analysis import ANALYSIS_VERSION
    return session_dir / "cache" / f"respiration-v{ANALYSIS_VERSION}.{RESP_VERSION}.json"


def read_respiration(session_dir: Any) -> Optional[Dict[str, Any]]:
    import json
    try:
        return json.loads(resp_path(session_dir).read_text())
    except (OSError, ValueError):
        return None


def compute_respiration(session_dir: Any) -> Dict[str, Any]:
    """Breathing rate for a recording, cached next to the analysis."""
    from pathlib import Path

    from .analysis import compute_beats, read_beats, read_result
    from .beats import _movavg
    from .sessions import assemble
    from .storage import write_json_atomic

    d = Path(session_dir)
    s = assemble(d)
    b = read_beats(d) or compute_beats(d)
    bt = np.asarray(b.get("t_ms") or [], dtype=float) / 1000
    out: Dict[str, Any] = {"version": RESP_VERSION, "window_s": WIN_S, "step_s": STEP_S, "rows": [], "summary": {}}
    if len(bt) > 30 and len(s.ecg_uv) > s.ecg_fs * 60:
        fs = float(s.ecg_fs)
        v = s.ecg_uv.astype(np.float64)
        k = int(round(0.6 * fs))
        base = v - _movavg(_movavg(v, k), k)
        idx = np.clip(np.searchsorted(s.ecg_t, bt), 0, len(v) - 1)
        amp = base[idx]
        rr = np.full(len(bt), np.nan)
        rr[1:] = np.diff(bt) * 1000
        rr[(rr < 250) | (rr > 3000)] = np.nan
        # extra beats from the analysis are left out of both ECG-based series
        ectopic = np.zeros(len(bt), dtype=bool)
        res = read_result(d) or {}
        for det in ((res.get("ectopy") or {}).get("details")) or []:
            i = int(np.searchsorted(bt, det["t"] - 0.01))
            if i < len(bt) and abs(bt[i] - det["t"]) < 0.01:
                ectopic[i] = True
        # no skin contact: the strap streams noise, nothing to estimate from
        for a, e in (s.no_contact or []):
            m = (bt >= a) & (bt <= e)
            rr[m] = np.nan
            amp[m] = np.nan
        at, axyz = acc_series(s.acc_t, s.acc_mg)
        rows = estimate(bt, rr, amp, ectopic, at, axyz, s.duration)
        out["rows"] = [{"t": r["t"], "rate": r["rate"], "quality": r["quality"]} for r in rows]
        out["summary"] = summarize(rows)
    write_json_atomic(resp_path(d), out)
    return out
