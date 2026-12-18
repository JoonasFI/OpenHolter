"""Protocol, storage and decoding round trips. Run: python -m pytest tests  (or python tests/test_pipeline.py)"""
import gzip
import struct
import tempfile
from datetime import datetime
from pathlib import Path

import numpy as np

from openholter import pmd
from openholter.sessions import assemble, ecg_window, summarize
from openholter.simulator import TRUE_FS, generate_night
from openholter.storage import iter_records


def test_ecg_frame_roundtrip():
    v = np.array([0, 1, -1, 8_388_607, -8_388_608, 1234, -1234], dtype=np.int32)
    f = pmd.parse_frame(pmd.encode_frame(pmd.ECG, 123456789, v))
    assert f.measurement == pmd.ECG and f.sensor_ts_ns == 123456789
    assert f.samples.tolist() == v.tolist()


def test_known_h10_ecg_bytes():
    # measurement 0, timestamp, frame type 0, samples 0x000064 (=100) and 0xFFFF9C (=-100)
    raw = bytes([0x00]) + struct.pack("<Q", 5) + bytes([0x00, 0x64, 0x00, 0x00, 0x9C, 0xFF, 0xFF])
    assert pmd.parse_frame(raw).samples.tolist() == [100, -100]


def test_acc_frame_roundtrip():
    g = np.array([[10, -20, 1000], [-1000, 5, 3]], dtype=np.int32)
    f = pmd.parse_frame(pmd.encode_frame(pmd.ACC, 1, g))
    assert f.samples.tolist() == g.tolist()


def test_start_commands():
    assert pmd.start_ecg_command().hex() == "02000001820001010e00"
    assert pmd.start_acc_command(50, 16, 4).hex() == "02020001320001011000020104 00".replace(" ", "")


def test_heart_rate():
    hr = pmd.parse_heart_rate(pmd.encode_heart_rate(61, [983.4, 1001.0]))
    assert hr.bpm == 61 and [round(r) for r in hr.rr_ms] == [983, 1001] and hr.contact is True


def test_control_response_and_settings():
    resp = pmd.parse_control_response(bytes([0xF0, 0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x82, 0x00, 0x01, 0x01, 0x0E, 0x00]))
    assert resp.ok
    assert pmd.parse_settings(resp.params) == {"sample_rate": [130], "resolution": [14]}


def test_truncated_chunk_is_readable():
    with tempfile.TemporaryDirectory() as d:
        p = Path(d) / "x.rec.gz"
        with gzip.open(p, "wb") as f:
            for i in range(100):
                f.write(struct.pack("<BHHqq", 1, 0, 3, i, i) + b"abc")
        data = p.read_bytes()
        p.write_bytes(data[: len(data) - 30])  # simulate a crash mid-write
        n = sum(1 for _ in iter_records(p))
        assert 0 < n <= 100


def test_simulated_night_decodes():
    with tempfile.TemporaryDirectory() as d:
        sd = generate_night(Path(d), hours=0.25, start=datetime(2026, 1, 1, 23, 0), seed=3)
        s = assemble(sd)
        assert abs(s.ecg_fs - TRUE_FS) < 0.01
        assert len(s.ecg_uv) > 0.18 * 3600 * 130  # minus the simulated ~95 s BLE drop-out
        assert np.all(np.diff(s.ecg_t) > 0)
        assert any(b - a > 60 for a, b in summarize(s)["gaps"])
        # sample spacing equals the sensor clock, independent of BLE latency jitter
        d_t = np.diff(s.ecg_t)
        assert np.median(np.abs(d_t - 1 / TRUE_FS)) < 1e-6
        # session time starts near 0 despite simulated BLE latency
        assert 0 <= s.ecg_t[0] < 1.0
        w = ecg_window(s, 60, 70, 1500)
        assert w["mode"] == "raw" and len(w["v"]) > 1200
        e = ecg_window(s, 0, s.duration, 800)
        assert e["mode"] == "envelope" and len(e["min"]) == 800
        summ = summarize(s)
        assert 40 < summ["hr_mean"] < 90 and summ["quality_score"] > 0.5


