"""nst-style noise stress test of the OpenHolter v8 extra-beat noise filter on all of MIT-BIH.

Run from the repo root: .venv/bin/python docs/validation/noise_stress.py. Writes mitdb-noise-v8-results.json next to this file.
Reuses openholter.validation (readers, resampling, matching, run_record, summarize_results).
Noise is injected by patching validation.read_signal; the filter flag by patching
validation.classify_beats, so the analysis code itself is used unchanged.
"""
import functools
import json
import os
import sys
import time
from multiprocessing import Pool
from pathlib import Path

import numpy as np

sys.path.insert(0, os.getcwd())
from openholter import validation as V  # noqa: E402
from openholter import beats as B  # noqa: E402

CACHE = Path.home() / "Library/Caches/openholter-validation"
MITDB = CACHE / "mit-bih-arrhythmia-database-1.0.0"
NSTDB = CACHE / "mit-bih-noise-stress-test-database-1.0.0"
OUT = Path(__file__).resolve().parent / "mitdb-noise-v8-results.json"
SEED = 20261211
CONDITIONS = [("clean", None, None), ("em12", "em", 12.0), ("em6", "em", 6.0), ("em0", "em", 0.0), ("ma6", "ma", 6.0)]
TUNING = {"118", "119"}


def noisy_spans(duration):
    """NSTDB protocol: clean 0–5 min, then noise on 2 min / off 2 min alternating."""
    spans, a = [], 300.0
    while a < duration:
        spans.append((a, min(a + 120.0, duration)))
        a += 240.0
    return spans


def signal_amp(uv, fs, samp, codes):
    """nst/sigamp: mean peak-to-peak (±50 ms) of the first 300 normal QRS, 5 % trimmed each end."""
    idx = [s for s, c in zip(samp, codes) if c == "N"][:300]
    if len(idx) < 50:  # paced records: fall back to any beat
        idx = [s for s, c in zip(samp, codes) if c in V.AAMI][:300]
    w = int(round(0.05 * fs))
    pp = np.sort([np.ptp(uv[max(0, s - w):s + w + 1]) for s in idx])
    k = int(len(pp) * 0.05)
    return float(pp[k:len(pp) - k].mean())


def noise_rms(nz, fs):
    """nst/sigamp: first 300 one-second chunks, RMS about each chunk's mean, 5 % trimmed each end."""
    n = int(fs)
    ch = nz[: 300 * n].reshape(300, n)
    r = np.sort(np.sqrt(((ch - ch.mean(axis=1, keepdims=True)) ** 2).mean(axis=1)))
    return float(r[15:285].mean())


_noise_cache = {}


def load_noise(kind):
    if kind not in _noise_cache:
        h = V.read_header(NSTDB / f"{kind}.hea")
        _noise_cache[kind] = V._orig_read_signal(NSTDB, h)[0]  # channel 0 ("noise1"), µV
    return _noise_cache[kind]


def offset_for(rec, kind):
    rng = np.random.default_rng([SEED, int(rec), {"em": 1, "ma": 2}[kind]])
    return int(rng.integers(0, 650000))


def make_noisy(rec, kind, snr):
    def read_signal(db, h, lead=""):
        uv, sig = V._orig_read_signal(db, h, lead)
        if kind is None:
            return uv, sig
        fs = h["fs"]
        samp, codes, _ = V.read_atr(db / f"{rec}.atr")
        S = signal_amp(uv, fs, samp, codes) ** 2 / 8.0
        nz = np.roll(load_noise(kind), -offset_for(rec, kind))  # circular = nst rewinding the noise record
        nz = np.resize(nz, len(uv))
        N = noise_rms(nz, fs) ** 2
        a = np.sqrt(S / (N * 10 ** (snr / 10.0)))
        add = np.zeros_like(uv)
        for s0, s1 in noisy_spans(len(uv) / fs):
            i0, i1 = int(round(s0 * fs)), int(round(s1 * fs))
            seg = nz[i0:i1]
            add[i0:i1] = a * (seg - seg.mean())  # offset removes level step (nst's b)
        read_signal.info = {"S_uv2": S, "N_uv2": N, "gain": float(a), "offset": offset_for(rec, kind),
                            "achieved_snr_db": float(10 * np.log10(S / (N * a * a)))}
        return uv + add, sig
    return read_signal


def split_ves(rec, res, duration):
    """VES Se/+P inside noisy vs clean stretches, same matching as run_record."""
    h = V.read_header(MITDB / f"{rec}.hea")
    samp, codes, _ = V.read_atr(MITDB / f"{rec}.atr")
    at = samp / h["fs"]
    beat = np.array([c in V.AAMI for c in codes])
    bt = at[beat]
    bcls = np.array([V.AAMI[c] for c, b in zip(codes, beat) if b])
    win = (bt >= V.START_S) & (bt <= duration - V.END_S)
    ref_t, ref_c = bt[win], bcls[win]
    det = res["details"]
    et = np.array([d["t"] for d in det], dtype=float)
    ek = np.array([d["kind"] for d in det])
    ew = (et >= V.START_S) & (et <= duration - V.END_S)
    et, ek = et[ew], ek[ew]
    mm = V.match(ref_t, et)
    ev_true_v = np.zeros(len(et), bool)
    for i, j in enumerate(mm):
        if j >= 0 and ref_c[i] == "V":
            ev_true_v[j] = True
    spans = noisy_spans(duration)
    rn, en = V._excluded(ref_t, spans), V._excluded(et, spans)
    out = {}
    for name, rm, em in (("noisy", rn, en), ("clean", ~rn, ~en)):
        isv = (ref_c == "V") & rm
        tp = int(sum(1 for i in np.nonzero(isv)[0] if mm[i] >= 0 and ek[mm[i]] == "ves"))
        isves = (ek == "ves") & em
        out[name] = {"ref": int(isv.sum()), "tp": tp, "pred": int(isves.sum()), "tp_pred": int((isves & ev_true_v).sum())}
    return out


