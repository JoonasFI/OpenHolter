"""Hand marks on extra-beat detections: "noise" (not an extra beat), "sure" (a real one, also
one the noise filter set aside) and "suggested" (found by "Mark similar", waiting for a decision).

The marks live in sessions/<id>/marks.json, next to the recording and apart from the analysis
cache, so a new analysis keeps them. They are applied when a result is read: the counts, rates
by posture and hour follow the marks, and the raw analysis stays as it was."""
from __future__ import annotations

import copy
from datetime import datetime
from pathlib import Path
from typing import Any, Dict, List, Optional

import numpy as np

from .storage import write_json_atomic

MARKS = ("noise", "sure", "suggested")
MATCH_S = 0.05  # a mark belongs to the detection within 50 ms (a new analysis may move a beat a sample)
SIMILAR_CORR = 0.9


def marks_path(session_dir: Path) -> Path:
    return session_dir / "marks.json"


def read_marks(session_dir: Path) -> List[Dict[str, Any]]:
    import json
    try:
        data = json.loads(marks_path(session_dir).read_text())
    except (OSError, ValueError):
        return []
    return [m for m in data.get("marks", []) if m.get("mark") in MARKS and isinstance(m.get("t"), (int, float))]


def write_marks(session_dir: Path, marks: List[Dict[str, Any]]) -> None:
    marks = sorted(marks, key=lambda m: m["t"])
    if marks:
        write_json_atomic(marks_path(session_dir), {"version": 1, "marks": marks})
    else:
        try:
            marks_path(session_dir).unlink()
        except FileNotFoundError:
            pass


def set_mark(session_dir: Path, t: float, mark: Optional[str]) -> List[Dict[str, Any]]:
    """Set (or with None clear) the mark of the detection at t."""
    marks = [m for m in read_marks(session_dir) if abs(m["t"] - t) > MATCH_S]
    if mark:
        if mark not in MARKS:
            raise ValueError(mark)
        marks.append({"t": round(float(t), 3), "mark": mark, "at": datetime.now().astimezone().isoformat(timespec="seconds")})
    write_marks(session_dir, marks)
    return read_marks(session_dir)


def settle_suggestions(session_dir: Path, accept: bool) -> List[Dict[str, Any]]:
    """Turn every suggestion into a noise mark, or drop them all."""
    marks = read_marks(session_dir)
    out = []
    for m in marks:
        if m["mark"] != "suggested":
            out.append(m)
        elif accept:
            out.append({**m, "mark": "noise"})
    write_marks(session_dir, out)
    return read_marks(session_dir)


def _find(items: List[Dict[str, Any]], t: float) -> Optional[Dict[str, Any]]:
    best, bd = None, MATCH_S
    for d in items:
        dd = abs(d["t"] - t)
        if dd <= bd:
            best, bd = d, dd
    return best


def review_state(before: List[Dict[str, Any]], active: List[Dict[str, Any]], aside: List[Dict[str, Any]]) -> Dict[str, Any]:
    """How far the extra beats have been checked by hand, for all and per kind: the automatic count,
    how many are still unchecked (counted but not marked sure), marked noise, and added by hand."""
    out: Dict[str, Any] = {}
    for key, pick in (("all", lambda d: True), ("ves", lambda d: d.get("kind") == "ves"), ("sves", lambda d: d.get("kind") == "sves")):
        out[key] = {
            "auto": sum(1 for d in before if pick(d)),
            "unreviewed": sum(1 for d in active if pick(d) and d.get("mark") != "sure"),
            "noise": sum(1 for d in aside if pick(d) and d.get("reason") == "manual"),
            "added": sum(1 for d in active if pick(d) and d.get("restored")),
        }
    return out