def test_posture_and_ectopy_on_simulated_night():
    import json
    from openholter import posture as P
    from openholter.analysis import ectopy, heart_rate_variability
    from openholter.simulator import POSTURE_G, SyntheticBody
    with tempfile.TemporaryDirectory() as d:
        sd = generate_night(Path(d), hours=1.5, start=datetime(2026, 1, 1, 23, 0), seed=4)
        s = assemble(sd)
        truth = json.loads((sd / "simulation_truth.json").read_text())
        body = SyntheticBody(seed=4, night=True, hours=1.5)  # same seed -> same strap orientation
        cal = P.Calibration("t", 0, "test", {k: body.strap @ np.array(POSTURE_G[k], float) for k in ("supine", "left")}, {})
        assert not cal.quality()["warnings"]
        cls = P.classify_night(P.per_second(s.acc_t, s.acc_mg, s.duration), cal)["cls"]
        true = np.full(len(cls), -1)
        for a, b, p in truth["schedule"]:
            true[int(a):min(len(cls), int(b))] = P.POSTURES.index(p)
        m = (cls >= 0) & (cls < 5) & (true >= 0)
        assert (cls[m] == true[m]).mean() > 0.97
        e = ectopy(s.rr_t, s.rr_ms, cls, 0)
        ves = np.array(truth["ves_times"])
        ev = np.array(e["events"])
        hits = sum(np.min(np.abs(ves - x)) < 1.5 for x in ev)
        assert len(ev) > 0 and hits / len(ev) > 0.95  # precision
        assert hits / len(ves) > 0.85  # recall (couplets count once)
        hrv = heart_rate_variability(s.rr_t, s.rr_ms, cls)
        assert 20 < hrv["rmssd_median"] < 90


def test_trash_roundtrip():
    from openholter.trash import Trash
    with tempfile.TemporaryDirectory() as d:
        home = Path(d)
        sessions = home / "sessions"
        sd = generate_night(sessions, hours=0.05, start=datetime(2026, 1, 1, 23, 0), seed=2)
        t = Trash(home, sessions)
        name = t.move_in(sd)
        assert not sd.exists() and [e["name"] for e in t.list()] == [name]
        assert t.list()[0]["purge_in_days"] > 29
        assert t.restore(name) == sd.name and sd.exists() and not t.list()
        assert not (sd / ".deleted.json").exists()
        t.purge(t.move_in(sd))
        assert not t.list() and not sd.exists()
        try:
            t.purge("../sessions")  # never outside the trash
            raise AssertionError("path escape not rejected")
        except KeyError:
            pass


def test_pdf_report():
    from openholter.report import build_report
    with tempfile.TemporaryDirectory() as d:
        home = Path(d)
        sd = generate_night(home / "sessions", hours=0.3, start=datetime(2026, 1, 1, 23, 0), seed=6)
        info = build_report(str(sd), str(home))
        pdf = Path(info["path"]).read_bytes()
        assert pdf.startswith(b"%PDF") and info["bytes"] > 20_000
        assert pdf.count(b"/Type /Page") - pdf.count(b"/Type /Pages") >= 3  # summary, strips, full disclosure


def test_no_skin_contact_is_excluded():
    """An unworn H10 keeps streaming noise and an invented rate; contact=False periods must not count."""
    from openholter import simulator
    from openholter.analysis import ectopy
    original = simulator.SyntheticBody.in_off
    simulator.SyntheticBody.in_off = lambda self, t: 300 <= t < 500
    try:
        with tempfile.TemporaryDirectory() as d:
            sd = generate_night(Path(d), hours=0.25, start=datetime(2026, 1, 1, 23, 0), seed=9)
            s = assemble(sd)
    finally:
        simulator.SyntheticBody.in_off = original
    # the simulated night also has a BLE drop-out from 490 s, so the flagged period ends there
    assert len(s.no_contact) == 1 and abs(s.no_contact[0][0] - 300) < 3 and 485 < s.no_contact[0][1] < 502
    assert not np.any((s.rr_t > 302) & (s.rr_t < 498)) and not np.any((s.hr_t > 302) & (s.hr_t < 498))
    summ = summarize(s)
    assert summ["quality_windows"]["none"] >= 17 and 180 < summ["no_contact_s"] < 210
    assert all(not (302 < t < 498) for t in ectopy(s.rr_t, s.rr_ms, None, 0)["events"])


def test_unworn_strap_is_let_go_to_sleep():
    """A connected but unworn H10 keeps streaming and drains its battery (found when a strap went flat
    overnight): with no skin contact and no recording the link is dropped and the strap left alone."""
    import asyncio
    from openholter.collector import Collector
    from openholter.config import load_config
    from openholter.live import LiveHub
    from openholter.simulator import SimLink, SyntheticBody

    async def run(home):
        cfg = load_config()  # OPENHOLTER_HOME points at the temporary folder
        cfg.release_unworn_s, cfg.rest_after_release_s, cfg.prevent_sleep = 1.0, 2.0, "never"
        body = SyntheticBody(seed=3, night=False)
        body.in_off = lambda t: True  # nobody wears it
        opened = []
        def factory():
            opened.append(time.monotonic())
            return SimLink(body)
        col = Collector(cfg, LiveHub(), link_factory=factory)
        task = asyncio.get_running_loop().create_task(col.run())
        states = []
        t0 = time.monotonic()
        while time.monotonic() - t0 < 8:
            await asyncio.sleep(0.2)
            states.append((round(time.monotonic() - t0, 1), col.state, col.detail))
        task.cancel()
        return opened, states, col

    import os
    import time
    with tempfile.TemporaryDirectory() as d:
        old = os.environ.get("OPENHOLTER_HOME")
        os.environ["OPENHOLTER_HOME"] = d
        try:
            opened, states, col = asyncio.run(run(d))
        finally:
            if old is None:
                os.environ.pop("OPENHOLTER_HOME", None)
            else:
                os.environ["OPENHOLTER_HOME"] = old
    assert col.session is None  # never recorded: nobody wore it
    rested = [s for s in states if "lepää" in s[2]]
    assert rested, states  # it was let go and left to rest
    # while resting the state stays "resting" (no flip-flop back to "searching" every few seconds)
    first = states.index(rested[0])
    rest_part = [s for s in states[first:] if s[0] < rested[0][0] + 1.8]
    assert all("lepää" in s[2] for s in rest_part), rest_part
    # it is not reconnected while resting: the next connection comes only after the 2 s rest
    assert len(opened) >= 2 and opened[1] - opened[0] > 3.0, opened