def task(args):
    rec, cond, kind, snr, filt = args
    V.read_signal = make_noisy(rec, kind, snr)
    captured = {}

    def cb(t, x, fs, duration, no_contact=None, **kw):
        r = B.classify_beats(t, x, fs, duration, no_contact, noise_filter=filt)
        captured["res"], captured["dur"] = r, duration
        return r
    V.classify_beats = cb
    row = V.run_record(MITDB, rec, "", V.PACED)
    row["split"] = split_ves(rec, captured["res"], captured["dur"])
    row["noise"] = getattr(V.read_signal, "info", None)
    row["noise_dropped"] = len(captured["res"].get("noise_events", []))
    return cond, filt, row


V._orig_read_signal = V.read_signal


def pct(a, b):
    return None if b == 0 else round(100.0 * a / b, 1)


def brief(rows):
    s = V.summarize_results(rows)
    return {"veb_se": s["veb"]["se"], "veb_ppv": s["veb"]["ppv"], "sveb_se": s["sveb"]["se"], "sveb_ppv": s["sveb"]["ppv"],
            "qrs_se": s["qrs"]["se"], "qrs_ppv": s["qrs"]["ppv"], "veb_ref": s["veb"]["ref"],
            "veb_tp": s["veb"]["found_as_ves"], "veb_pred": s["veb"]["pred"]}


def split_sum(rows):
    out = {}
    for part in ("noisy", "clean"):
        g = [r["split"][part] for r in rows if not r["paced"]]
        ref, tp, pred, tpp = (sum(x[k] for x in g) for k in ("ref", "tp", "pred", "tp_pred"))
        out[part] = {"ref": ref, "se": pct(tp, ref), "pred": pred, "ppv": pct(tpp, pred)}
    return out


def main():
    recs = (MITDB / "RECORDS").read_text().split()
    jobs = [(r, c, k, s, f) for c, k, s in CONDITIONS for r in recs for f in (False, True)]
    t0 = time.time()
    with Pool(max(1, (os.cpu_count() or 2) - 1)) as p:
        res = p.map(task, jobs, chunksize=1)
    elapsed = time.time() - t0
    rows = {}
    for cond, filt, row in res:
        rows.setdefault(cond, {}).setdefault("on" if filt else "off", []).append(row)
    summary = {}
    for cond in rows:
        summary[cond] = {}
        for f in ("off", "on"):
            rr = sorted(rows[cond][f], key=lambda r: r["record"])
            rows[cond][f] = rr
            ex = [r for r in rr if r["record"] not in TUNING]
            summary[cond][f] = {
                "all_with_118_119": brief(rr),
                "all": brief(ex),
                "ds1": brief([r for r in ex if r["record"] in V.DS1]),
                "ds2": brief([r for r in ex if r["record"] in V.DS2]),
                "split_all": split_sum(ex),
                "noise_dropped": sum(r["noise_dropped"] for r in ex)}
    # per-record real VES lost by the filter (excluding 118/119, paced)
    lost = {}
    for cond in rows:
        off = {r["record"]: r for r in rows[cond]["off"]}
        on = {r["record"]: r for r in rows[cond]["on"]}
        l = []
        for rec in off:
            if rec in TUNING or off[rec]["paced"]:
                continue
            a, b = off[rec]["confusion"]["V"]["ves"], on[rec]["confusion"]["V"]["ves"]
            fa = sum(off[rec]["confusion"][k]["ves"] for k in V.CLASSES if k != "V") + off[rec]["unmatched_events"]["ves"]
            fb = sum(on[rec]["confusion"][k]["ves"] for k in V.CLASSES if k != "V") + on[rec]["unmatched_events"]["ves"]
            l.append({"record": rec, "ref_V": sum(off[rec]["confusion"]["V"].values()), "tp_off": a, "tp_on": b,
                      "lost": a - b, "fp_off": fa, "fp_on": fb})
        lost[cond] = sorted(l, key=lambda x: -x["lost"])
    OUT.write_text(json.dumps({"seed": SEED, "elapsed_s": round(elapsed, 1), "summary": summary,
                               "ves_lost_by_record": lost, "rows": rows}, indent=1))
    print(f"elapsed {elapsed:.1f} s")
    for cond in summary:
        for part in ("all", "ds1", "ds2"):
            for f in ("off", "on"):
                b = summary[cond][f][part]
                print(f"{cond:6s} {part:3s} {f:3s} VES {b['veb_se']}/{b['veb_ppv']}  SVES {b['sveb_se']}/{b['sveb_ppv']}  "
                      f"QRS {b['qrs_se']}/{b['qrs_ppv']}  (Vtp {b['veb_tp']} pred {b['veb_pred']})")
        for f in ("off", "on"):
            print(f"{cond:6s} split {f}: {summary[cond][f]['split_all']}  dropped {summary[cond][f]['noise_dropped']}")
        print(f"{cond} top lost: {lost[cond][:4]}")
    for f in ("off", "on"):
        print("clean incl 118/119", f, summary["clean"][f]["all_with_118_119"])


if __name__ == "__main__":
    main()