def apply_marks(result: Optional[Dict[str, Any]], marks: List[Dict[str, Any]]) -> Optional[Dict[str, Any]]:
    """The result with the hand marks applied to its ECG extra beats. Adds ectopy["set_aside"]
    (every detection left out, by the filter or by hand, with its reason) and ectopy["manual"]."""
    if not result or not (result.get("ectopy") or {}).get("method") == "ecg":
        return result
    res = copy.deepcopy(result)
    ect = res["ectopy"]
    active = list(ect.get("details") or [])
    in_active = {round(d["t"], 3) for d in active}
    aside = [dict(e) for e in ect.get("noise_events") or [] if round(e["t"], 3) not in in_active]
    manual = {"noise": 0, "sure": 0, "suggested": 0}
    for m in marks:
        d = _find(active, m["t"])
        if m["mark"] == "noise" and d is not None:
            active.remove(d)
            aside.append({**d, "reason": "manual", "mark": "noise"})
            manual["noise"] += 1
        elif m["mark"] == "sure":
            if d is not None:
                d["mark"] = "sure"
            else:
                e = _find(aside, m["t"])
                if e is not None:
                    aside.remove(e)
                    restored = {k: v for k, v in e.items() if k != "reason"}
                    active.append({**restored, "mark": "sure", "restored": e.get("reason")})
                    manual["sure"] += 1
        elif m["mark"] == "suggested":
            if d is not None:
                d["mark"] = "suggested"
                manual["suggested"] += 1
    active.sort(key=lambda d: d["t"])
    aside.sort(key=lambda d: d["t"])
    ect["details"] = active
    ect["set_aside"] = aside
    ect["manual"] = manual
    ect["review"] = review_state(result["ectopy"].get("details") or [], active, aside)
    if not (manual["noise"] or manual["sure"]):
        return res
    before = {round(d["t"], 3) for d in result["ectopy"].get("details") or []}
    removed = [d for d in aside if round(d["t"], 3) in before]
    added = [d for d in active if round(d["t"], 3) not in before]
    ect["events"] = [round(d["t"], 3) for d in active]
    ect["count"] = len(active)
    ect["share"] = round(len(active) / ect["beats"], 6) if ect.get("beats") else None
    for k in ("ves", "sves"):
        ect[k] = sum(1 for d in active if d["kind"] == k)
    ect["unclassified"] = sum(1 for d in active if d["kind"] == "premature")
    ect["ves_morphology_only"] = sum(1 for d in active if d["kind"] == "ves" and not d.get("premature", True))
    t0 = ect.get("t0_wall")
    if t0 is not None:
        hours: Dict[str, int] = {}
        for d in active:
            h = datetime.fromtimestamp(t0 + d["t"]).strftime("%H:00")
            hours[h] = hours.get(h, 0) + 1
        ect["by_hour"] = hours
    by = ect.get("by_posture")
    secs = (res.get("posture") or {}).get("seconds") or {}
    if by is not None:
        for d, sign in [(d, -1) for d in removed] + [(d, 1) for d in added]:
            name = d.get("posture")
            if not name:
                continue
            row = by.setdefault(name, {"count": 0, "per_hour": None, "share": None, "beats": 0})
            row["count"] = max(0, row["count"] + sign)
        for name, row in by.items():
            s = secs.get(name, 0)
            if row.get("per_hour") is not None or (s >= 60 and row["count"]):
                row["per_hour"] = round(row["count"] / (s / 3600), 2) if s >= 60 else None
                row["share"] = round(row["count"] / row["beats"], 6) if row.get("beats") and s >= 60 else None
    return res


def read_result_marked(session_dir: Path) -> Optional[Dict[str, Any]]:
    from .analysis import read_result
    return apply_marks(read_result(session_dir), read_marks(session_dir))


def similar_detections(ecg_t: np.ndarray, ecg_uv: np.ndarray, fs: float, ect: Dict[str, Any],
                       t: float) -> List[float]:
    """Detections (counted or set aside) whose QRS looks like the one at t: correlation of the
    -100…+250 ms window, after removing the local baseline, at least SIMILAR_CORR and an
    amplitude within 0.6–1.6 times. The one at t itself is not returned."""
    cands = sorted({round(d["t"], 3) for d in (ect.get("details") or []) + (ect.get("set_aside") or ect.get("noise_events") or [])})
    if not len(ecg_t) or not cands:
        return []
    pre, post, side = int(0.10 * fs), int(0.25 * fs), int(0.4 * fs)

    def window(x: float) -> Optional[np.ndarray]:
        i = int(np.searchsorted(ecg_t, x))
        if i - pre - side < 0 or i + post + side >= len(ecg_uv):
            return None
        seg = ecg_uv[i - pre - side:i + post + side + 1].astype(float)
        seg = seg - np.convolve(seg, np.ones(side) / side, mode="same")  # drop baseline wander
        w = seg[side:side + pre + post + 1]
        return w - w.mean()

    ref = window(t)
    if ref is None or not np.any(ref):
        return []
    rn = float(np.linalg.norm(ref))
    out = []
    for x in cands:
        if abs(x - t) <= MATCH_S:
            continue
        w = window(x)
        if w is None:
            continue
        wn = float(np.linalg.norm(w))
        if wn == 0 or not 0.6 <= wn / rn <= 1.6:
            continue
        if float(np.dot(ref, w) / (rn * wn)) >= SIMILAR_CORR:
            out.append(x)
    return out