def test_breathing_rate_from_each_source():
    """Breathing at 15/min shows in RR intervals and R-peak height, 12/min in chest movement: each
    source alone finds its rate, and a window where the body moves gets no rate."""
    from openholter import respiration as R
    dur = 300.0
    bt = np.cumsum(np.full(400, 0.85))
    bt = bt[bt < dur]
    f = 15 / 60
    rr = 850 + 40 * np.sin(2 * np.pi * f * bt)
    amp = 1000 + 120 * np.sin(2 * np.pi * f * bt + 1)
    ect = np.zeros(len(bt), dtype=bool)
    rows = R.estimate(bt, rr, amp, ect, None, None, dur)
    rates = [r["rate"] for r in rows if r["rate"] is not None]
    assert rates and all(abs(x - 15) < 1 for x in rates), rows[:3]
    # chest movement only (no beats): 12/min along one axis, plus gravity
    at = np.arange(0, dur, 0.1)
    xyz = np.c_[30 * np.sin(2 * np.pi * 0.2 * at), np.zeros_like(at), 1000 + 0 * at]
    rows = R.estimate(np.zeros(0), np.zeros(0), np.zeros(0), np.zeros(0, bool), at, xyz, dur)
    assert all(abs(r["rate"] - 12) < 1 for r in rows if r["rate"] is not None) and any(r["rate"] for r in rows)
    # turning over in the middle: the windows that include it get no rate
    xyz2 = xyz.copy()
    xyz2[(at > 140) & (at < 150), 1] = 900
    rows = R.estimate(np.zeros(0), np.zeros(0), np.zeros(0), np.zeros(0, bool), at, xyz2, dur)
    for r in rows:
        if abs(r["t"] - 145) < 25:
            assert r["rate"] is None and r["moving"], r


def test_ecg_beat_detection_and_morphology():
    """Premature beats found from the ECG itself, couplets included, simulated VES classified as VES."""
    import json
    from openholter.beats import classify_beats
    with tempfile.TemporaryDirectory() as d:
        sd = generate_night(Path(d), hours=1.0, start=datetime(2026, 1, 1, 23, 0), seed=12)
        s = assemble(sd)
        truth = np.array(json.loads((sd / "simulation_truth.json").read_text())["ves_times"])
    res = classify_beats(s.ecg_t, s.ecg_uv, s.ecg_fs, s.duration, s.no_contact)
    ev = np.array(res["events"])
    from openholter.sessions import gaps
    inner = truth[(truth > 61) & (truth < s.duration - 61)]
    for a, b in gaps(s.ecg_t, s.duration):  # simulated BLE drop-out: no ECG to find them in
        inner = inner[(inner < a - 3) | (inner > b + 3)]
    assert len(ev) > 20
    assert np.mean([np.min(np.abs(truth - x)) < 0.06 for x in ev]) > 0.98  # precision, R peaks within 60 ms
    assert np.mean([np.min(np.abs(ev - x)) < 0.06 for x in inner]) > 0.95  # sensitivity
    assert np.mean([x["kind"] == "ves" for x in res["details"]]) > 0.95
    assert not np.any(ev < 60) and not np.any(ev > s.duration - 60)  # strap on/off minutes ignored


def test_v5_sves_runs_af_and_late_ves():
    """Analysis v5 on a synthetic ECG: SVES without a full pause, an SVT run, an atrial
    fibrillation episode (no SVES inside, reported as an episode) and late, non-premature VES."""
    from openholter.analysis import ectopy_ecg
    from openholter.beats import classify_beats
    from openholter.simulator import SyntheticBody
    rng = np.random.default_rng(5)
    dur = 1200.0
    beats, sves, ves_late, run = [(0.5, "N")], [], [], []
    t = 0.5
    while t < dur + 5:
        rr = 1.0 * (1 + 0.04 * np.sin(2 * np.pi * 0.25 * t)) * (1 + rng.normal(0, 0.008))
        if 600 <= t < 780:  # atrial fibrillation: irregularly irregular, normal QRS, no P wave
            t += rng.uniform(0.5, 1.2)
            beats.append((t, "F"))
            continue
        k = len(beats)
        if 100 < t < 590 and k % 23 == 0:  # SVES: 30 % early, the next interval only a normal one (sinus reset)
            t += 0.7 * rr
            beats.append((t, "N"))
            sves.append(t)
            t += rr
            beats.append((t, "N"))
        elif abs(t - 400) < 0.6 and not run:  # SVT run of 6 beats at ~130/min
            for _ in range(6):
                t += 0.46
                beats.append((t, "N"))
                run.append(t)
            t += 1.0
            beats.append((t, "N"))
        elif 800 < t < 1130 and k % 31 == 0:  # late VES: not premature, wide and different
            t += 0.97 * rr
            beats.append((t, "V"))
            ves_late.append(t)
            t += 1.1 * rr
            beats.append((t, "N"))
        else:
            t += rr
            beats.append((t, "N"))
    body = SyntheticBody(seed=5, night=False)
    body.beats = beats
    fs = 130.0
    uv = body.ecg(0, int(dur * fs), fs).astype(float)
    tt = np.arange(len(uv)) / fs
    res = classify_beats(tt, uv, fs, dur, None)
    det = res["details"]
    st = np.array([d["t"] for d in det if d["kind"] == "sves"])
    vt = np.array([d["t"] for d in det if d["kind"] == "ves"])
    near = lambda a, x: len(a) > 0 and np.min(np.abs(a - x)) < 0.06
    sves_in = [x for x in sves if 61 < x < dur - 61]
    assert np.mean([near(st, x) for x in sves_in]) > 0.9  # v4 missed these: no pause > 105 %
    assert all(near(st, x) for x in run)
    assert any(r["beats"] == 6 and r["kind"] == "sves" and r["rate_bpm"] > 120 for r in res["runs"])
    assert len(res["runs"]) == 1
    af = res["af_episodes"]
    assert len(af) == 1 and af[0]["start"] < 620 and af[0]["end"] > 760
    assert not np.any((st > 600) & (st < 780))  # no SVES during AF
    late = [d for d in det if d["kind"] == "ves" and near(np.array(ves_late), d["t"])]
    assert len(late) >= 0.8 * len(ves_late) and not any(d["premature"] for d in late)
    truth = np.array(sves + run + ves_late)
    false = [d for d in det if not near(truth, d["t"])]
    assert len(false) <= 3, false
    ect = ectopy_ecg(tt, uv, fs, dur, None, None, 0)
    assert ect["af_episodes"] == af and ect["runs"] == res["runs"] and ect["af_seconds"] > 140
    assert ect["ves_morphology_only"] >= len(late)


def test_noise_filter_sets_noise_aside_keeps_real_ves():
    """Analysis v8: bursts of sharp spikes (electrode noise) produce false extra beats; the filter
    sets them aside (listed in noise_events) and keeps premature VES between clean beats."""
    from openholter.beats import classify_beats
    from openholter.simulator import SyntheticBody
    rng = np.random.default_rng(8)
    dur = 900.0
    beats, ves = [(0.5, "N")], []
    t = 0.5
    while t < dur + 5:
        rr = 0.95 * (1 + rng.normal(0, 0.01))
        if 90 < t < 840 and len(beats) % 40 == 0:  # VES: 30 % early, compensatory pause
            t += 0.7 * rr
            beats.append((t, "V"))
            ves.append(t)
            t += 1.3 * rr
        else:
            t += rr
        beats.append((t, "N"))
    body = SyntheticBody(seed=8, night=False)
    body.beats = beats
    fs = 130.0
    uv = body.ecg(0, int(dur * fs), fs).astype(float)
    amp = np.percentile(np.abs(uv - np.median(uv)), 99.5)
    for c in np.arange(120, 840, 37.0):  # 3 s bursts of random sharp spikes up to the QRS height
        i0 = int(c * fs)
        for j in rng.integers(i0, i0 + int(3 * fs), 40):
            uv[j] += rng.choice([-1, 1]) * rng.uniform(0.5, 1.1) * amp
    tt = np.arange(len(uv)) / fs
    on = classify_beats(tt, uv, fs, dur, None)
    off = classify_beats(tt, uv, fs, dur, None, noise_filter=False)
    near = lambda a, x: len(a) > 0 and np.min(np.abs(np.asarray(a) - x)) < 0.06
    false = lambda res: [d for d in res["details"] if not near(ves, d["t"])]
    assert len(false(off)) >= 10, len(false(off))  # the bursts do fool the classifier
    assert len(false(on)) <= len(false(off)) // 3, (len(false(on)), len(false(off)))
    assert on["noise_events"] and all(e["reason"] in ("noise", "lonely") for e in on["noise_events"])
    # VES clear of the bursts (a beat inside a burst is rightly in doubt) are all kept
    bursts = np.arange(120, 840, 37.0)
    clear = [x for x in ves if not np.any((x > bursts - 2.0) & (x < bursts + 5.0))]
    found = lambda res: np.mean([near([d["t"] for d in res["details"] if d["kind"] == "ves"], x) for x in clear])
    assert len(clear) >= 8 and found(on) >= found(off) >= 0.9, (len(clear), found(on), found(off))


def test_belt_view_and_hand_marks():
    """v8: the strap's own RR intervals confirm or contradict a premature beat; hand marks move
    detections in and out of the counts without touching the analysis file."""
    import json
    import tempfile
    from openholter.analysis import belt_view
    from openholter.marks import apply_marks, read_marks, set_mark, settle_suggestions
    rr_t = np.arange(0, 20, 0.8) + 0.8
    rr_ms = np.full(len(rr_t), 800.0)
    d = {"t": 10.0, "premature": True, "rr_ms": 480, "pause_ms": 1120}
    assert belt_view(rr_t, rr_ms, d) == "clean"  # steady 800 ms: the strap saw no premature beat
    rr2 = rr_ms.copy()
    k = int(np.searchsorted(rr_t, 10.0))
    rr2[k], rr2[k + 1] = 485, 1115
    assert belt_view(rr_t, rr2, d) == "confirms"
    assert belt_view(rr_t, rr_ms, {**d, "premature": False}) is None
    assert belt_view(rr_t[:3], rr_ms[:3], d) is None  # too little strap data: no verdict
    det = lambda t, kind="ves": {"t": t, "kind": kind, "premature": True, "posture": "supine"}
    result = {"posture": {"seconds": {"supine": 3600}},
              "ectopy": {"method": "ecg", "beats": 4000, "count": 3, "share": 3 / 4000, "ves": 2, "sves": 1,
                         "t0_wall": 1.8e9, "details": [det(100.0), det(200.0), det(300.0, "sves")],
                         "noise_events": [{**det(150.0), "reason": "noise"}],
                         "by_posture": {"supine": {"count": 3, "per_hour": 3.0, "share": 0.00075, "beats": 4000}}}}
    with tempfile.TemporaryDirectory() as tmp:
        sd = Path(tmp)
        set_mark(sd, 100.02, "noise")  # within 50 ms of the beat at 100.0
        set_mark(sd, 150.0, "sure")
        set_mark(sd, 300.0, "suggested")
        e = apply_marks(result, read_marks(sd))["ectopy"]
        assert [x["t"] for x in e["details"]] == [150.0, 200.0, 300.0]
        assert e["ves"] == 2 and e["count"] == 3 and e["manual"] == {"noise": 1, "sure": 1, "suggested": 1}
        assert [x["reason"] for x in e["set_aside"]] == ["manual"]
        assert result["ectopy"]["details"][0]["t"] == 100.0  # the analysis itself is unchanged
        settle_suggestions(sd, accept=True)
        e = apply_marks(result, read_marks(sd))["ectopy"]
        assert e["sves"] == 0 and e["count"] == 2 and e["by_posture"]["supine"]["count"] == 2
        assert e["by_posture"]["supine"]["per_hour"] == 2.0
        set_mark(sd, 100.0, None)
        assert [m["t"] for m in json.loads((sd / "marks.json").read_text())["marks"]] == [150.0, 300.0]


def test_frequent_atrial_beats_are_not_af():
    """An irregular rhythm with P waves (frequent atrial extra beats) is not reported as AF, and its
    SVES are kept. This is what v5 got wrong: it took such recordings for atrial fibrillation."""
    from openholter.beats import classify_beats
    from openholter.simulator import SyntheticBody
    rng = np.random.default_rng(8)
    dur = 900.0
    beats, sves = [(0.5, "N")], []
    t = 0.5
    while t < dur + 5:
        rr = 1.0 + rng.normal(0, 0.01)
        if len(beats) > 3 and rng.random() < 0.3 and beats[-1][0] not in sves:
            t += rr * rng.uniform(0.6, 0.75)
            sves.append(t)
        else:
            t += rr
        beats.append((t, "N"))
    body = SyntheticBody(seed=8, night=False)
    body.beats = beats
    fs = 130.0
    uv = body.ecg(0, int(dur * fs), fs).astype(float)
    res = classify_beats(np.arange(len(uv)) / fs, uv, fs, dur, None)
    assert res["af_episodes"] == []
    st = np.array([d["t"] for d in res["details"] if d["kind"] == "sves"])
    inner = [x for x in sves if 61 < x < dur - 61]
    assert np.mean([len(st) > 0 and np.min(np.abs(st - x)) < 0.06 for x in inner]) > 0.8


def test_long_stretch_without_beats_is_fast():
    """Strap off for 30 min: the detector must stay linear in time (found on real H10 data)."""
    import time
    from openholter.beats import detect_r_peaks
    from openholter.simulator import SyntheticBody
    fs = 130.0
    body = SyntheticBody(seed=1, night=False)
    body.beats = [(0.5 + i, "N") for i in range(125)] + [(1e4, "N")]
    rng = np.random.default_rng(1)
    x = np.r_[body.ecg(0, int(120 * fs), fs).astype(float), rng.normal(0, 4, int(1800 * fs))]
    t0 = time.perf_counter()
    r, _ = detect_r_peaks(np.arange(len(x)) / fs, x, fs)
    assert time.perf_counter() - t0 < 30
    assert 110 < len(r) < 130  # and nothing invented from the noise


def test_detector_recovers_from_movement_artefact():
    """Huge spikes while the strap is put on must not raise the threshold for good (found on real H10 data)."""
    from openholter.beats import detect_r_peaks
    from openholter.simulator import SyntheticBody
    fs = 130.0
    body = SyntheticBody(seed=2, night=False)
    body.beats = [(0.5 + i, "N") for i in range(320)] + [(1e4, "N")]
    x = body.ecg(0, int(300 * fs), fs).astype(float)
    for k in range(8):  # eight spikes about 20 x the QRS, half a second apart
        i = int((48 + k * 0.5) * fs)
        x[i:i + 6] += 25000 * (-1) ** k
    r, _ = detect_r_peaks(np.arange(len(x)) / fs, x, fs)
    after = r[r > 60 * fs] / fs
    assert 230 < len(after) < 245  # 240 beats after the artefact



def test_hrv_from_ecg_leaves_extra_beats_out():
    from openholter.analysis import heart_rate_variability_ecg, refine_peaks

    rng = np.random.default_rng(3)
    rr = 1000 + rng.normal(0, 25, 1800)  # ms, true RMSSD about 35 ms
    true_rmssd = float(np.sqrt(np.mean(np.diff(rr) ** 2)))
    r = np.concatenate([[1.0], 1.0 + np.cumsum(rr) / 1000])
    extra = []
    for k in range(40, len(r) - 2, 45):  # an extra beat 15 % early, then a full compensatory pause
        r[k] -= 0.15 * (r[k] - r[k - 1])
        extra.append(float(r[k]))
    hrv = heart_rate_variability_ecg(r, extra, [], None)
    assert hrv["source"] == "ecg" and hrv["extra_beats_removed"] > 0
    assert abs(hrv["rmssd_median"] - true_rmssd) < 3, (hrv["rmssd_median"], true_rmssd)
    # an irregular-rhythm episode is left out as well
    hrv_af = heart_rate_variability_ecg(r, extra, [{"start": 0.0, "end": 900.0}], None)
    assert hrv_af["rejected_share"] > hrv["rejected_share"] + 0.4

    # sub-sample timing: a sampled Gaussian peak is located to well within one sample
    fs = 130.0
    t = np.arange(0, 10, 1 / fs)
    peaks = np.array([2.0031, 4.5077, 7.2049])
    x = sum(1000 * np.exp(-((t - p) / 0.012) ** 2) for p in peaks)
    nearest = t[np.round(peaks * fs).astype(int)]
    got = refine_peaks(t, x, fs, nearest)
    assert np.max(np.abs(got - peaks)) < 0.0015



def test_recovery_window_values():
    from openholter.analysis import recovery_windows

    hrv = {"source": "ecg", "windows": [
        {"t": 0.0, "rmssd": 30.0, "hr": 60.0, "posture": "supine"},
        {"t": 300.0, "rmssd": None, "hr": None},
        {"t": 600.0, "rmssd": 12.0, "hr": 80.0}]}
    moving = np.zeros(900, dtype=bool)
    moving[600:700] = True  # a third of the last window in movement
    sec = {"moving": moving, "have": np.ones(900, dtype=bool)}
    resp = {"rows": [{"t": float(x), "rate": 12.0} for x in range(30, 300, 30)] + [{"t": 650.0, "rate": None}]}
    w = recovery_windows(hrv, sec, resp)["windows"]
    assert len(w) == 3
    assert abs(w[0]["ln_rmssd"] - np.log(30)) < 1e-3 and w[0]["moving"] == 0 and w[0]["breath"] == 12.0
    assert w[0]["posture"] == "supine"
    assert w[1]["ln_rmssd"] is None
    assert abs(w[2]["moving"] - 1 / 3) < 0.01 and "breath" not in w[2]


def test_import_recording_from_phone():
    import json
    import zipfile

    from openholter.storage import import_session, read_meta
    sid = "2026-12-10_182415"

    def pack(path, meta, extra=(), name=sid):
        with zipfile.ZipFile(path, "w") as z:
            z.writestr(f"{name}/", "")
            z.writestr(f"{name}/meta.json", json.dumps(meta))
            z.writestr(f"{name}/chunk-0000.rec.gz", gzip.compress(b""))
            z.writestr(f"{name}/phone.jsonl", "{}\n")
            for f in extra:
                z.writestr(f, "x")
        return path

    def refused(archive, root):
        """True when nothing was imported: the zip as a whole refused, or its one recording."""
        try:
            return all(r["status"] != "imported" for r in import_session(archive, root))
        except ValueError:
            return True

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        root = tmp / "data" / "sessions"
        root.mkdir(parents=True)
        good = {"id": sid, "state": "closed", "chunks": ["chunk-0000.rec.gz"]}
        for bad in ({**good, "state": "recording"}, {**good, "id": "other"}, {**good, "chunks": ["chunk-0001.rec.gz"]}):
            assert refused(pack(tmp / "bad.zip", bad), root)
        assert refused(pack(tmp / "bad.zip", good, name="../evil"), root)
        (tmp / "text.zip").write_text("no")
        assert refused(tmp / "text.zip", root)
        assert list(root.iterdir()) == []

        res = import_session(pack(tmp / "ok.zip", good, extra=("../evil", f"{sid}/../../evil", f"{sid}/cache/x.npz")), root)
        assert [(r["id"], r["status"]) for r in res] == [(sid, "imported")]
        d = root / sid
        assert read_meta(d) == good
        assert sorted(p.name for p in d.iterdir()) == ["chunk-0000.rec.gz", "meta.json", "phone.jsonl"]
        assert [p.name for p in (tmp / "data").iterdir()] == ["sessions"] and not (tmp / "evil").exists()
        assert [r["status"] for r in import_session(tmp / "ok.zip", root)] == ["exists"]  # never overwrites


def test_import_folders():
    """A renamed folder, one nested once more, and a folder of several: the id comes from meta.json,
    already imported ones are reported, and the user's own folder is left as it was."""
    import json
    import zipfile

    from openholter.storage import import_session, import_tree

    def rec(d, sid, state="closed", log="recorder.jsonl"):
        d.mkdir(parents=True)
        (d / "meta.json").write_text(json.dumps({"id": sid, "state": state, "chunks": ["chunk-0000.rec.gz"]}))
        (d / "chunk-0000.rec.gz").write_bytes(gzip.compress(b""))
        (d / log).write_text("{}\n")
        (d / "notes.txt").write_text("not ours")

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        root = tmp / "data" / "sessions"
        root.mkdir(parents=True)
        src = tmp / "sessions"
        rec(src / "2026-12-01_220000 2", "2026-12-01_220000")
        rec(src / "nested" / "2026-12-02_220000", "2026-12-02_220000", log="phone.jsonl")
        rec(src / "2026-12-03_220000", "2026-12-03_220000", state="recording")
        res = {r["id"]: r["status"] for r in import_tree(src, root)}
        assert res == {"2026-12-01_220000": "imported", "2026-12-02_220000": "imported", "2026-12-03_220000": "error"}
        assert sorted(p.name for p in (root / "2026-12-01_220000").iterdir()) == ["chunk-0000.rec.gz", "meta.json", "recorder.jsonl"]
        assert (src / "2026-12-01_220000 2" / "meta.json").exists()  # copied, not moved
        assert [r["status"] for r in import_tree(src / "nested", root)] == ["exists"]

        z = tmp / "two.zip"  # a zip of a folder of several, made by Finder
        with zipfile.ZipFile(z, "w") as f:
            for sid in ("2026-12-04_220000", "2026-12-05_220000"):
                f.writestr(f"sessions/{sid}/meta.json", json.dumps({"id": sid, "state": "closed", "chunks": []}))
                f.writestr(f"__MACOSX/sessions/{sid}/._meta.json", "x")
        assert sorted(r["id"] for r in import_session(z, root) if r["status"] == "imported") == ["2026-12-04_220000", "2026-12-05_220000"]
        assert sorted(p.name for p in root.parent.iterdir()) == ["sessions"]


def test_import_over_http():
    """POST /api/import: the zip as the body; a machine-readable reason when it is refused."""
    import asyncio
    import io
    import json
    import os
    import zipfile

    from openholter.collector import Collector
    from openholter.config import load_config
    from openholter.live import LiveHub
    from openholter.server import create_app

    sid = "2026-12-10_201500"

    def pack(meta):
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w") as z:
            z.writestr(f"{sid}/meta.json", json.dumps(meta))
            z.writestr(f"{sid}/chunk-0000.rec.gz", gzip.compress(b""))
        return buf.getvalue()

    class Analyzer:
        running, queue, asked = None, [], []
        def request(self, session_id):
            self.asked.append(session_id)

    async def post(app, body):
        out = {}
        parts = [body[i:i + 1000] for i in range(0, len(body), 1000)] or [b""]  # arrives in pieces

        async def receive():
            chunk = parts.pop(0)
            return {"type": "http.request", "body": chunk, "more_body": bool(parts)}

        async def send(m):
            if m["type"] == "http.response.start":
                out["status"] = m["status"]
            elif m["type"] == "http.response.body":
                out["body"] = out.get("body", b"") + m.get("body", b"")

        scope = {"type": "http", "method": "POST", "path": "/api/import", "raw_path": b"/api/import",
                 "query_string": b"", "headers": [(b"content-type", b"application/zip")],
                 "http_version": "1.1", "scheme": "http", "server": ("test", 80), "client": ("test", 1)}
        await app(scope, receive, send)
        return out["status"], json.loads(out["body"])

    with tempfile.TemporaryDirectory() as d:
        old = os.environ.get("OPENHOLTER_HOME")
        os.environ["OPENHOLTER_HOME"] = d
        async def run():
            cfg = load_config()
            analyzer = Analyzer()
            app = create_app(cfg, Collector(cfg, LiveHub()), LiveHub(), analyzer)
            good = {"id": sid, "state": "closed", "chunks": ["chunk-0000.rec.gz"]}
            assert await post(app, b"not a zip") == (400, {"error": "not_zip", "id": None, "detail": "not a zip file"})
            status, body = await post(app, pack({**good, "state": "recording"}))
            assert (status, [(r["status"], r["error"], r["id"]) for r in body["results"]]) == (200, [("error", "running", sid)])
            status, body = await post(app, pack(good))
            assert (status, [(r["status"], r["id"]) for r in body["results"]]) == (200, [("imported", sid)])
            assert analyzer.asked == [sid] and (cfg.sessions_dir / sid / "meta.json").exists()
            status, body = await post(app, pack(good))
            assert [r["status"] for r in body["results"]] == ["exists"] and analyzer.asked == [sid]
            assert sorted(p.name for p in cfg.sessions_dir.parent.iterdir() if p.name.startswith(".")) == []

        try:
            asyncio.run(run())
        finally:
            if old is None:
                os.environ.pop("OPENHOLTER_HOME")
            else:
                os.environ["OPENHOLTER_HOME"] = old


def test_builtin_posture_axes():
    import numpy as np
    from openholter import posture as P
    cal = P.default_calibration()
    u = np.array([[0.08, -0.04, 1.0], [0.01, 0.87, 0.49], [-0.16, -0.98, 0.06], [-0.07, 0.03, -1.0], [-0.95, 0.1, 0.2]])
    u = u / np.linalg.norm(u, axis=1, keepdims=True)
    cls, _ = cal.classify(u)  # a real user's calibration readings, and standing
    assert [P.POSTURES[c] for c in cls] == ["supine", "left", "right", "prone", "upright"]
    assert P.upside_down(u) is None  # one upright reading is not enough
    standing = np.tile([[-0.95, 0.1, 0.2]], (30, 1))
    assert P.upside_down(standing) is False
    flipped = u * np.array([-1, -1, 1])  # strap worn upside down: half a turn around z
    assert P.upside_down(standing * np.array([-1, -1, 1])) is True
    cls, _ = P.default_calibration(True).classify(flipped)
    assert [P.POSTURES[c] for c in cls] == ["supine", "left", "right", "prone", "upright"]
    roll, pitch = cal.angles(u[1])
    assert 50 < roll < 70 and abs(pitch) < 10  # the user's left side lay about 60° over


def test_new_calibration_replaces_old():
    import tempfile
    from pathlib import Path
    from openholter import posture as P
    with tempfile.TemporaryDirectory() as tmp:
        store = P.CalibrationStore(Path(tmp))
        refs = {"supine": [0, 0, 1], "left": [0, 1, 0]}
        first = store.create(refs, "live")
        import time; time.sleep(1.1)  # ids are per second
        second = store.create(refs, "live")
        assert [c.id for c in store.all()] == [second.id] and first.id != second.id


def test_recorder_section():
    from openholter.sessions import public_meta, recorder_of
    from openholter.storage import SessionWriter, read_meta
    assert recorder_of({"phone": {"reconnects": 2}}) == {"kind": "ios"}
    assert recorder_of({"recorder": "openholter-band 0.1"})["kind"] == "esp32"
    assert recorder_of({}) == {"kind": "desktop"}
    assert recorder_of({"recorder": {"kind": "ios", "hardware": "iPhone18,1"}})["hardware"] == "iPhone18,1"
    with tempfile.TemporaryDirectory() as tmp:
        w = SessionWriter(Path(tmp), {"name": "H10"}, {}, manual=True)
        assert public_meta(w.meta)["recorder"]["kind"] == "desktop" and w.meta["recorder"]["app_version"]
        w.flush()
        if w._chunk is not None:
            w._chunk.close()  # a crash releases the file too; Windows cannot delete an open one
        r = SessionWriter.resume(w.dir, read_meta(w.dir))
        ev = r.meta["events"][-1]
        assert ev["kind"] == "resumed" and ev["id"] and ev["wall_ns"]
        r.close("manual stop")


if __name__ == "__main__":
    for name, fn in list(globals().items()):
        if name.startswith("test_"):
            fn()
            print("ok", name)
