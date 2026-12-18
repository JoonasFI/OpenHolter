"use strict";
/* OpenHolter frontend. No dependencies, no external requests. */

// ------------------------------------------------------------------ utilities

const $ = (sel, el = document) => el.querySelector(sel);
const css = (name) => getComputedStyle(document.documentElement).getPropertyValue(name).trim();
const isEyesaver = () => document.documentElement.classList.contains("eyesaver");
const tint = (name, a) => `rgba(${css(name)}, ${a})`; // an "r, g, b" theme variable at alpha a

// Colour theme: "auto" (default, follows the OS), "dark" or "light". index.html sets data-theme
// on <html> before the first paint; this keeps it up to date and redraws the canvases.
const Theme = {
  KEY: "openholter.theme",
  mq: window.matchMedia ? window.matchMedia("(prefers-color-scheme: light)") : null,
  pref() {
    try { const v = localStorage.getItem(this.KEY); return v === "dark" || v === "light" ? v : "auto"; } catch { return "auto"; }
  },
  resolved() { const p = this.pref(); return p !== "auto" ? p : this.mq && this.mq.matches ? "light" : "dark"; },
  apply() {
    const th = this.resolved(), root = document.documentElement, changed = root.dataset.theme !== th;
    root.dataset.theme = th;
    const meta = document.querySelector('meta[name="theme-color"]');
    if (meta) meta.content = th === "light" ? "#f3f5f9" : "#070b12";
    if (!changed) return;
    // canvases read their colours from CSS variables when drawn: redraw them all
    window.dispatchEvent(new Event("resize"));
    if (typeof current !== "undefined" && current && current.onTheme) current.onTheme();
  },
  set(p) {
    try { localStorage.setItem(this.KEY, p); } catch { /* private mode: not remembered */ }
    this.apply();
  },
  init() {
    this.apply();
    if (this.mq) {
      const onOs = () => { if (this.pref() === "auto") this.apply(); };
      if (this.mq.addEventListener) this.mq.addEventListener("change", onOs); else if (this.mq.addListener) this.mq.addListener(onOs);
    }
    window.addEventListener("storage", (e) => { if (e.key === this.KEY) this.apply(); }); // changed in another tab
  },
};

// Eye-friendly colours: warm, dimmed tones for long reading, in the whole app. Set in Settings and
// from the button in ECG review; index.html applies it before the first paint.
const Eyesaver = {
  KEY: "openholter.eyesaver",
  get() { try { return localStorage.getItem(this.KEY) === "1"; } catch { return false; } },
  apply(on) {
    const root = document.documentElement;
    if (root.classList.contains("eyesaver") === on) return;
    root.classList.toggle("eyesaver", on);
    window.dispatchEvent(new Event("resize")); // canvases read their colours from CSS variables when drawn
    if (typeof current !== "undefined" && current && current.onTheme) current.onTheme();
  },
  set(on) {
    try { localStorage.setItem(this.KEY, on ? "1" : "0"); } catch { /* private mode: not remembered */ }
    this.apply(on);
  },
  init() {
    this.apply(this.get());
    window.addEventListener("storage", (e) => { if (e.key === this.KEY) this.apply(this.get()); }); // changed in another tab
  },
};

// Tile style ("frost", "full", "subtle") and background ("dusk", "lake", "flat", "own"), chosen in
// Settings and kept per browser. index.html sets both on <html> before the first paint. The
// background is drawn from the theme's own colours, so it is redrawn when the theme changes.
const Look = {
  TILES: ["frost", "full", "subtle"],
  BGS: ["dusk", "lake", "flat", "own"],
  OWN: "openholter.bg-own", // the user's photo, blurred and small; never leaves this browser
  get(k) { return document.documentElement.dataset[k]; },
  set(k, v) {
    try { localStorage.setItem("openholter." + k, v); } catch { /* private mode: not remembered */ }
    document.documentElement.dataset[k] = v; // the observer below redraws the background
  },
  own() { try { return localStorage.getItem(this.OWN) || ""; } catch { return ""; } },
  // blur and shrink a photo before keeping it, so the background stays calm and small
  setOwn(file) {
    return new Promise((resolve) => {
      const rd = new FileReader();
      rd.onload = () => {
        const im = new Image();
        im.onload = () => {
          const k = Math.min(1, 640 / Math.max(im.width, im.height)), cv = document.createElement("canvas");
          cv.width = Math.round(im.width * k); cv.height = Math.round(im.height * k);
          const x = cv.getContext("2d"); x.filter = "blur(24px)";
          x.drawImage(im, -40, -40, cv.width + 80, cv.height + 80);
          try { localStorage.setItem(this.OWN, cv.toDataURL("image/jpeg", 0.85)); } catch { resolve(false); return; }
          this.set("bg", "own"); this.scene(); resolve(true);
        };
        im.onerror = () => resolve(false);
        im.src = rd.result;
      };
      rd.readAsDataURL(file);
    });
  },
  svg(c, light, mode) {
    const o = light ? 0.32 : 0.55, bg = c("bg");
    const noise = '<filter id="n"><feTurbulence type="fractalNoise" baseFrequency=".9" numOctaves="2" stitchTiles="stitch"/><feColorMatrix values="0 0 0 0 .5 0 0 0 0 .5 0 0 0 0 .5 0 0 0 .03 0"/></filter>';
    let body;
    if (mode === "lake") { // soft horizontal bands of colour, no horizon and no shapes
      body = `<defs><filter id="g" x="-30%" y="-60%" width="160%" height="220%"><feGaussianBlur stdDeviation="40 70"/></filter>${noise}</defs><rect width="1000" height="1000" fill="${bg}"/><g filter="url(#g)">`;
      for (const [y, h, k, a] of [[300, 220, "hrv", 0.42], [520, 90, "posture-hi", 0.75], [600, 70, "text", 0.07], [650, 200, "heart", 0.40], [840, 120, "hrv", 0.22]])
        body += `<rect x="-200" y="${y}" width="1400" height="${h}" fill="${c(k)}" opacity="${(a * o / 0.55).toFixed(3)}"/>`;
      body += "</g>";
    } else { // dusk: two large fields of colour and a slanting light
      body = `<defs><filter id="g" x="-50%" y="-50%" width="200%" height="200%"><feGaussianBlur stdDeviation="160"/></filter><linearGradient id="l" x1="0" y1="1" x2="1" y2="0"><stop offset=".35" stop-color="${c("text")}" stop-opacity="0"/><stop offset=".5" stop-color="${c("text")}" stop-opacity="${light ? 0.10 : 0.05}"/><stop offset=".65" stop-color="${c("text")}" stop-opacity="0"/></linearGradient>${noise}</defs><rect width="1000" height="1000" fill="${bg}"/>`
        + `<ellipse cx="80" cy="60" rx="620" ry="440" fill="${c("heart")}" opacity="${o}" filter="url(#g)"/><ellipse cx="980" cy="980" rx="640" ry="460" fill="${c("hrv")}" opacity="${o * 0.9}" filter="url(#g)"/><ellipse cx="960" cy="200" rx="300" ry="240" fill="${c("breath")}" opacity="${o * 0.45}" filter="url(#g)"/><rect width="1000" height="1000" fill="url(#l)"/>`;
    }
    return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1000 1000" preserveAspectRatio="xMidYMid slice">${body}<rect width="1000" height="1000" filter="url(#n)"/></svg>`;
  },
  scene() {
    const root = document.documentElement, light = root.dataset.theme === "light", mode = root.dataset.bg;
    const key = [mode, root.dataset.theme, root.className].join("|");
    if (key === this.drawn) return;
    this.drawn = key;
    if (mode === "flat") { root.style.removeProperty("--scene"); return; }
    const bg = css("--bg");
    if (mode === "own") {
      const img = this.own();
      if (img) {
        const veil = `color-mix(in srgb, ${bg} ${light ? 50 : 58}%, transparent)`;
        root.style.setProperty("--scene", `linear-gradient(${veil}, ${veil}), url(${img})`);
        return;
      }
    }
    root.style.setProperty("--scene", `url("data:image/svg+xml,${encodeURIComponent(this.svg((k) => css("--" + k), light, mode))}")`);
  },
  init() {
    const root = document.documentElement;
    if (!this.TILES.includes(root.dataset.tiles)) root.dataset.tiles = "frost";
    if (!this.BGS.includes(root.dataset.bg)) root.dataset.bg = "dusk";
    this.scene();
    new MutationObserver(() => this.scene()).observe(root, { attributes: true, attributeFilter: ["class", "data-theme", "data-bg"] });
  },
};

// Lucide icons (ISC, see LICENSE-lucide.txt), as in design/icons
const ICONS = {
  scan: '<path d="M3 7V5a2 2 0 0 1 2-2h2"/><path d="M17 3h2a2 2 0 0 1 2 2v2"/><path d="M21 17v2a2 2 0 0 1-2 2h-2"/><path d="M7 21H5a2 2 0 0 1-2-2v-2"/><circle cx="12" cy="12" r="3"/><path d="m16 16-1.9-1.9"/>',
  heart: '<path d="M2 9.5a5.5 5.5 0 0 1 9.591-3.676.56.56 0 0 0 .818 0A5.49 5.49 0 0 1 22 9.5c0 2.29-1.5 4-3 5.5l-5.492 5.313a2 2 0 0 1-3 .019L5 15c-1.5-1.5-3-3.2-3-5.5"/>',
  hrv: '<path d="M2 13a2 2 0 0 0 2-2V7a2 2 0 0 1 4 0v13a2 2 0 0 0 4 0V4a2 2 0 0 1 4 0v13a2 2 0 0 0 4 0v-4a2 2 0 0 1 2-2"/>',
  breath: '<path d="M12.8 19.6A2 2 0 1 0 14 16H2"/><path d="M17.5 8a2.5 2.5 0 1 1 2 4H2"/><path d="M9.8 4.4A2 2 0 1 1 11 8H2"/>',
  posture: '<circle cx="12" cy="5" r="1"/><path d="m9 20 3-6 3 6"/><path d="m6 8 6 2 6-2"/><path d="M12 10v4"/>',
  time: '<circle cx="12" cy="12" r="10"/><path d="M12 6v6l4 2"/>',
  signal: '<path d="M2 20h.01"/><path d="M7 20v-4"/><path d="M12 20v-8"/><path d="M17 20V8"/><path d="M22 4v16"/>',
  sym: '<path d="M4 22V4a1 1 0 0 1 .4-.8A6 6 0 0 1 8 2c3 0 5 2 7.333 2q2 0 3.067-.8A1 1 0 0 1 20 4v10a1 1 0 0 1-.4.8A6 6 0 0 1 16 16c-3 0-5-2-8-2a6 6 0 0 0-4 1.528"/>',
  download: '<path d="M12 15V3"/><path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4"/><path d="m7 10 5 5 5-5"/>',
  pdf: '<path d="M6 22a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h8a2.4 2.4 0 0 1 1.704.706l3.588 3.588A2.4 2.4 0 0 1 20 8v12a2 2 0 0 1-2 2z"/><path d="M14 2v5a1 1 0 0 0 1 1h5"/><path d="M12 18v-6"/><path d="m9 15 3 3 3-3"/>',
  heartPulse: '<path d="M2 9.5a5.5 5.5 0 0 1 9.591-3.676.56.56 0 0 0 .818 0A5.49 5.49 0 0 1 22 9.5c0 2.29-1.5 4-3 5.5l-5.492 5.313a2 2 0 0 1-3 .019L5 15c-1.5-1.5-3-3.2-3-5.5"/><path d="M3.22 13H9.5l.5-1 2 4.5 2-7 1.5 3.5h5.27"/>',
  database: '<ellipse cx="12" cy="5" rx="9" ry="3"/><path d="M3 5V19A9 3 0 0 0 21 19V5"/><path d="M3 12A9 3 0 0 0 21 12"/>',
  hash: '<line x1="4" x2="20" y1="9" y2="9"/><line x1="4" x2="20" y1="15" y2="15"/><line x1="10" x2="8" y1="3" y2="21"/><line x1="16" x2="14" y1="3" y2="21"/>',
  record: '<circle cx="12" cy="12" r="10"/><circle cx="12" cy="12" r="1"/>',
  gap: '<path d="m19 5 3-3"/><path d="m2 22 3-3"/><path d="M6.3 20.3a2.4 2.4 0 0 0 3.4 0L12 18l-6-6-2.3 2.3a2.4 2.4 0 0 0 0 3.4Z"/><path d="M7.5 13.5 10 11"/><path d="M10.5 16.5 13 14"/><path d="m12 6 6 6 2.3-2.3a2.4 2.4 0 0 0 0-3.4l-2.6-2.6a2.4 2.4 0 0 0-3.4 0Z"/>',
  layers: '<path d="M12.83 2.18a2 2 0 0 0-1.66 0L2.6 6.08a1 1 0 0 0 0 1.83l8.58 3.91a2 2 0 0 0 1.66 0l8.58-3.9a1 1 0 0 0 0-1.83z"/><path d="M2 12a1 1 0 0 0 .58.91l8.6 3.91a2 2 0 0 0 1.65 0l8.58-3.9A1 1 0 0 0 22 12"/><path d="M2 17a1 1 0 0 0 .58.91l8.6 3.91a2 2 0 0 0 1.65 0l8.58-3.9A1 1 0 0 0 22 17"/>',
  shuffle: '<path d="m18 14 4 4-4 4"/><path d="m18 2 4 4-4 4"/><path d="M2 18h1.973a4 4 0 0 0 3.3-1.7l5.454-7.6a4 4 0 0 1 3.3-1.7H22"/><path d="M2 6h1.972a4 4 0 0 1 3.6 2.2"/><path d="M22 18h-6.041a4 4 0 0 1-3.3-1.8l-.359-.45"/>',
  hourglass: '<path d="M5 22h14"/><path d="M5 2h14"/><path d="M17 22v-4.172a2 2 0 0 0-.586-1.414L12 12l-4.414 4.414A2 2 0 0 0 7 17.828V22"/><path d="M7 2v4.172a2 2 0 0 0 .586 1.414L12 12l4.414-4.414A2 2 0 0 0 17 6.172V2"/>',
  // OpenHolter's own beat mark: drawn on a wider box, so its own viewBox and stroke
  beat: { vb: "10 22 80 56", sw: 6, d: '<path d="M14 54h16.8l6-6 6 6h4.8l4.8-28 6 48 4.8-20h8.4l4.8-5 4.8 5H86"/>' },
  trash: '<path d="M10 11v6"/><path d="M14 11v6"/><path d="M19 6v14a2 2 0 0 1-2 2H7a2 2 0 0 1-2-2V6"/><path d="M3 6h18"/><path d="M8 6V4a2 2 0 0 1 2-2h4a2 2 0 0 1 2 2v2"/>',
};
// icon("heart"); icon("dot:--ves") is a colour dot in an icon-sized box (beat classes)
const icon = (name) => {
  if (name.startsWith("dot:")) return `<span class="ic ic-dot" aria-hidden="true"><i style="background:var(${name.slice(4)})"></i></span>`;
  const g = ICONS[name] || "";
  return typeof g === "string" ? `<svg class="ic" viewBox="0 0 24 24" aria-hidden="true">${g}</svg>`
    : `<svg class="ic" viewBox="${g.vb}" style="stroke-width:${g.sw}" aria-hidden="true">${g.d}</svg>`;
};

// A short beep for each R peak on the Live ECG, as it is drawn. Off by default, remembered per
// browser. Browsers allow sound only after a tap or click on the page, so a page reloaded with
// the beep on stays silent until the first one.
const Beep = {
  KEY: "openholter.beep",
  ctx: null,
  on() { try { return localStorage.getItem(this.KEY) === "1"; } catch { return false; } },
  set(on) {
    try { localStorage.setItem(this.KEY, on ? "1" : "0"); } catch { /* private mode: not remembered */ }
    if (on) this.unlock();
  },
  unlock() {
    try {
      if (!this.ctx) this.ctx = new (window.AudioContext || window.webkitAudioContext)();
      if (this.ctx.state === "suspended") this.ctx.resume();
    } catch { this.ctx = null; }
  },
  play() {
    if (!this.on() || document.hidden) return;
    const c = this.ctx; if (!c || c.state !== "running") return;
    const o = c.createOscillator(), g = c.createGain(), t0 = c.currentTime;
    o.type = "sine"; o.frequency.value = 880;
    g.gain.setValueAtTime(0.0001, t0);
    g.gain.exponentialRampToValueAtTime(0.18, t0 + 0.005);
    g.gain.exponentialRampToValueAtTime(0.0001, t0 + 0.07);
    o.connect(g).connect(c.destination);
    o.start(t0); o.stop(t0 + 0.08);
  },
};
// the first tap or click anywhere lets a remembered beep sound
for (const ev of ["pointerdown", "keydown"]) document.addEventListener(ev, () => { if (Beep.on()) Beep.unlock(); }, { capture: true });
const clamp = (x, a, b) => Math.max(a, Math.min(b, x));
const esc = (s) => String(s ?? "").replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));

async function api(path, opts = {}) {
  const r = await fetch(path, { ...opts, headers: { Accept: "application/json", "X-Lang": LANG, ...(opts.headers || {}) } });
  if (!r.ok) throw new Error(`${r.status} ${path}`);
  return r.json();
}

// ECG playback in the recording view
const PLAY_SPEEDS = [1, 2, 5, 10, 30];
const PLAY_MAX_SPAN = 60; // seconds; longer windows are min/max envelopes
const SLOW_S = 1; // "slow at findings": seconds before and after a finding played at 1×
const SLOW_RAMP_S = 1; // ...and the slow-down / speed-up takes about this long at full speed
const PLAY_SVG = `<svg viewBox="0 0 16 16" aria-hidden="true"><path d="M4.5 2.8v10.4a.6.6 0 0 0 .9.5l8.3-5.2a.6.6 0 0 0 0-1L5.4 2.3a.6.6 0 0 0-.9.5z" fill="currentColor"/></svg>`;
const PAUSE_SVG = `<svg viewBox="0 0 16 16" aria-hidden="true"><rect x="3.5" y="2.5" width="3.2" height="11" rx="1" fill="currentColor"/><rect x="9.3" y="2.5" width="3.2" height="11" rx="1" fill="currentColor"/></svg>`;

function setupCanvas(canvas) {
  const dpr = window.devicePixelRatio || 1;
  const w = canvas.clientWidth, h = canvas.clientHeight;
  if (canvas.width !== Math.round(w * dpr) || canvas.height !== Math.round(h * dpr)) {
    canvas.width = Math.round(w * dpr);
    canvas.height = Math.round(h * dpr);
  }
  const ctx = canvas.getContext("2d");
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  return { ctx, w, h };
}

const fmt = {
  clock(ms) { return new Date(ms).toLocaleTimeString(LOCALE, { hour: "2-digit", minute: "2-digit" }); },
  clockSec(ms) { return new Date(ms).toLocaleTimeString(LOCALE, { hour: "2-digit", minute: "2-digit", second: "2-digit" }); },
  dur(s) {
    if (s == null) return "–";
    const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60);
    if (s < 60) return `${Math.round(s)} s`;
    return h ? `${h} h ${String(m).padStart(2, "0")} min` : `${m} min`;
  },
  hms(s) {
    s = Math.max(0, Math.floor(s));
    const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), sec = s % 60;
    return `${h}:${String(m).padStart(2, "0")}:${String(sec).padStart(2, "0")}`;
  },
  pct(x, d = 0) { return x == null ? "–" : dec(x * 100, d); },
  int(x) { return x == null ? "–" : Math.round(x).toLocaleString(LOCALE); },
  // "23.19 – 06.55", with weekdays when the recording crosses midnight: "ke 23.19 – to 06.55"
  range(t0, t1, open = false) {
    const a = new Date(t0), b = new Date(t1);
    if (open) return `${fmt.clock(t0)} – ${t("nyt")}`;
    if (a.toDateString() === b.toDateString()) return `${fmt.clock(t0)} – ${fmt.clock(t1)}`;
    const wd = (d) => d.toLocaleDateString(LOCALE, { weekday: "short" });
    return `${wd(a)} ${fmt.clock(t0)} – ${wd(b)} ${fmt.clock(t1)}`;
  },
  bytes(b) { return b > 1e6 ? `${dec(b / 1e6, 1)} ${t("Mt")}` : `${Math.round(b / 1e3)} ${t("kt")}`; },
  dayTitle(ms) {
    const d = new Date(ms);
    return {
      wd: d.toLocaleDateString(LOCALE, { weekday: "long" }),
      date: d.toLocaleDateString(LOCALE, { day: "numeric", month: "numeric", year: "numeric" }),
      short: d.toLocaleDateString(LOCALE, { weekday: "short", day: "numeric", month: "numeric" }),
    };
  },
};

const QUALITY = {
  good: { label: t("Hyvä"), hint: t("Elektrodikontakti kunnossa.") },
  fair: { label: t("Kohtalainen"), hint: t("Signaalissa kohinaa. Tarkista vyön kireys.") },
  poor: { label: t("Heikko"), hint: t("Paljon häiriöitä. Kostuta elektrodit ja kiristä vyötä.") },
  none: { label: t("Ei kontaktia"), hint: t("Vyö ei ole iholla tai elektrodit ovat kuivat.") },
};

const STATE_TEXT = {
  starting: t("Käynnistyy"), scanning: t("Etsitään vyötä"), connecting: t("Yhdistetään"),
  streaming: t("Yhdistetty"), error: t("Virhe"), off: t("Vyön haku pois"),
};

// Strap search on or off (Settings and the Live view's button). Off ends a running recording, so ask first.
async function setFindStrap(on) {
  if (!on && Live.status && Live.status.recording) {
    const ok = await confirmDialog({ title: t("Lopetetaanko tallennus?"), body: t("Kun vyön haku on pois päältä, kone päästää vyön irti ja tallennus päättyy."),
      confirm: t("Lopeta tallennus"), danger: true });
    if (!ok) return false;
  }
  const r = await fetch("/api/settings", { method: "PUT", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ find_strap: on }) });
  return r.ok;
}

// ------------------------------------------------------------------ live connection (global)

// The measured sample rate, and the display filter, which a phone leaves out for room.
function fsMeta(fs) {
  return `${fs} Hz<span class="fs-filt"> · ${t("näyttösuodatin {0} Hz", dec(0.4, 1))}</span>`;
}

const Live = {
  ws: null, status: null, listeners: new Set(), retry: 500,
  connect() {
    const proto = location.protocol === "https:" ? "wss" : "ws";
    const ws = new WebSocket(`${proto}://${location.host}/ws/live`);
    this.ws = ws;
    ws.onmessage = (ev) => {
      const msg = JSON.parse(ev.data);
      if (msg.type === "status") { this.status = msg; renderStatus(msg); }
      this.remember(msg);
      for (const fn of this.listeners) fn(msg);
    };
    ws.onopen = () => { this.retry = 500; };
    ws.onclose = () => {
      renderStatus(null);
      setTimeout(() => this.connect(), this.retry);
      this.retry = Math.min(this.retry * 2, 8000);
    };
  },
  on(fn) { this.listeners.add(fn); return () => this.listeners.delete(fn); },
  // Keep the last seconds regardless of the page, so returning to Live shows a full trace at once.
  recent: { fs: 130, ecg: [], rr: [], acc: null, posture: null, hr: null, quality: "none" },
  remember(m) {
    const r = this.recent;
    if (m.type === "backlog") Object.assign(r, { fs: m.fs || 130, ecg: m.ecg || [], rr: m.rr || [], acc: m.acc, posture: m.posture, angles: m.angles, hr: m.hr, quality: m.quality || "none" });
    else if (m.type === "ecg") {
      if (r.hr && r.hr.contact === false) return; // not worn: keep nothing
      r.fs = m.fs; r.ecg.push(...m.v);
      if (r.ecg.length > r.fs * 10) r.ecg.splice(0, r.ecg.length - Math.round(r.fs * 10));
      if (m.quality) r.quality = m.quality;
    } else if (m.type === "hr") {
      r.hr = { bpm: m.bpm, contact: m.contact };
      if (m.contact === false) { r.ecg = []; r.rr = []; } else r.rr.push(...(m.rr || []));
      const cut = Date.now() / 1000 - 95; while (r.rr.length && r.rr[0][0] < cut) r.rr.shift();
    } else if (m.type === "acc") { r.acc = m.g; r.posture = m.posture; r.angles = m.angles; }
    else if (m.type === "status" && m.state !== "streaming") {
      r.ecg = []; r.quality = "none";
      if (m.state === "off") Object.assign(r, { rr: [], acc: null, posture: null, angles: null, hr: null }); // nothing stale on return
    }
  },
  snapshot() { return { type: "backlog", ...this.recent, ecg: this.recent.ecg.slice(), rr: this.recent.rr.slice() }; },
};

function batteryIcon(p) {
  const w = clamp(Math.round((p / 100) * 14), 1, 14);
  const col = p < 20 ? css("--poor") : "currentColor";
  return `<svg width="22" height="12" viewBox="0 0 22 12" fill="none"><rect x=".75" y=".75" width="18" height="10.5" rx="2.5" stroke="currentColor" stroke-width="1.2" opacity=".6"/><rect x="2.5" y="2.5" width="${w}" height="7" rx="1.2" fill="${col}"/><rect x="19.8" y="4" width="1.6" height="4" rx=".8" fill="currentColor" opacity=".6"/></svg>`;
}

// Collector errors in plain language (raw text stays in the tooltip)
function explainError(detail) {
  const d = detail || "";
  if (/turned off|not authorized|unauthori/i.test(d)) return t("Bluetooth ei käytössä: tarkista Bluetooth-lupa");
  if (/PMD service/i.test(d)) return t("Vyö ei tue EKG-striimausta (päivitä firmware)");
  if (/ECG start failed/i.test(d)) return t("EKG:n käynnistys epäonnistui");
  return t("Virhe");
}

function renderStatus(s) {
  const el = $("#status");
  if (!s) { el.innerHTML = `<span class="pill err"><span class="dot"></span>${t("Ei yhteyttä palvelimeen")}</span>`; return; }
  const cls = s.state === "streaming" ? "ok" : s.state === "error" ? "err" : s.state === "off" ? "off" : "wait";
  const parts = [];
  if (s.simulated) parts.push(`<span class="pill sim">${t("Simulaattori")}</span>`);
  if (s.recording) {
    const el = (Date.now() - s.session_started_wall_ns / 1e6) / 1000;
    parts.push(`<span class="pill rec"><span class="dot"></span>${t("Tallentaa")} <span class="num" data-rec-clock>${fmt.hms(el)}</span></span>`);
  }
  // the battery only when it needs attention (under 20 %); Settings shows it always
  const bat = s.device && s.device.battery != null && s.device.battery < 20 && s.state === "streaming"
    ? `<span class="battery">${batteryIcon(s.device.battery)}<span class="num">${s.device.battery} %</span></span>` : "";
  const name = s.state === "streaming" && s.device && s.device.name ? s.device.name.replace("Polar ", "")
    : s.state === "error" ? explainError(s.detail) : (STATE_TEXT[s.state] || s.state);
  parts.push(`<span class="pill ${cls}" title="${esc(s.detail || "")}"><span class="dot"></span>${esc(name)}${bat ? " · " + bat : ""}</span>`);
  el.innerHTML = parts.join("");
}

setInterval(() => {
  const s = Live.status;
  if (s && s.recording) document.querySelectorAll("[data-rec-clock]").forEach((c) => (c.textContent = fmt.hms((Date.now() - s.session_started_wall_ns / 1e6) / 1000)));
}, 1000);

// ------------------------------------------------------------------ ECG paper

function drawPaper(ctx, w, h, pxPerSec, pxPerMv, x0 = 0, y0 = h / 2) {
  const minor = css("--grid-minor"), major = css("--grid-major");
  const sx = pxPerSec * 0.04, sy = pxPerMv * 0.1;
  ctx.lineWidth = 1;
  for (const [step, color, every] of [[sx, minor, 1], [sx * 5, major, 5]]) {
    if (step < 3) continue;
    ctx.strokeStyle = color;
    ctx.beginPath();
    const start = ((x0 % step) + step) % step;
    for (let x = start; x <= w; x += step) { ctx.moveTo(Math.round(x) + 0.5, 0); ctx.lineTo(Math.round(x) + 0.5, h); }
    ctx.stroke();
  }
  for (const [step, color] of [[sy, minor], [sy * 5, major]]) {
    if (step < 3) continue;
    ctx.strokeStyle = color;
    ctx.beginPath();
    for (let y = y0 % step; y <= h; y += step) { ctx.moveTo(0, Math.round(y) + 0.5); ctx.lineTo(w, Math.round(y) + 0.5); }
    ctx.stroke();
  }
  // the grid fades in over the top and bottom 32 px instead of starting at a hard edge. Only the grid:
  // it is drawn first on a cleared canvas, so erasing here touches nothing else, and the trace
  // (drawn after) keeps the tips of tall R waves at full strength.
  const f = Math.min(32, h / 4);
  ctx.save();
  ctx.globalCompositeOperation = "destination-out";
  for (const [a, b] of [[0, f], [h, h - f]]) {
    const g = ctx.createLinearGradient(0, a, 0, b);
    g.addColorStop(0, "rgba(0,0,0,1)"); g.addColorStop(1, "rgba(0,0,0,0)");
    ctx.fillStyle = g;
    ctx.fillRect(0, Math.min(a, b), w, f);
  }
  ctx.restore();
}

// zero-phase first-order high-pass to remove baseline wander for display
function highpass(v, fs, fc = 0.5) {
  const n = v.length, out = new Float32Array(n);
  if (!n) return out;
  const a = Math.exp((-2 * Math.PI * fc) / fs);
  let b = v[0];
  const tmp = new Float32Array(n);
  for (let i = 0; i < n; i++) { b = a * b + (1 - a) * v[i]; tmp[i] = b; }
  b = tmp[n - 1];
  for (let i = n - 1; i >= 0; i--) { b = a * b + (1 - a) * tmp[i]; out[i] = v[i] - b; }
  return out;
}

// ------------------------------------------------------------------ live view

class Sweep {
  constructor(canvas, onBeat) {
    this.canvas = canvas; this.onBeat = onBeat;
    this.fs = 130; this.seconds = 10;
    this.reset();
  }
  reset() {
    this.n = Math.round(this.fs * this.seconds);
    this.buf = new Float32Array(this.n).fill(NaN);
    this.pos = 0; this.queue = []; this.acc = 0; this.last = null;
    this.base = null; this.amp = 400; this.sinceBeat = 1e9; this.prev = 0;
    this.written = 0; // samples written since the reset; buffer index = written % n
    this.marks = []; // symptom marks: { w: sample count at the press, at: performance.now() }
  }
  // a symptom mark at the pen, shown at once; returns it so a failed save can take it away
  mark() { const m = { w: this.written - 1, at: performance.now() }; if (this.written) this.marks.push(m); return m; }
  // taken back (undo, or the save failed): fades out over 240 ms, at once with reduced motion
  unmark(m) { m.gone = performance.now(); }
  setFs(fs) { if (Math.abs(fs - this.fs) > 0.5) { this.fs = fs; this.reset(); } else this.fs = fs; }
  push(vals) { for (const v of vals) this.queue.push(v); }
  backlog(vals) { this.reset(); for (const v of vals) this._write(v, false); }
  _write(x, live) {
    // display high-pass (~0.4 Hz) + simple R-peak detector for the pulse animation
    if (this.base == null) this.base = x;
    this.base += 0.019 * (x - this.base);
    const y = x - this.base;
    this.buf[this.pos] = y;
    this.pos = (this.pos + 1) % this.n;
    this.written++;
    const slope = y - this.prev; this.prev = y;
    this.amp = Math.max(this.amp * 0.9993, Math.abs(y));
    this.sinceBeat++;
    if (live && y > 0.5 * this.amp && slope < 0 && this.sinceBeat > this.fs * 0.3) {
      this.sinceBeat = 0; this.onBeat && this.onBeat();
    }
  }
  frame(now) {
    if (this.last == null) this.last = now;
    const dt = Math.min(0.25, (now - this.last) / 1000);
    this.last = now;
    // play out with ~0.7 s latency; speed up or slow down slightly to track the stream
    const target = this.fs * 0.7, q = this.queue.length;
    const rate = q > target * 2.5 ? 1.6 : q > target * 1.4 ? 1.08 : q < target * 0.5 ? 0.9 : 1.0;
    if (q > this.fs * 4) this.queue.splice(0, q - Math.round(target));
    this.acc += dt * this.fs * rate;
    let k = Math.floor(this.acc);
    this.acc -= k;
    k = Math.min(k, this.queue.length);
    for (let i = 0; i < k; i++) this._write(this.queue.shift(), true);
    this.draw();
  }
  draw() {
    const { ctx, w, h } = setupCanvas(this.canvas);
    ctx.clearRect(0, 0, w, h);
    const pxPerSec = w / this.seconds;
    const pxPerMv = Math.min(h / 3.2, pxPerSec * 0.4 * 2.5);
    const mid = h * 0.56;
    drawPaper(ctx, w, h, pxPerSec, pxPerMv, 0, mid);
    // The sweep: a short blank gap (3.5 % of the width) right after the pen, then the old trace
    // fades in from nothing over 22 % of the width, so the new sweep never seems to draw over it.
    const n = this.n, gap = Math.round(n * 0.035), fade = Math.round(n * 0.22);
    const shown = (age) => { const d = n - age; return d <= gap ? 0 : d >= fade ? 1 : (d - gap) / (fade - gap); };
    const color = css("--ecg-trace"), glow = css("--trace-glow") !== "0";
    const calm = window.matchMedia && matchMedia("(prefers-reduced-motion: reduce)").matches;
    const now = performance.now(), fs = this.fs, pen = this.written - 1;
    const X = (sample) => ((((sample % n) + n) % n) / n) * w;
    // symptom marks: the band one second back lies under the trace, the line and dot on top
    this.marks = this.marks.filter((m) => pen - m.w < n - gap && !(m.gone && (calm || now - m.gone >= 240)));
    const out = (m) => (m.gone ? 1 - (now - m.gone) / 240 : 1);
    const sym = css("--sym");
    if (this.symKey !== sym) { // "r,g,b" of the symptom colour, for the band's gradient (worked out once per theme)
      const c = document.createElement("canvas").getContext("2d"); c.fillStyle = sym; const v = c.fillStyle;
      this.symKey = sym; this.symRgb = v.startsWith("#") ? [1, 3, 5].map((i) => parseInt(v.slice(i, i + 2), 16)).join(",") : "240,106,208";
    }
    const symRgb = this.symRgb;
    for (const m of this.marks) {
      const k = calm ? 1 : 1 - Math.pow(1 - Math.min(1, (now - m.at) / 420), 3);
      const a = (calm ? 1 : Math.min(1, (now - m.at) / 240)) * out(m);
      const start = Math.max(m.w - fs * k, pen - n + gap + 1); // only trace older than the mark that is still on screen
      if (start >= m.w) continue;
      const xm = X(m.w), unwrap = (sample) => xm - ((m.w - sample) / n) * w;
      ctx.globalAlpha = shown(pen - m.w); // the band fades in with the trace ahead of the pen, not as a bright patch
      for (const o of [0, w]) {
        const l = Math.max(unwrap(start) + o, 0), r = Math.min(xm + o, w);
        if (r <= l) continue;
        const g = ctx.createLinearGradient(unwrap(m.w - fs) + o, 0, xm + o, 0);
        g.addColorStop(0, `rgba(${symRgb},0)`); g.addColorStop(1, `rgba(${symRgb},${0.3 * a})`);
        ctx.fillStyle = g; ctx.fillRect(l, 0, r - l, h);
      }
    }
    ctx.globalAlpha = 1;
    ctx.lineJoin = "round"; ctx.lineCap = "round";
    const chunks = 90, per = Math.ceil(n / chunks);
    const at = (a) => {
      const i = (this.pos - 1 - a + n) % n;
      const v = this.buf[i];
      return Number.isNaN(v) ? null : [(i / n) * w, mid - (v / 1000) * pxPerMv, i];
    };
    for (const pass of glow ? [0, 1] : [1]) { // no halo on the light theme
      ctx.strokeStyle = color;
      ctx.lineWidth = pass ? 1.8 : 6;
      for (let c = 0; c < chunks; c++) {
        const a0 = c * per, a1 = Math.min(n - gap, (c + 1) * per + 1);
        if (a0 >= a1) break;
        ctx.globalAlpha = shown((a0 + a1) / 2) * (pass ? 1 : 0.13);
        if (ctx.globalAlpha < 0.01) continue;
        ctx.beginPath();
        let prev = null;
        for (let a = a0; a < a1; a++) {
          const p = at(a);
          // break at missing samples and where the buffer wraps from the right edge to the left
          if (!p || (prev && p[2] > prev[2])) { prev = p; if (p) ctx.moveTo(p[0], p[1]); continue; }
          if (prev) ctx.lineTo(p[0], p[1]); else ctx.moveTo(p[0], p[1]);
          prev = p;
        }
        ctx.stroke();
      }
    }
    for (const m of this.marks) {
      ctx.globalAlpha = (calm ? 1 : Math.min(1, (now - m.at) / 240)) * shown(pen - m.w) * out(m);
      const x = X(m.w);
      ctx.strokeStyle = sym; ctx.fillStyle = sym; ctx.lineWidth = 2; ctx.lineCap = "round";
      ctx.beginPath(); ctx.moveTo(x, 10); ctx.lineTo(x, h); ctx.stroke();
      ctx.beginPath(); ctx.arc(x, 8, 4.5, 0, Math.PI * 2); ctx.fill();
    }
    ctx.globalAlpha = 1;
    // pen head
    const hi = (this.pos - 1 + this.n) % this.n;
    if (!Number.isNaN(this.buf[hi])) {
      const x = (hi / this.n) * w, y = mid - (this.buf[hi] / 1000) * pxPerMv;
      if (glow) {
        const g = ctx.createRadialGradient(x, y, 0, x, y, 14);
        g.addColorStop(0, tint("--pen-rgb", ".95")); g.addColorStop(0.25, color); g.addColorStop(1, tint("--ink-rgb", "0"));
        ctx.fillStyle = g; ctx.beginPath(); ctx.arc(x, y, 14, 0, Math.PI * 2); ctx.fill();
      } else { // light theme: a small dark pen tip instead of a glowing one
        ctx.fillStyle = css("--ecg-trace"); ctx.beginPath(); ctx.arc(x, y, 3.2, 0, Math.PI * 2); ctx.fill();
      }
    }
    // scale bar: 1 mV / 0.2 s (none while strap search is off: there is no signal to measure)
    if (this.noScale) return;
    ctx.strokeStyle = tint("--ink-rgb", ".55"); ctx.lineWidth = 1.5;
    ctx.beginPath(); ctx.moveTo(14, mid + pxPerMv * 0.5); ctx.lineTo(14, mid - pxPerMv * 0.5); ctx.stroke();
    ctx.fillStyle = tint("--ink-rgb", ".55"); ctx.font = "11px " + css("--mono");
    ctx.fillText("1 mV", 20, mid - pxPerMv * 0.5 + 10);
  }
  hasData() { return this.buf.some((v) => !Number.isNaN(v)); }
}

class Tacho {
  constructor(canvas) { this.canvas = canvas; this.beats = []; this.span = 90; }
  add(beats) { for (const b of beats) this.beats.push(b); this.trim(); }
  set(beats) { this.beats = beats.slice(); this.trim(); }
  trim() { const t = Date.now() / 1000 - this.span - 5; while (this.beats.length && this.beats[0][0] < t) this.beats.shift(); }
  draw() {
    const { ctx, w, h } = setupCanvas(this.canvas);
    ctx.clearRect(0, 0, w, h);
    const now = Date.now() / 1000, pad = { l: 44, r: 8, t: 10, b: 20 };
    const rr = this.beats.map((b) => b[1]);
    let lo = 500, hi = 1300;
    if (rr.length > 3) {
      const s = rr.slice().sort((a, b) => a - b);
      lo = Math.min(s[0], s[Math.floor(s.length / 2)] * 0.6); hi = Math.max(s[s.length - 1], s[Math.floor(s.length / 2)] * 1.4);
      lo = Math.floor(lo / 100) * 100; hi = Math.ceil(hi / 100) * 100;
    }
    const X = (t) => pad.l + ((t - (now - this.span)) / this.span) * (w - pad.l - pad.r);
    const Y = (v) => pad.t + (1 - (v - lo) / (hi - lo)) * (h - pad.t - pad.b);
    ctx.font = "11px " + css("--mono"); ctx.fillStyle = css("--faint"); ctx.strokeStyle = css("--line");
    ctx.lineWidth = 1;
    const step = hi - lo > 800 ? 200 : 100;
    for (let v = lo; v <= hi; v += step) {
      ctx.beginPath(); ctx.moveTo(pad.l, Math.round(Y(v)) + 0.5); ctx.lineTo(w - pad.r, Math.round(Y(v)) + 0.5); ctx.stroke();
      ctx.fillText(String(v), 6, Y(v) + 4);
    }
    for (let s = 0; s <= this.span; s += 30) ctx.fillText(s ? `−${s} s` : t("nyt"), X(now - s) - (s ? 14 : 18), h - 4);
    if (!this.beats.length) return;
    ctx.strokeStyle = tint("--hr-rgb", ".35"); ctx.lineWidth = 1.2; ctx.beginPath();
    this.beats.forEach((b, i) => (i ? ctx.lineTo(X(b[0]), Y(b[1])) : ctx.moveTo(X(b[0]), Y(b[1]))));
    ctx.stroke();
    this.beats.forEach((b, i) => {
      const win = this.beats.slice(Math.max(0, i - 6), i).map((x) => x[1]).sort((a, b) => a - b);
      const med = win.length ? win[Math.floor(win.length / 2)] : b[1];
      const early = b[1] < med * 0.8, late = b[1] > med * 1.2;
      ctx.fillStyle = early ? css("--text") : late ? css("--fair") : css("--hr"); // early: not yet classed, so neither VES red nor SVES yellow
      ctx.beginPath(); ctx.arc(X(b[0]), Y(b[1]), early || late ? 3.6 : 2.4, 0, Math.PI * 2); ctx.fill();
    });
  }
}

function orientationSvg(g) {
  if (!g) return `<svg viewBox="0 0 100 100"><circle cx="50" cy="50" r="44" fill="none" style="stroke: rgba(var(--line-rgb), .2)"/></svg>`;
  const n = Math.hypot(...g) || 1;
  const [x, y, z] = g.map((v) => v / n);
  const px = 50 + x * 38, py = 50 - y * 38;
  const front = z >= 0;
  return `<svg viewBox="0 0 100 100">
    <defs><radialGradient id="og" cx="35%" cy="30%"><stop offset="0" stop-color="rgba(124,140,255,.25)"/><stop offset="1" stop-color="rgba(124,140,255,.02)"/></radialGradient></defs>
    <circle cx="50" cy="50" r="44" fill="url(#og)" style="stroke: rgba(var(--line-rgb), .25)"/>
    <ellipse cx="50" cy="50" rx="44" ry="13" fill="none" style="stroke: rgba(var(--line-rgb), .12)"/>
    <ellipse cx="50" cy="50" rx="13" ry="44" fill="none" style="stroke: rgba(var(--line-rgb), .12)"/>
    <line x1="50" y1="50" x2="${px}" y2="${py}" style="stroke: var(--posture)" stroke-width="2" stroke-linecap="round" opacity="${front ? 1 : 0.45}"/>
    <circle cx="${px}" cy="${py}" r="${front ? 6 : 4.5}" style="fill: ${front ? "var(--posture)" : "none"}; stroke: var(--posture)" stroke-width="2"/>
    <circle cx="50" cy="50" r="2.5" style="fill: rgba(var(--ink-rgb), .7)"/>
  </svg>`;
}

const LivePage = {
  mount(el) {
    el.innerHTML = `
      <div class="page-head fade-in">
        <div><h1>Live</h1><div class="sub">${t("Tarkista ennen tallennusta, että signaali näyttää puhtaalta.")}</div></div>
        <span class="spacer"></span>
        <button class="btn primary sym-btn" id="lv-sym" hidden>${icon("sym")}${t("Merkitse oire")}</button>
      </div>
      <div class="glance fade-in" id="lv-glance">
        <div class="g-sig"><span class="g-chip" id="gl-q"><i></i>${t("Kontakti")} <b class="v">–</b></span><span class="g-chip" id="gl-bt"><i></i>${t("Yhteys")} <b class="v">–</b></span></div>
        <div class="g-tile" id="gl-rec"><div class="k">${icon("record")}${t("Tallennus")}</div><div class="g-rec-row"><div class="v">–</div><span class="spacer"></span><button class="btn sm" id="gl-stop" hidden>■ ${t("Lopeta")}</button></div></div>
        <button class="btn primary big-sym" id="gl-start" hidden>● ${t("Aloita tallennus")}</button>
        <button class="btn primary sym-btn big-sym" id="gl-sym" hidden>${icon("sym")}${t("Merkitse oire")}</button>
        <div class="g-tile g-hr"><div class="k g-k-row"><span class="k-lbl">${icon("heart")}${t("Syke")}</span><button class="beep-btn" data-beep aria-pressed="${Beep.on()}" title="${t("Piippaus jokaisesta lyönnistä")}" aria-label="${t("Piippaus jokaisesta lyönnistä")}"><svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M4 9.5h3.5L12 5.5v13l-4.5-4H4z"/><path class="w" d="M15.5 9a4 4 0 0 1 0 6M18 6.5a7.5 7.5 0 0 1 0 11"/><path class="x" d="M16 9.5l5 5M21 9.5l-5 5"/></svg></button></div>
          <div class="g-hr-row"><div class="v"><span class="num" id="gl-bpm">–</span> <small>bpm</small></div>
            <div class="g-sub"><div>RR <b class="num" id="gl-rr">–</b></div><div>${t("Vaihtelu 60 s")} <b class="num" id="gl-rmssd">–</b></div></div></div></div>
        <div class="g-tile g-pos"><div class="k">${icon("posture")}${t("Asento")}</div><div class="v" id="gl-pos">–</div></div>
      </div>
      <section class="card monitor fade-in">
        <div class="card-head">
          <span class="card-title">${icon("beat")}${t("EKG · viimeiset 10 s")}</span>
          <span class="meta" id="lv-fs">${fsMeta(130)}</span>
        </div>
        <canvas id="lv-ecg"></canvas>
        <div class="monitor-empty" id="lv-empty"><div><div class="big">${t("Odotetaan signaalia")}</div><div id="lv-empty-sub">${t("Pue vyö ja kostuta elektrodit. Yhteys muodostuu automaattisesti.")}</div></div></div>
      </section>
      <div class="grid cols-3 fade-in" style="margin-top:18px">
        <section class="tile heart lv-hr-card">
          <div class="card-head"><span class="card-title">${icon("heart")}${t("Syke")}</span><span class="spacer"></span><button class="beep-btn" data-beep aria-pressed="${Beep.on()}" title="${t("Piippaus jokaisesta lyönnistä")}" aria-label="${t("Piippaus jokaisesta lyönnistä")}"><svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M4 9.5h3.5L12 5.5v13l-4.5-4H4z"/><path class="w" d="M15.5 9a4 4 0 0 1 0 6M18 6.5a7.5 7.5 0 0 1 0 11"/><path class="x" d="M16 9.5l5 5M21 9.5l-5 5"/></svg></button></div>
          <div class="bpm"><span class="value num" id="lv-bpm">–</span><span class="unit">bpm</span><span class="why">${t("kerätään")}</span>
            <svg class="beat-heart" id="lv-heart" viewBox="0 0 32 32"><path fill="currentColor" d="M16 28s-11-6.6-11-15A6 6 0 0 1 16 9a6 6 0 0 1 11 4c0 8.4-11 15-11 15z"/></svg>
          </div>
          <div class="substats"><div>RR<b class="num" id="lv-rr">–</b></div><div>${t("Vaihtelu 60 s")}<b class="num" id="lv-rmssd">–</b></div></div>
        </section>
        <section class="card lv-sig-card">
          <div class="card-head"><span class="card-title">${icon("signal")}${t("Signaali")}</span>${infoLink("signaali")}</div>
          <div class="sig-row"><span class="sig-k">${t("Elektrodikontakti")}</span>
            <div class="quality q-none" id="lv-q"><div class="bars"><i></i><i></i><i></i><i></i></div><div class="label">–</div></div></div>
          <div class="hint" id="lv-q-hint">&nbsp;</div>
          <div class="sig-row" style="margin-top:12px"><span class="sig-k">${t("Yhteys")}</span>
            <div class="quality q-none" id="lv-bt"><div class="bars"><i></i><i></i><i></i><i></i></div><div class="label">–</div></div></div>
          <div class="hint" id="lv-bt-hint">&nbsp;</div>
        </section>
        <section class="card lv-rec-card">
          <div class="card-head"><span class="card-title">${icon("record")}${t("Tallennus")}</span></div>
          <div id="lv-rec"></div>
        </section>
      </div>
      <div class="grid live-two fade-in" style="margin-top:18px">
      <section class="card tacho">
        <div class="card-head"><span class="card-title">${icon("hrv")}${t("RR-välit · 90 s")}</span>
          <span class="meta"><span style="color:var(--text)">●</span> ${t("etuajassa")} &nbsp; <span style="color:var(--fair)">●</span> ${t("tauko")}</span></div>
        <canvas id="lv-tacho"></canvas>
        <div class="hint" style="margin-top:8px">${t("Lisälyönti näkyy tyypillisesti lyhyenä RR-välinä, jota seuraa pitkä kompensatorinen tauko.")}</div>
      </section>
      <section class="tile posture posture-card">
        <div class="card-head"><span class="card-title">${icon("posture")}${t("Asento")}</span>${infoLink("asento")}<span class="meta" id="lv-calmeta">${t("vakioakselit")}</span></div>
        <div class="fig-stage" id="lv-fig"><div class="fig-fallback" id="lv-orient">${orientationSvg(null)}</div>
          <div class="fig-overlay"><div class="posture-name wait" id="lv-pos">–</div><div class="posture-since" id="lv-since"></div></div>
          <div class="fig-hint" id="lv-fighint"></div></div>
        <div class="cal-row"><button class="btn sm" id="lv-cal">${t("Kalibroi asento")}</button>
          <span class="hint" id="lv-calhint" hidden>${t("Asento lasketaan vakioakseleilla. Kalibrointi tarkentaa sitä, jos vyö istuu kallellaan. Vie noin minuutin.")}</span></div>
      </section>
      </div>`;
    Figure3D.create($("#lv-fig")).then((fig) => {
      if (!fig) return;
      if (!$("#lv-fig")) { fig.dispose(); return; }
      this.fig = fig;
      $("#lv-orient").remove();
      const r = Live.recent;
      this.renderAcc(r.acc, r.posture, r.angles);
    });
    $("#lv-cal").onclick = () => Calib.open();
    this.symUndo = null;
    for (const id of ["#lv-sym", "#gl-sym"]) $(id).onclick = async (e) => {
      if (this.symUndo) return this.symUndo(); // the button is the receipt: a press now takes the mark back
      const m = this.sweep.mark(); // on the ECG at once, not after the server answers
      const saved = await markSymptom(e.currentTarget).catch(() => null);
      if (saved) this.symReceipt(saved, m); else this.sweep.unmark(m);
    };
    $("#gl-start").onclick = () => api("/api/recording/start", { method: "POST" });
    $("#gl-stop").onclick = () => stopRecording();
    const heart = $("#lv-heart");
    this.sweep = new Sweep($("#lv-ecg"), () => {
      heart.classList.add("beat"); setTimeout(() => heart.classList.remove("beat"), 140);
      if (!this.noContact) Beep.play();
    });
    document.querySelectorAll("[data-beep]").forEach((b) => (b.onclick = () => {
      Beep.set(!Beep.on());
      document.querySelectorAll("[data-beep]").forEach((x) => x.setAttribute("aria-pressed", String(Beep.on())));
    }));
    this.tacho = new Tacho($("#lv-tacho"));
    this.off = Live.on((m) => this.onMsg(m));
    if (Live.status) this.onMsg(Live.status);
    this.onMsg(Live.snapshot());
    const loop = (t) => { this.sweep.frame(t); $("#lv-empty").classList.toggle("hidden", this.sweep.hasData() && !this.noContact); this.raf = requestAnimationFrame(loop); };
    this.raf = requestAnimationFrame(loop);
    this.tachoTimer = setInterval(() => { this.tacho.trim(); this.tacho.draw(); this.renderSince(); }, 1000);
    this.tacho.draw();
  },
  unmount() {
    cancelAnimationFrame(this.raf); clearInterval(this.tachoTimer); this.off && this.off();
    if (this.fig) { this.fig.dispose(); this.fig = null; }
  },
  onMsg(m) {
    if (m.type === "ecg") {
      if (this.noContact) return; // nothing measured until the strap is worn
      this.sweep.setFs(m.fs); this.sweep.push(m.v);
      if (m.quality) this.renderQuality(m.quality);
      $("#lv-fs").innerHTML = fsMeta(dec(m.fs, 2));
    } else if (m.type === "backlog") {
      if (m.hr && m.hr.contact === false) this.setContact(false);
      this.sweep.setFs(m.fs || 130);
      if (!this.noContact) { this.sweep.backlog(m.ecg || []); this.tacho.set(m.rr || []); }
      this.tacho.draw();
      this.renderQuality(m.quality || "none");
      if (m.hr) this.renderHr(m.hr.bpm);
      if (m.acc) this.renderAcc(m.acc, m.posture, m.angles);
      this.renderRmssd();
    } else if (m.type === "hr") {
      this.streaming = true;
      if ((m.contact === false) !== !!this.noContact) this.setContact(m.contact === false ? false : true);
      this.renderHr(m.bpm, m.rr);
      this.tacho.add(m.rr || []); this.tacho.draw(); this.renderRmssd();
    } else if (m.type === "acc") {
      this.renderAcc(m.g, m.posture, m.angles);
    } else if (m.type === "status") {
      this.streaming = m.state === "streaming";
      this.renderRec(m);
      this.renderLink(m.link || { level: "none" });
      this.renderCalibration(m.calibration_id, m.upside_down);
      if (m.state !== "streaming") { this.renderQuality("none"); $("#lv-bpm").textContent = "–"; $("#gl-bpm").textContent = "–"; this.markWaiting(); }
      this.setContact(m.state === "streaming" ? m.contact : null);
      if (!this.noContact) $("#lv-empty-sub").textContent = m.state === "streaming" ? t("Signaali tulossa…")
        : m.state === "error" ? `${explainError(m.detail)}. ${t("macOS: Järjestelmäasetukset → Tietosuoja ja turvallisuus → Bluetooth (Python.app, tarkka polku: openholter doctor). Windows/Linux: tarkista, että Bluetooth on päällä.")}`
        : t("Pue vyö ja kostuta elektrodit. Yhteys muodostuu automaattisesti.");
      this.setSearchOff(m.state === "off");
      this.markWaiting(); this.renderRmssd();
    }
  },
  // After a mark the buttons are its receipt for --ms-undo (5 s): "✓ Merkitty · Peru" over a bar
  // that runs out. A press then deletes the mark and fades its line from the ECG.
  symReceipt(saved, m) {
    const btns = ["#lv-sym", "#gl-sym"].map((id) => $(id)).filter(Boolean);
    const was = btns.map((b) => b.innerHTML);
    const ms = parseFloat(css("--ms-undo")) || 5000;
    let timer = 0;
    const end = () => {
      clearTimeout(timer); this.symUndo = null;
      btns.forEach((b, i) => { b.classList.remove("receipt"); b.innerHTML = was[i]; b.removeAttribute("aria-label"); });
    };
    btns.forEach((b) => {
      b.classList.add("receipt");
      b.setAttribute("aria-label", t("Merkitty. Peru merkintä"));
      b.innerHTML = `<span>${t("✓ Merkitty · <u>Peru</u>")}</span><i class="undo-bar" style="animation-duration:${ms}ms"></i>`;
    });
    timer = setTimeout(end, ms);
    this.symUndo = async () => {
      end();
      this.sweep.unmark(m);
      const r = await fetch(`/api/sessions/${encodeURIComponent(saved.session_id)}/events/${encodeURIComponent(saved.event.id)}`, { method: "DELETE" }).catch(() => null);
      if (!r || !r.ok) toast(esc(t("Merkinnän peruminen epäonnistui")));
    };
  },

  renderCalibration(id, upsideDown) {
    // without a calibration the built-in axes are used: named postures already, calibration only refines
    const meta = $("#lv-calmeta");
    meta.textContent = id ? t("kalibroitu {0}", calLabel(id)) : upsideDown ? t("vakioakselit, vyö ylösalaisin") : t("vakioakselit");
    $("#lv-calhint").hidden = !!id;
  },
  renderHr(bpm, rr) {
    if (this.noContact) bpm = null;
    $("#lv-bpm").textContent = bpm || "–";
    $("#lv-bpm").classList.toggle("nil", !bpm);
    $("#gl-bpm").textContent = bpm || "–";
    this.markWaiting();
    if (this.noContact) { for (const id of ["#lv-rr", "#lv-rmssd", "#gl-rr", "#gl-rmssd"]) $(id).textContent = "–"; return; }
    if (rr && rr.length) $("#lv-rr").innerHTML = $("#gl-rr").innerHTML = `${Math.round(rr[rr.length - 1][1])} <span class="faint">ms</span>`;
  },
  // A value not there yet has three states: nothing going on (dimmed "–"), being collected ("–"
  // breathes, the reason underneath, the tile at full strength) and ready. Unit only with a number.
  worn() { return !!this.streaming && !this.noContact; },
  markWaiting() {
    const card = $(".lv-hr-card"); if (!card) return;
    const none = $("#lv-bpm").textContent === "–", pend = none && this.worn();
    card.classList.toggle("wait", none && !pend);
    card.classList.toggle("pend", pend);
    $("#gl-bpm").classList.toggle("pend-v", pend);
  },
  // RMSSD over the last minute, as on the iPhone: pairs that differ by 20 % or more (an extra or a
  // missed beat) are left out, and under 20 even pairs nothing is shown. The reason says which.
  renderRmssd() {
    const els = ["#lv-rmssd", "#gl-rmssd"].map((id) => $(id)).filter(Boolean);
    const put = (h) => els.forEach((e) => (e.innerHTML = h));
    if (!this.worn()) { put("–"); return; }
    const rr = this.tacho.beats.filter((x) => x[0] > Date.now() / 1000 - 60).map((x) => x[1]);
    let s = 0, n = 0;
    for (let i = 1; i < rr.length; i++) {
      const a = rr[i - 1], b = rr[i];
      if (a < 300 || a > 2000 || b < 300 || b > 2000 || Math.abs(b - a) >= 0.2 * a) continue;
      s += (b - a) ** 2; n++;
    }
    if (n >= 20) { put(`${Math.round(Math.sqrt(s / n))} <span class="faint">ms</span>`); return; }
    put(`<span class="pend-v">–</span> <span class="why">${rr.length > 20 ? t("välit epätasaisia") : t("kerätään")}</span>`);
  },
  renderQuality(q) {
    const el = $("#lv-q"); if (!el) return;
    el.className = `quality q-${q}`;
    $(".label", el).textContent = QUALITY[q].label;
    $("#lv-q-hint").textContent = QUALITY[q].hint;
    const gq = $("#gl-q");
    gq.className = `g-chip gq-${q}`;
    $(".v", gq).textContent = QUALITY[q].label;
  },
  // The H10 reports skin contact; without it the ECG is noise and the rate invented.
  setContact(c) {
    const was = !!this.noContact;
    this.noContact = c === false;
    if (was !== this.noContact && this.sweep) {
      // taking the strap off or putting it on: drop everything measured so far, start clean
      this.sweep.reset(); this.tacho.set([]); this.tacho.draw();
      const r = Live.recent; r.ecg = []; r.rr = [];
      if (this.noContact) this.renderAcc(null, null, null);
    }
    const mon = $(".monitor"); if (!mon) return;
    mon.classList.toggle("off-skin", this.noContact);
    const box = $("#lv-empty"), sub = $("#lv-empty-sub");
    if (this.noContact) {
      box.classList.remove("hidden");
      $(".big", box).textContent = t("Ei ihokontaktia");
      sub.textContent = t("Vyö on yhdistetty, mutta se ei ole iholla tai elektrodit ovat kuivat. Kostuta elektrodit ja pue vyö.");
      this.renderHr(null);
      this.renderQuality("none");
    } else {
      $(".big", box).textContent = t("Odotetaan signaalia");
    }
  },
  // Strap search turned off in Settings: nothing is under way, so every card shows the dimmed "–"
  // state and only the ECG area says why, once, with the way back.
  setSearchOff(off) {
    const mon = $(".monitor"); if (!mon) return;
    mon.classList.toggle("search-off", off);
    for (const c of [".lv-sig-card", ".posture-card", ".tacho"]) $(c)?.classList.toggle("lv-off", off);
    if (this.sweep) this.sweep.noScale = off;
    if (!off) return;
    this.tacho.set([]); this.tacho.draw();
    this.renderAcc(null, null, null);
    $("#lv-fighint").textContent = "";
    for (const id of ["#lv-q", "#lv-bt"]) { const q = $(id); q.className = "quality q-none"; $(".label", q).textContent = "–"; }
    for (const id of ["#lv-q-hint", "#lv-bt-hint"]) $(id).textContent = "\u00a0";
    for (const id of ["#gl-q", "#gl-bt"]) { const q = $(id); q.className = "g-chip gq-none"; $(".v", q).textContent = "–"; }
    this.renderSearchOff();
  },
  renderSearchOff() {
    const box = $("#lv-empty"); if (!box) return;
    $(".big", box).textContent = t("Vyön haku on pois päältä");
    $("#lv-empty-sub").innerHTML = `<span>${t("Kone ei etsi vyötä, joten puhelin voi tallentaa.")}</span>
      <button class="btn sm" id="lv-findon">${t("Ota käyttöön")}</button>`;
    $("#lv-findon").onclick = (e) => { e.target.disabled = true; setFindStrap(true); };
  },
  renderLink(l) {
    const el = $("#lv-bt"); if (!el) return;
    const map = { good: ["good", t("Hyvä")], fair: ["fair", t("Kohtalainen")], poor: ["poor", t("Heikko")], wait: ["fair", t("Mitataan…")], none: ["none", t("Ei yhteyttä")] };
    const [cls, label] = map[l.level] || map.none;
    el.className = `quality q-${cls}`;
    $(".label", el).textContent = label;
    const parts = [];
    if (l.rssi != null) parts.push(`${l.rssi} dBm`);
    if (l.ratio != null) parts.push(t("{0} % datasta perillä", Math.round(l.ratio * 100)));
    if (l.gap != null && l.gap >= 1.5) parts.push(t("katko {0} s", dec(l.gap, 1)));
    const advice = l.level === "poor" ? " " + t("Siirrä tietokone lähemmäs tai poista esteitä välistä.") : "";
    $("#lv-bt-hint").textContent = (parts.join(" · ") || (l.level === "none" ? t("Vyö ei ole yhdistettynä.") : "\u00a0")) + advice;
    const gt = $("#gl-bt");
    gt.className = `g-chip gq-${cls}`;
    $(".v", gt).textContent = l.rssi != null && l.level !== "none" ? `${label} · ${l.rssi}` : label;
  },
  renderAcc(g, posture, angles) {
    if (!$("#lv-pos")) return;
    if (this.noContact) { g = null; posture = null; angles = null; } // strap lying on the table: no body posture
    const label = posture ? POSTURE[posture].label : "";
    if (posture !== this.posture) { this.posture = posture; this.postureSince = Date.now(); } // when the posture last changed
    $("#lv-pos").textContent = label || "–";
    const pend = !label && !!g; // movement data arrives, the first posture not yet
    $("#lv-pos").classList.toggle("wait", !label && !pend);
    $("#lv-pos").classList.toggle("pend-v", pend);
    this.posPend = pend;
    $("#gl-pos").textContent = label || "–";
    $("#gl-pos").classList.toggle("pend-v", pend);
    this.renderSince();
    const hint = $("#lv-fighint");
    if (this.fig) {
      if (angles) { this.fig.setGhost(false); this.fig.setPose(angles[0], angles[1]); }
      else { this.fig.setGhost(true); this.fig.setPose(0, 0); }
    } else if (g && $("#lv-orient")) {
      $("#lv-orient").innerHTML = orientationSvg(g);
    }
    hint.textContent = this.noContact ? t("Vyö ei ole päällä.") : !g ? t("Ei kiihtyvyysdataa") : ""; // only the exceptions
  },
  renderSince() {
    const el = $("#lv-since"); if (!el) return;
    if (!this.posture) { el.innerHTML = this.posPend ? `<span class="why">${t("odotetaan asentoa")}</span>` : "&nbsp;"; return; }
    const min = Math.floor((Date.now() - this.postureSince) / 60000);
    el.textContent = min < 1 ? t("alle minuutin tässä asennossa") : t("{0} min tässä asennossa", min);
  },
  renderRec(s) {
    const el = $("#lv-rec"); if (!el) return;
    for (const id of ["#lv-sym", "#gl-sym"]) $(id).hidden = !s.recording;
    // phone: start button up top when nothing is recording but the strap is on
    $("#gl-start").hidden = s.recording || s.state !== "streaming" || s.contact === false;
    $("#gl-stop").hidden = !s.recording;
    if (s.recording) {
      const started = s.session_started_wall_ns / 1e6;
      el.innerHTML = `
        <div class="rec-time" data-rec-clock>${fmt.hms((Date.now() - started) / 1000)}</div>
        <div class="hint">${t("Alkoi {0}", fmt.clock(started))} · ${fmt.bytes(s.session_bytes)}</div>
        <div class="btn-row" style="margin-top:12px"><button class="btn sm" id="lv-stop">■ ${t("Lopeta")}</button>
        <a class="btn sm" href="#/recording/${esc(s.session_id)}">${t("Avaa tallenne")}</a></div>`;
      $("#lv-stop").onclick = () => stopRecording();
      $(".v", $("#gl-rec")).innerHTML = `<span class="rec-dot"></span><span class="num" data-rec-clock>${fmt.hms((Date.now() - started) / 1000)}</span>`;
    } else {
      const why = s.state === "off" ? t("Vyön haku on pois päältä (Asetukset).")
        : s.auto_record === false ? t("Automaattinen aloitus on pois päältä (Asetukset). Aloita tallennus tästä.")
        : s.auto_armed ? t("Alkaa automaattisesti, kun vyö puetaan.") : t("Pysäytetty käsin. Automaattinen aloitus palaa, kun vyö riisutaan.");
      el.innerHTML = `
        <div class="rec-time faint">${t("Ei käynnissä")}</div>
        <div class="hint">${why}</div>
        <div class="btn-row" style="margin-top:12px"><button class="btn primary sm" id="lv-start" ${s.state === "streaming" ? "" : "disabled"}>● ${t("Aloita tallennus")}</button></div>`;
      $("#lv-start").onclick = () => api("/api/recording/start", { method: "POST" });
      $(".v", $("#gl-rec")).innerHTML = `<span class="faint">${t("Ei käynnissä")}</span>`;
    }
  },
};

// ------------------------------------------------------------------ posture + calibration wizard

const POSTURE = {
  supine: { label: t("Selällään"), color: "--p-supine" },
  left: { label: t("Vasen kylki"), color: "--p-left" },
  right: { label: t("Oikea kylki"), color: "--p-right" },
  prone: { label: t("Vatsallaan"), color: "--p-prone" },
  upright: { label: t("Pystyssä"), color: "--p-upright" },
  moving: { label: t("Kääntyminen"), color: "--p-move" },
  unknown: { label: t("Ei asentotietoa"), color: "--none" },
  A: { label: t("Asento {0}", "A"), color: "--p-supine" }, B: { label: t("Asento {0}", "B"), color: "--p-left" },
  C: { label: t("Asento {0}", "C"), color: "--p-right" }, D: { label: t("Asento {0}", "D"), color: "--p-prone" },
};
const LYING = ["supine", "left", "right", "prone"];
const POSE = { supine: [0, 0], left: [90, 0], right: [-90, 0], prone: [180, 0], upright: [0, 80] };

// three.js figure, loaded on first use; null when WebGL or the module is unavailable
const Figure3D = {
  load() { return (this._p = this._p || import("/static/figure.js").catch(() => null)); },
  async create(el, opts) {
    const m = await this.load();
    if (!m || !el.isConnected) return null;
    try { return m.createFigure(el, opts); } catch { return null; }
  },
};

function calLabel(id, dateOnly = false) {
  // ids are local timestamps: 2026-10-29_224105
  const m = /^(\d{4})-(\d{2})-(\d{2})_(\d{2})(\d{2})/.exec(id || "");
  if (!m) return id;
  return dateOnly ? t("{0}.{1}.", +m[3], +m[2]) : t("{0}.{1}. klo {2}.{3}", +m[3], +m[2], m[4], m[5]);
}

// Torso cross-section seen from the foot end; the dot is the strap on the chest.
function postureFigure(key) {
  const rot = { supine: 0, left: 90, right: -90, prone: 180 }[key] || 0;
  return `<svg viewBox="0 0 160 110" class="figure">
    <line x1="10" y1="96" x2="150" y2="96" style="stroke: rgba(var(--line-rgb), .35)" stroke-width="2" stroke-linecap="round"/>
    <g transform="rotate(${rot} 80 ${rot % 180 ? 60 : 70})">
      <ellipse cx="80" cy="${rot % 180 ? 60 : 70}" rx="${rot % 180 ? 50 : 52}" ry="${rot % 180 ? 30 : 24}" fill="color-mix(in srgb, var(--posture) 16%, transparent)" style="stroke: var(--posture)" stroke-width="2"/>
      <circle cx="80" cy="${(rot % 180 ? 60 : 70) - (rot % 180 ? 30 : 24)}" r="6" style="fill: var(--text)"/>
    </g>
    <text x="80" y="108" text-anchor="middle" font-size="9" style="fill: rgba(var(--line-rgb), .7)">${t("jalkopäästä katsottuna · ● vyö")}</text>
  </svg>`;
}

const CALIB_STEPS = [
  { key: "supine", required: true, text: t("Käänny selällesi. Kädet vartalon vierelle, makaa vaakatasossa.") },
  { key: "left", required: true, text: t("Käänny vasemmalle kyljelle, vasen olkapää alaspäin.") },
  { key: "right", required: false, text: t("Käänny oikealle kyljelle. Valinnainen, tarkentaa rajoja.") },
  { key: "prone", required: false, text: t("Käänny vatsallesi. Valinnainen.") },
];
const CAPTURE_S = 15, PREP_S = 3;

const Calib = {
  open(onDone) {
    this.results = {}; this.step = 0; this.onDone = onDone;
    const el = document.createElement("div");
    el.className = "modal";
    el.innerHTML = `<div class="sheet fade-in" role="dialog" aria-label="${t("Asennon kalibrointi")}">
      <div class="sheet-head"><b>${t("Asennon kalibrointi")}</b><div class="dots" id="cb-dots"></div><button class="x" id="cb-x" aria-label="${t("Sulje")}">✕</button></div>
      <div id="cb-body"></div></div>`;
    document.body.appendChild(el);
    this.el = el;
    this.fig = null;
    this.figEl = document.createElement("div");
    this.figEl.className = "fig-stage cb-fig";
    el.querySelector(".sheet").appendChild(this.figEl); // in the DOM (and in view) for WebGL sizing; moved into the step below
    Figure3D.create(this.figEl, { interactive: true }).then((f) => {
      if (!f) { this.figEl.remove(); return; }
      if (!this.el) { f.dispose(); return; }
      this.fig = f;
      const st = CALIB_STEPS[Math.min(this.step, CALIB_STEPS.length - 1)];
      f.setPose(...POSE[st.key], true);
      this.render();
    });
    $("#cb-x").onclick = () => this.close();
    el.addEventListener("click", (e) => { if (e.target === el && !this.busy) this.close(); });
    this.render();
  },
  close() {
    if (Live.status && Live.status.simulated) api("/api/sim/posture", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ posture: null }) }).catch(() => {});
    if (this.fig) { this.fig.dispose(); this.fig = null; }
    if (this.figEl) { this.figEl.remove(); this.figEl = null; }
    this.el && this.el.remove(); this.el = null; this.busy = false;
    if (this.onDone) { const f = this.onDone; this.onDone = null; f(); }
  },
  dots() {
    $("#cb-dots").innerHTML = CALIB_STEPS.map((s, i) => `<i class="${i < this.step ? "done" : i === this.step ? "on" : ""}${this.results[s.key] && this.results[s.key].ok ? " ok" : ""}"></i>`).join("");
  },
  render() {
    if (!this.el) return;
    this.dots();
    if (this.step >= CALIB_STEPS.length) return this.summary();
    const st = CALIB_STEPS[this.step], res = this.results[st.key];
    const streaming = Live.status && Live.status.state === "streaming";
    $("#cb-body").innerHTML = `
      <div class="cb-step">
        ${this.step === 0 ? `<p class="cb-intro">${t("Valinnainen tarkennus. Selällään ja vasen kylki riittävät, vie noin minuutin.")}</p>` : ""}
        ${this.fig ? '<div id="cb-figslot"></div>' : postureFigure(st.key)}
        <h2>${POSTURE[st.key].label}${st.required ? "" : ` <span class="opt">${t("valinnainen")}</span>`}</h2>
        <p class="hint">${st.text}</p>
        <div class="cb-slot"><div class="cb-run" id="cb-run">${res ? (res.ok
            ? `<div class="cb-ok">✓ ${t("Mitattu")}<span class="cb-num">${Math.round(res.magnitude)} mG · ${t("vaihtelu")} ${dec(res.spread_deg, 1)}°</span></div>`
            : `<div class="cb-fail">✕ ${esc(res.reason || t("Mittaus epäonnistui"))}</div>`) : ""}</div>
        <div class="btn-row cb-actions">
          ${res && res.ok
            ? `<button class="btn" id="cb-redo">${t("Mittaa uudelleen")}</button><button class="btn primary" id="cb-next">${t("Seuraava")} →</button>`
            : `<button class="btn primary big" id="cb-go" ${streaming ? "" : "disabled"}>${res ? t("Yritä uudelleen") : t("Aloita ({0} s)", CAPTURE_S)}</button>
               ${st.required ? "" : `<button class="btn" id="cb-skip">${t("Ohita")}</button>`}`}
        </div></div>
        ${!streaming ? `<p class="hint" style="color:var(--fair)">${t("Vyö ei ole yhdistettynä.")}</p>`
          : `<p class="hint faint"${res ? ' style="visibility:hidden"' : ""}>${navigator.vibrate && matchMedia("(pointer: coarse)").matches ? t("Sinulla on {0} s aikaa asettua. Lopussa kuuluu merkkiääni ja puhelin värähtää.", PREP_S) : t("Sinulla on {0} s aikaa asettua. Lopussa kuuluu merkkiääni.", PREP_S)}</p>`}
        ${Live.status && Live.status.simulated ? `<p class="hint faint">${t("Simulaattori asettaa asennon automaattisesti.")}</p>` : ""}
      </div>`;
    if (this.fig) { $("#cb-figslot").replaceWith(this.figEl); this.fig.setPose(...POSE[st.key]); }
    const go = $("#cb-go"); if (go) go.onclick = () => this.capture(st.key);
    const redo = $("#cb-redo"); if (redo) redo.onclick = () => this.capture(st.key);
    const next = $("#cb-next"); if (next) next.onclick = () => { this.step++; this.render(); };
    const skip = $("#cb-skip"); if (skip) skip.onclick = () => { delete this.results[st.key]; this.step++; this.render(); };
  },
  ring(frac, label, sub) {
    const r = 54, c = 2 * Math.PI * r;
    return `<div class="ring"><svg viewBox="0 0 128 128"><circle cx="64" cy="64" r="${r}" class="track"/>
      <circle cx="64" cy="64" r="${r}" class="bar" stroke-dasharray="${c}" stroke-dashoffset="${c * (1 - frac)}"/></svg>
      <div class="ring-label"><b class="num">${label}</b><span>${sub}</span></div></div>`;
  },
  async capture(key) {
    this.busy = true;
    this.audio = this.audio || (window.AudioContext ? new AudioContext() : null);
    if (Live.status && Live.status.simulated) {
      await api("/api/sim/posture", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ posture: key }) });
    }
    $(".cb-actions").innerHTML = "";
    const run = $("#cb-run");
    for (let i = PREP_S; i > 0; i--) { run.innerHTML = this.ring(0, i, t("asetu paikallesi")); await sleep(1000); if (!this.el) return; }
    const t0 = performance.now();
    const req = api(`/api/calibration/capture?posture=${key}&seconds=${CAPTURE_S}`, { method: "POST" }).catch((e) => ({ ok: false, reason: e.message }));
    const tick = setInterval(() => {
      const f = Math.min(1, (performance.now() - t0) / (CAPTURE_S * 1000));
      if ($("#cb-run")) $("#cb-run").innerHTML = this.ring(f, Math.ceil(CAPTURE_S * (1 - f)), t("pysy paikallasi"));
    }, 100);
    const res = await req;
    clearInterval(tick);
    this.beep(res.ok); if (navigator.vibrate) navigator.vibrate(res.ok ? 200 : [100, 80, 100]);
    this.results[key] = res;
    this.busy = false;
    this.render();
  },
  beep(ok) {
    const a = this.audio; if (!a) return;
    const o = a.createOscillator(), g = a.createGain();
    o.frequency.value = ok ? 880 : 330; g.gain.value = 0.08;
    o.connect(g); g.connect(a.destination); o.start(); o.stop(a.currentTime + (ok ? 0.18 : 0.35));
  },
  async summary() {
    const refs = {}, measurements = {};
    for (const [k, r] of Object.entries(this.results)) if (r && r.ok) { refs[k] = r.g; measurements[k] = r; }
    if (!refs.supine || !refs.left) { this.step = refs.supine ? 1 : 0; return this.render(); }
    $("#cb-body").innerHTML = `<div class="cb-step"><p class="hint">${t("Tallennetaan…")}</p></div>`;
    let cal;
    try {
      const r = await fetch("/api/calibrations", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ refs, measurements }) });
      cal = await r.json();
      if (!r.ok) throw new Error(cal.detail || r.status);
    } catch (e) {
      $("#cb-body").innerHTML = `<div class="cb-step"><div class="cb-fail">${t("Tallennus epäonnistui: {0}", esc(e.message))}</div><div class="btn-row cb-actions"><button class="btn" id="cb-back">${t("Takaisin")}</button></div></div>`;
      $("#cb-back").onclick = () => { this.step = 0; this.render(); };
      return;
    }
    const q = cal.quality || { angles: {}, warnings: [] };
    $("#cb-body").innerHTML = `<div class="cb-step">
      <div class="cb-ok big">✓ ${t("Kalibrointi tallennettu")}</div>
      <table class="mini"><tr><th>${t("Asento")}</th><th>${t("Kulma selällään-asennosta")}</th></tr>
        ${LYING.map((k) => `<tr><td><i class="sw" style="background:var(${POSTURE[k].color})"></i>${POSTURE[k].label}</td><td class="num">${q.angles[k] != null ? Math.round(q.angles[k]) + "°" : "–"}${refs[k] ? "" : ` <span class="faint">${t("arvioitu")}</span>`}</td></tr>`).join("")}
      </table>
      ${q.warnings.length ? `<div class="warn">${q.warnings.map(esc).join("<br>")}</div>` : `<p class="hint">${t("Kalibrointi on käytössä heti Livessä ja seuraavasta tallenteesta alkaen.")}</p>`}
      <div class="btn-row cb-actions"><button class="btn primary" id="cb-done">${t("Valmis")}</button></div></div>`;
    $("#cb-done").onclick = () => this.close();
  },
};

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// Modal confirmation; resolves true/false. `danger` styles the confirm button red.
function confirmDialog({ title, body, confirm = "OK", cancel = t("Peru"), danger = false }) {
  return new Promise((resolve) => {
    const el = document.createElement("div");
    el.className = "modal";
    el.innerHTML = `<div class="sheet fade-in confirm" role="alertdialog" aria-label="${esc(title)}">
      <div class="cb-step" style="text-align:left"><h2 style="font-size:20px">${esc(title)}</h2><div class="hint">${body}</div>
      <div class="btn-row" style="justify-content:flex-end;margin-top:18px">
        <button class="btn" data-a="0">${esc(cancel)}</button><button class="btn ${danger ? "danger" : "primary"}" data-a="1">${esc(confirm)}</button></div></div></div>`;
    document.body.appendChild(el);
    const done = (v) => { el.remove(); document.removeEventListener("keydown", key); resolve(v); };
    const key = (e) => { if (e.key === "Escape") done(false); };
    document.addEventListener("keydown", key);
    el.addEventListener("click", (e) => { if (e.target === el) done(false); });
    el.querySelectorAll("[data-a]").forEach((b) => (b.onclick = () => done(b.dataset.a === "1")));
    el.querySelector('[data-a="0"]').focus();
  });
}

// Stop the recording, after a question: the stop button sits close to the symptom button.
async function stopRecording() {
  const ok = await confirmDialog({ title: t("Lopetetaanko tallennus?"), body: t("Tallenne päättyy tähän ja jää Tallenteet-sivulle."), confirm: t("Lopeta tallennus"), danger: true });
  if (ok) api("/api/recording/stop", { method: "POST" });
}

function toast(html, action) {
  document.querySelectorAll(".toast").forEach((t) => t.remove());
  const el = document.createElement("div");
  el.className = "toast fade-in";
  el.innerHTML = `<span>${html}</span>${action ? `<button class="btn sm">${esc(action.label)}</button>` : ""}`;
  document.body.appendChild(el);
  if (action) el.querySelector("button").onclick = async () => { el.remove(); await action.run(); };
  setTimeout(() => el.isConnected && el.remove(), 10000);
}

// saves a symptom mark in the running recording; returns {session_id, event}, or null (told in a toast)
async function markSymptom(btn) {
  btn.classList.add("pressed"); setTimeout(() => btn.classList.remove("pressed"), 400);
  if (navigator.vibrate) navigator.vibrate(60);
  const r = await fetch("/api/events", { method: "POST", headers: { "Content-Type": "application/json" }, body: "{}" });
  const j = await r.json().catch(() => ({}));
  if (!r.ok) { toast(esc(j.detail || t("Merkintä epäonnistui"))); return null; }
  return j;
}

async function deleteRecording(id, label) {
  const ok = await confirmDialog({
    title: t("Poistetaanko tallenne?"),
    body: `<b>${esc(label)}</b><br><br>${t("Tallenne siirtyy roskakoriin ja poistuu lopullisesti 30 päivän kuluttua. Sen voi palauttaa siihen asti kohdasta Asetukset → Roskakori.")}`,
    confirm: t("Poista"), danger: true,
  });
  if (!ok) return false;
  const r = await fetch(`/api/sessions/${encodeURIComponent(id)}`, { method: "DELETE" });
  const j = await r.json().catch(() => ({}));
  if (!r.ok) { toast(esc(j.detail || t("Poisto epäonnistui"))); return false; }
  toast(t("Tallenne siirretty roskakoriin."), {
    label: t("Kumoa"),
    run: async () => {
      const rr = await fetch(`/api/trash/${encodeURIComponent(j.trashed)}/restore`, { method: "POST" });
      if (rr.ok) { toast(t("Tallenne palautettu.")); route(); } else toast(t("Palautus epäonnistui."));
    },
  });
  return true;
}

// ------------------------------------------------------------------ trends

const TREND_METRICS = {
  share: { label: t("Lisälyönnit"), unit: t("% lyönneistä"), get: (p) => (p.ectopy_share != null ? p.ectopy_share * 100 : null), digits: 2 },
  posture: { label: t("Asennoittain"), unit: t("% lyönneistä"), digits: 2 },
  perhour: { label: t("Lisälyönnit / h"), unit: "/ h", get: (p) => p.ectopy_per_hour, digits: 0 },
  rmssd: { label: "RMSSD", unit: "ms", get: (p) => p.rmssd, digits: 0 },
  hr: { label: t("Keskisyke"), unit: "bpm", get: (p) => p.hr_mean, digits: 0 },
};

const Trend = {
  metric: "share",
  mount(el, points) {
    this.el = el; this.points = points;
    try { this.metric = localStorage.getItem("openholter.trend") || "share"; } catch {}
    if (!TREND_METRICS[this.metric]) this.metric = "share";
    if (points.length < 1) {
      el.innerHTML = `<div class="card-head"><span class="card-title">${t("Trendit")}</span></div><p class="hint">${t("Trendi näkyy, kun ensimmäinen tallenne on analysoitu.")}</p>`;
      return;
    }
    el.innerHTML = `
      <div class="card-head"><span class="card-title">${t("Trendit")}</span><span class="meta" id="tr-sum"></span></div>
      <div class="seg" id="tr-seg">${Object.entries(TREND_METRICS).map(([k, m]) => `<button data-m="${k}" class="${k === this.metric ? "on" : ""}">${m.label}</button>`).join("")}</div>
      <canvas id="tr-cv"></canvas>
      <div class="legend" id="tr-legend"></div>`;
    el.querySelectorAll("#tr-seg button").forEach((b) => (b.onclick = () => {
      this.metric = b.dataset.m;
      try { localStorage.setItem("openholter.trend", this.metric); } catch {}
      el.querySelectorAll("#tr-seg button").forEach((x) => x.classList.toggle("on", x === b));
      this.draw();
    }));
    const cv = $("#tr-cv");
    cv.addEventListener("mousemove", (e) => this.hover(e));
    cv.addEventListener("mouseleave", () => { $("#tooltip").style.display = "none"; });
    cv.addEventListener("click", (e) => { const p = this.nearest(e); if (p) location.hash = `#/recording/${p.id}`; });
    this.onResize = () => this.draw();
    window.addEventListener("resize", this.onResize);
    this.draw();
  },
  unmount() { if (this.onResize) window.removeEventListener("resize", this.onResize); },
  series() {
    if (this.metric === "posture") {
      return LYING.map((k) => ({ key: k, color: css(POSTURE[k].color), label: POSTURE[k].label,
        vals: this.points.map((p) => (p.ectopy_by_posture && p.ectopy_by_posture[k] ? p.ectopy_by_posture[k].share * 100 : null)) }))
        .filter((s) => s.vals.some((v) => v != null));
    }
    const m = TREND_METRICS[this.metric];
    return [{ key: this.metric, color: css(this.metric === "rmssd" || this.metric === "hr" ? "--hr" : "--system"), label: m.label, vals: this.points.map(m.get) }];
  },
  draw() {
    const cv = $("#tr-cv"); if (!cv) return;
    const { ctx, w, h } = setupCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    const m = TREND_METRICS[this.metric], ser = this.series();
    const pad = { l: 44, r: 14, t: 12, b: 26 };
    const xs = this.points.map((p) => p.start_wall_ns / 1e6);
    const x0 = Math.min(...xs), x1 = Math.max(...xs);
    const span = Math.max(x1 - x0, 86400e3);
    const X = (t) => pad.l + (xs.length === 1 ? 0.5 : (t - x0) / span) * (w - pad.l - pad.r);
    const all = ser.flatMap((s) => s.vals).filter((v) => v != null);
    const hiRaw = all.length ? Math.max(...all) : 1;
    const nice = (v) => { const p = 10 ** Math.floor(Math.log10(v || 1)); return Math.ceil(v / p * 1.15) * p; };
    const lo = 0, hi = this.metric === "hr" ? Math.ceil(Math.max(...all, 60) / 10) * 10 + 5 : nice(hiRaw);
    const yLo = this.metric === "hr" ? Math.floor(Math.min(...all, 50) / 10) * 10 - 5 : lo;
    const Y = (v) => pad.t + (1 - (v - yLo) / (hi - yLo)) * (h - pad.t - pad.b);
    this.X = X; this.Y = Y;
    // grid + axes
    ctx.font = "11px " + css("--mono"); ctx.fillStyle = css("--faint"); ctx.strokeStyle = css("--line"); ctx.lineWidth = 1;
    for (let i = 0; i <= 4; i++) {
      const v = yLo + ((hi - yLo) * i) / 4, y = Math.round(Y(v)) + 0.5;
      ctx.beginPath(); ctx.moveTo(pad.l, y); ctx.lineTo(w - pad.r, y); ctx.stroke();
      ctx.fillText(dec(v, m.digits && hi < 10 ? 1 : 0), 4, y + 4);
    }
    const labels = new Set();
    this.points.forEach((p, i) => {
      const d = new Date(xs[i]), key = d.toDateString();
      if (labels.has(key)) return; labels.add(key);
      const s = d.toLocaleDateString(LOCALE, { day: "numeric", month: "numeric" });
      ctx.fillText(s, Math.min(w - pad.r - 30, Math.max(pad.l - 10, X(xs[i]) - 14)), h - 8);
    });
    // series
    for (const s of ser) {
      ctx.strokeStyle = s.color; ctx.lineWidth = 2; ctx.lineJoin = "round"; ctx.globalAlpha = 0.85;
      ctx.beginPath(); let pen = false;
      s.vals.forEach((v, i) => { if (v == null) { pen = false; return; } const x = X(xs[i]), y = Y(v); pen ? ctx.lineTo(x, y) : ctx.moveTo(x, y); pen = true; });
      ctx.stroke(); ctx.globalAlpha = 1;
      s.vals.forEach((v, i) => {
        if (v == null) return;
        ctx.fillStyle = s.color; ctx.beginPath(); ctx.arc(X(xs[i]), Y(v), 4.5, 0, Math.PI * 2); ctx.fill();
        ctx.strokeStyle = css("--panel-solid"); ctx.lineWidth = 2; ctx.stroke();
      });
    }
    // symptom markers under the dots
    this.points.forEach((p, i) => {
      if (!p.symptoms) return;
      // a magenta dot and the count: the heart means heart rate only
      const x = X(xs[i]);
      ctx.fillStyle = css("--sym"); ctx.font = "10px " + css("--font");
      ctx.beginPath(); ctx.arc(x - 6, h - pad.b - 2, 3, 0, Math.PI * 2); ctx.fill();
      ctx.fillText(`${p.symptoms}`, x - 1, h - pad.b + 2);
    });
    // summary + legend
    const main = ser[0];
    const last = main ? [...main.vals].reverse().find((v) => v != null) : null;
    const vals = main ? main.vals.filter((v) => v != null) : [];
    const avg = vals.length ? vals.reduce((a, b) => a + b, 0) / vals.length : null;
    const f = (v) => (v == null ? "–" : dec(v, m.digits));
    $("#tr-sum").textContent = this.metric === "posture" ? t("{0} tallennetta", this.points.length) : t("viimeisin {0} {1} · keskiarvo {2} · {3} tallennetta", f(last), m.unit, f(avg), this.points.length);
    $("#tr-legend").innerHTML = this.metric === "posture"
      ? ser.map((s) => `<span><i style="background:${s.color}"></i>${s.label}</span>`).join("") + `<span class="faint">${t("lisälyöntien osuus lyönneistä kussakin asennossa")}</span>`
      : `<span class="faint">${m.unit}. ${t("Klikkaa pistettä avataksesi tallenteen.")}</span>`;
  },
  nearest(e) {
    const cv = $("#tr-cv"), r = cv.getBoundingClientRect(), x = e.clientX - r.left;
    let best = null, bd = 1e9;
    this.points.forEach((p) => { const d = Math.abs(this.X(p.start_wall_ns / 1e6) - x); if (d < bd) { bd = d; best = p; } });
    return bd < 30 ? best : null;
  },
  hover(e) {
    const p = this.nearest(e), tip = $("#tooltip");
    if (!p) { tip.style.display = "none"; return; }
    const m = TREND_METRICS[this.metric], ser = this.series(), i = this.points.indexOf(p);
    const d = new Date(p.start_wall_ns / 1e6);
    const rows = ser.map((s) => `${this.metric === "posture" ? `<i class="sw" style="background:${s.color}"></i>${s.label} ` : ""}<b>${s.vals[i] == null ? "–" : dec(s.vals[i], m.digits)}</b> ${m.unit}`);
    tip.innerHTML = `<span class="t">${d.toLocaleDateString(LOCALE, { weekday: "short", day: "numeric", month: "numeric" })} ${fmt.clock(d.getTime())} · ${fmt.dur(p.duration_s)}</span><br>${rows.join("<br>")}${p.symptoms ? `<br><span class="sym-dot"></span> ${t("{0} oiremerkintää", p.symptoms)}` : ""}`;
    tip.style.display = "block";
    tip.style.left = `${Math.min(e.clientX + 14, window.innerWidth - 220)}px`;
    tip.style.top = `${e.clientY + 14}px`;
  },
};

// ------------------------------------------------------------------ recordings list

function sparkSvg(vals, w = 300, h = 54) {
  const pts = (vals || []).map((v, i) => [i, v]).filter((p) => p[1] != null);
  if (pts.length < 2) return `<svg viewBox="0 0 ${w} ${h}"></svg>`;
  const ys = pts.map((p) => p[1]);
  const lo = Math.min(...ys) - 3, hi = Math.max(...ys) + 3, n = vals.length - 1;
  const X = (i) => (i / n) * w, Y = (v) => h - 4 - ((v - lo) / (hi - lo)) * (h - 8);
  const d = pts.map((p, i) => `${i ? "L" : "M"}${X(p[0]).toFixed(1)},${Y(p[1]).toFixed(1)}`).join("");
  const area = `${d}L${X(pts[pts.length - 1][0]).toFixed(1)},${h}L${X(pts[0][0]).toFixed(1)},${h}Z`;
  const id = "sg" + Math.random().toString(36).slice(2, 8);
  return `<svg viewBox="0 0 ${w} ${h}" preserveAspectRatio="none">
    <defs><linearGradient id="${id}" x1="0" x2="0" y1="0" y2="1"><stop offset="0" style="stop-color: rgba(var(--hr-rgb), .35)"/><stop offset="1" style="stop-color: rgba(var(--hr-rgb), 0)"/></linearGradient></defs>
    <path d="${area}" fill="url(#${id})"/><path d="${d}" fill="none" style="stroke: var(--hr)" stroke-width="1.6" vector-effect="non-scaling-stroke"/></svg>`;
}

function qualityChip(score) {
  if (score == null) return "";
  const c = score > 0.9 ? "--good" : score > 0.7 ? "--fair" : "--poor";
  return `<span class="chip"><span class="sw" style="background:var(${c})"></span>${t("Laatu")} <b>${fmt.pct(score)} %</b></span>`;
}

function analysisChip(an) {
  const at = an.scheduled_at ? an.scheduled_at.replace(":", ".") : "";
  const txt = { pending: an.scheduled_at === "end" ? t("Analyysi pian") : t("Analyysi klo {0}", at), queued: t("Analyysi jonossa"), running: t("Analysoidaan {0} %", Math.round((an.progress || 0) * 100)),
    done: t("Analysoitu"), error: t("Analyysivirhe") }[an.state];
  if (!txt) return "";
  const c = an.state === "done" ? "--muted" : an.state === "error" ? "--poor" : "--fair"; // green is for good signal only
  return `<span class="chip"><span class="sw" style="background:var(${c})"></span>${txt}</span>`;
}

const DOWNLOAD_SVG = `<svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M12 15V3"/><path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4"/><path d="m7 10 5 5 5-5"/></svg>`;

const FOLDER_SVG = `<svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M20 20a2 2 0 0 0 2-2V8a2 2 0 0 0-2-2h-7.9a2 2 0 0 1-1.69-.9L9.6 3.9A2 2 0 0 0 7.93 3H4a2 2 0 0 0-2 2v13a2 2 0 0 0 2 2Z"/></svg>`;
const RECORDING_FILE = /^(meta\.json|phone\.jsonl|recorder\.jsonl|chunk-\d{4,}\.rec\.gz)$/;

// A recording made with another recorder (the phone, the ESP32 band unit) arrives as a zip or a
// folder: the Import buttons, or dropped anywhere in the app. A folder may hold one recording, one
// nested once more, or several; the server finds them and reads each one's id from its meta.json.
const Importer = {
  busy: false,
  button() {
    return `<span class="import-btns"><button class="btn import-btn" data-import="zip">${DOWNLOAD_SVG}<span class="lbl">${t("Tuo tallenne")}</span></button>`
      + `<button class="btn import-btn" data-import="dir" title="${t("Tallennekansio tai kansio, jossa on useita tallenteita")}">${FOLDER_SVG}<span>${t("Tuo kansio")}</span></button></span>`;
  },
  bind(root) {
    root.querySelectorAll("[data-import]").forEach((b) => {
      b.disabled = this.busy;
      b.onclick = () => this.picker(b.dataset.import).click();
    });
  },
  // File inputs kept in the page: Safari does not report the choice from an input that is not
  // in the document, so a throwaway input made on each click did nothing there.
  picker(kind) {
    const id = kind === "dir" ? "import-dir" : "import-file";
    let input = document.getElementById(id);
    if (!input) {
      input = document.createElement("input");
      input.type = "file"; input.id = id; input.hidden = true; input.multiple = true;
      if (kind === "dir") input.webkitdirectory = true; else input.accept = ".zip,application/zip";
      input.onchange = () => {
        const items = [...input.files].map((f) => ({ file: f, path: f.webkitRelativePath || f.name }));
        input.value = "";
        this.run(items);
      };
      document.body.appendChild(input);
    }
    return input;
  },
  label(text) { document.querySelectorAll("[data-import] .lbl").forEach((s) => (s.textContent = text)); },
  async post(url, body, type) {
    const r = await fetch(url, { method: "POST", headers: { "Content-Type": type }, body });
    const j = await r.json().catch(() => ({}));
    if (!r.ok) throw Object.assign(new Error(j.detail || r.status), { info: j });
    return j;
  },
  async run(items) {
    if (this.busy || !items.length) return;
    const zips = items.filter((i) => /\.zip$/i.test(i.file.name));
    const loose = items.filter((i) => RECORDING_FILE.test(i.file.name));
    this.busy = true;
    document.querySelectorAll("[data-import]").forEach((b) => (b.disabled = true));
    this.label(t("Tuodaan…"));
    const results = [], failed = [];
    const take = async (job) => {
      try { results.push(...(await job()).results); }
      catch (e) { failed.push(e.info && e.info.error ? e.info : { error: "network" }); }
    };
    for (const z of zips) await take(() => this.post("/api/import", z.file, "application/zip"));
    if (loose.length) {
      const batch = [...crypto.getRandomValues(new Uint8Array(8))].map((x) => x.toString(16).padStart(2, "0")).join("");
      await take(async () => {
        for (let i = 0; i < loose.length; i++) {
          this.label(t("Tuodaan… {0}/{1}", i + 1, loose.length));
          const q = `batch=${batch}&path=${encodeURIComponent(loose[i].path)}`;
          await this.post(`/api/import/file?${q}`, loose[i].file, "application/octet-stream");
        }
        return this.post(`/api/import/commit?batch=${batch}`, "", "application/json");
      });
    }
    if (!zips.length && !loose.length) failed.push({ error: "empty" });
    this.busy = false;
    this.label(t("Tuo tallenne"));
    document.querySelectorAll("[data-import]").forEach((b) => (b.disabled = false));
    const done = results.filter((r) => r.status === "imported").map((r) => r.id);
    const had = results.filter((r) => r.status === "exists");
    failed.push(...results.filter((r) => r.status === "error"));
    this.tell(done, had, failed);
    if (done.length && current === RecordingsPage) { RecordingsPage.fresh = done; await RecordingsPage.mount($("#view")); }
  },
  reason(p) {
    return {
      not_zip: t("tiedosto ei ole ZIP-tiedosto"),
      empty: t("tallennetta ei löytynyt"),
      running: t("tallennus on yhä käynnissä tallentimessa"),
      damaged: t("ZIP-tiedosto on vioittunut tai keskeneräinen"),
      missing: t("tallenteesta puuttuu tiedostoja"),
      network: t("yhteys sovellukseen katkesi"),
    }[p.error] || t("tuntematon virhe");
  },
  // one summary for the whole import: "Tuotiin 3, 1 oli jo tallenteissa, 1 epäonnistui: syy"
  tell(done, had, failed) {
    const open = (id) => ({ label: t("Avaa"), run: () => { location.hash = id ? `#/recording/${id}` : "#/recordings"; } });
    const away = current !== RecordingsPage;
    if (!had.length && !failed.length) {
      return toast(done.length === 1 ? t("Tallenne tuotu") : t("{0} tallennetta tuotu", done.length),
        away ? open(done.length === 1 ? done[0] : null) : undefined);
    }
    if (!done.length && !failed.length && had.length === 1) return toast(esc(t("Tallenne on jo tuotu.")), had[0].id ? open(had[0].id) : undefined);
    if (!done.length && !had.length) return toast(esc(t("Tuonti epäonnistui: {0}.", this.reason(failed[0]))));
    const parts = [];
    if (done.length) parts.push(t("Tuotiin {0}", done.length));
    if (had.length) parts.push(t("{0} oli jo tallenteissa", had.length));
    if (failed.length) parts.push(t("{0} epäonnistui: {1}", failed.length, this.reason(failed[0])));
    const msg = parts.join(", ");
    toast(esc(msg.charAt(0).toUpperCase() + msg.slice(1)), done.length && away ? open(done.length === 1 ? done[0] : null) : undefined);
  },
  // Drag and drop, anywhere in the app. A drop is always taken here: a file let through would make
  // the browser leave the app and open the file instead.
  depth: 0,
  hasFiles(e) { return e.dataTransfer && [...e.dataTransfer.types].includes("Files"); },
  overlay(on) {
    let el = document.getElementById("drop-cover");
    if (on && !el) {
      el = document.createElement("div");
      el.id = "drop-cover";
      el.innerHTML = `<div class="drop-card">${DOWNLOAD_SVG}<div class="big">${t("Pudota tallenteen ZIP-tiedosto tai kansio tähän")}</div><div class="sub">${t("Tallentimella tehty tallenne")}</div></div>`;
      document.body.appendChild(el);
    } else if (!on && el) el.remove();
  },
  // the dropped files and folders, folders walked through; entries must be taken during the drop event
  async dropped(entries, files) {
    if (!entries.length) return files.map((f) => ({ file: f, path: f.name }));
    const out = [];
    const walk = async (en) => {
      if (en.isFile) {
        if (!/\.zip$/i.test(en.name) && !RECORDING_FILE.test(en.name)) return;
        const f = await new Promise((ok, no) => en.file(ok, no));
        out.push({ file: f, path: en.fullPath.replace(/^\/+/, "") });
      } else if (en.isDirectory) {
        const reader = en.createReader();
        for (;;) {
          const batch = await new Promise((ok, no) => reader.readEntries(ok, no));
          if (!batch.length) break;
          for (const c of batch) await walk(c);
        }
      }
    };
    for (const en of entries) await walk(en);
    return out;
  },
  init() {
    window.addEventListener("dragenter", (e) => { if (!this.hasFiles(e)) return; e.preventDefault(); this.depth++; this.overlay(true); });
    window.addEventListener("dragover", (e) => { if (!this.hasFiles(e)) return; e.preventDefault(); e.dataTransfer.dropEffect = this.busy ? "none" : "copy"; });
    window.addEventListener("dragleave", (e) => { if (!this.hasFiles(e)) return; if (--this.depth <= 0) { this.depth = 0; this.overlay(false); } });
    window.addEventListener("drop", (e) => {
      if (!this.hasFiles(e)) return;
      e.preventDefault(); this.depth = 0; this.overlay(false);
      if (this.busy) return;
      const entries = [...e.dataTransfer.items].map((i) => (i.webkitGetAsEntry ? i.webkitGetAsEntry() : null)).filter(Boolean);
      this.dropped(entries, [...e.dataTransfer.files]).then((items) => (items.length ? this.run(items) : this.tell([], [], [{ error: "empty" }])));
    });
  },
};

const RecordingsPage = {
  fresh: [],
  async mount(el) {
    el.innerHTML = `<div class="page-head fade-in"><div><h1>${t("Tallenteet")}</h1><div class="sub">${t("Uusin ensin.")}</div></div><span class="spacer"></span>${Importer.button()}</div>
      <section class="card trend fade-in" id="tr"></section>
      <div id="nl" class="grid nights"></div>`;
    Importer.bind(el);
    api("/api/trends").then((pts) => { if ($("#tr")) Trend.mount($("#tr"), pts); }).catch(() => { if ($("#tr")) $("#tr").remove(); });
    let list;
    try { list = await api("/api/sessions"); } catch (e) { if ($("#nl")) $("#nl").innerHTML = `<div class="hint">${t("Lataus epäonnistui: {0}", esc(e.message))}</div>`; return; }
    if (!$("#nl")) return; // navigated away while loading
    if (!list.length) {
      $("#nl").outerHTML = `<div class="card empty-state"><div class="big">${t("Ei vielä tallenteita")}</div>${t("Tallennus alkaa automaattisesti, kun puet vyön.")}
        <div style="margin-top:6px">${t("Tallentimella tehdyn tallenteen voi tuoda tänne ZIP-tiedostona tai kansiona.")}</div><div style="margin-top:16px">${Importer.button()}</div></div>`;
      Importer.bind(el);
      return;
    }
    $("#nl").innerHTML = list.map(({ meta: m, summary: s, analysis: an }, i) => {
      const t0 = m.started_wall_ns / 1e6;
      const t1 = m.ended_wall_ns ? m.ended_wall_ns / 1e6 : Date.now();
      const day = fmt.dayTitle(t0);
      const live = m.state === "recording";
      return `<a class="card night fade-in${this.fresh.includes(m.id) ? " fresh" : ""}" style="animation-delay:${i * 40}ms" href="#/recording/${esc(m.id)}">
        <div><div class="wd">${esc(day.wd)}</div><div class="date">${esc(day.date)}</div>
        <div class="time">${fmt.range(t0, t1, live)}${clockNote(m.recorder)} · ${fmt.dur((t1 - t0) / 1000)}${demoNote(m)}</div></div>
        ${s ? sparkSvg(s.hr_spark) : `<div class="hint" style="height:54px;display:grid;place-items:center">${t("Yhteenveto lasketaan, kun tallenne päättyy.")}</div>`}
        <div class="chips">
          ${live ? `<span class="chip live"><span class="sw" style="background:var(--rec)"></span>${t("Tallentaa nyt")}</span>` : ""}
          ${s && s.hr_mean ? `<span class="chip">${t("Syke")} <b>${Math.round(s.hr_mean)}</b> (${s.hr_min}–${s.hr_max})</span>` : ""}
          ${s ? qualityChip(s.quality_score) : ""}
          ${s && s.disconnects ? `<span class="chip">${t("Katkoja")} <b>${s.disconnects}</b></span>` : ""}
          ${an && an.hrv_rmssd != null ? `<span class="chip">RMSSD <b>${Math.round(an.hrv_rmssd)}</b> ms</span>` : ""}
          ${an ? analysisChip(an) : ""}
          ${m.device && /SIM/.test(m.device.name || "") ? `<span class="chip">${t("simuloitu")}</span>` : ""}
        </div></a>`;
    }).join("");
    if (this.fresh.length) {
      this.fresh = [];
      setTimeout(() => el.querySelectorAll(".night.fresh").forEach((c) => c.classList.add("faded")), 2000);
    }
  },
  unmount() { Trend.unmount(); },
};

// ------------------------------------------------------------------ recording view

function postureClasses(p) {
  if (p.calibrated) return p.classes;
  // Uncalibrated: split the roll angle into four 90° sectors, centred on the most common angle.
  const hist = new Array(36).fill(0);
  p.roll.forEach((r, i) => { if (r != null && !p.upright[i]) hist[Math.floor(((r + 360) % 360) / 10)]++; });
  const peak = hist.indexOf(Math.max(...hist)) * 10 + 5;
  return p.roll.map((r, i) => (r == null ? null : p.upright[i] ? "upright" : "ABCD"[Math.floor((((r - peak + 45) % 360) + 360) % 360 / 90)]));
}

function postureLegend(p, classes) {
  if (p.calibrated) {
    const sec = p.seconds, lying = LYING.reduce((a, k) => a + sec[k], 0) || 1;
    return [...LYING, "upright", "moving"].filter((k) => sec[k] > 0).map((k) =>
      `<span><i style="background:var(${POSTURE[k].color})"></i>${POSTURE[k].label} <span class="faint">${fmt.dur(sec[k])}${LYING.includes(k) ? ` · ${Math.round((sec[k] / lying) * 100)} %` : ""}</span></span>`).join("");
  }
  const counts = {}; let total = 0;
  classes.forEach((c) => { if (c) { counts[c] = (counts[c] || 0) + 1; total++; } });
  return ["A", "B", "C", "D", "upright"].map((k) =>
    `<span><i style="background:var(${POSTURE[k].color})"></i>${POSTURE[k].label} <span class="faint">${Math.round(((counts[k] || 0) / (total || 1)) * 100)} %</span></span>`).join("");
}

const CAL_HOW = { default: "", chosen: t("valittu tälle tallenteelle"), auto: t("uusin ennen tallennetta"), later: t("lähin (tehty tallenteen jälkeen)") };

function calSource(src) {
  if (!src || src === "live") return t("Live-kalibrointi");
  if (src.startsWith("session:")) return t("merkitty tallenteesta {0}", calLabel(src.slice(8), true));
  return src;
}

class RecordingView {
  constructor(el, id, startAt = null) {
    this.el = el; this.id = id; this.startAt = startAt; this.cache = new Map(); this.span = 10; this.t = 0;
    this.playing = false; this.speed = 1; this.stopAt = true; this.slowAt = false; this.gain = 1;
  }

  async mount() {
    this.el.innerHTML = `<div class="hint">${t("Ladataan…")}</div>`;
    const W = Math.max(400, Math.min(2400, Math.round(this.el.clientWidth - 120)));
    try { this.d = await api(`/api/sessions/${encodeURIComponent(this.id)}?points=${W}`); }
    catch (e) { this.el.innerHTML = `<a class="back" href="#/recordings">← ${t("Tallenteet")}</a><div class="hint">${t("Tallennetta ei voitu ladata ({0}).", esc(e.message))}</div>`; return; }
    this.prepare();
    const d = this.d, m = d.meta, s = d.summary;
    const day = fmt.dayTitle(this.t0);
    const live = m.state === "recording";
    const gapTotal = d.gaps.reduce((a, g) => a + g[1] - g[0], 0);

    this.el.innerHTML = `
      <a class="back" href="#/recordings">← ${t("Tallenteet")}</a>
      <div class="page-head fade-in"><div>
        <h1 style="text-transform:capitalize">${esc(day.wd)} ${esc(day.date)}</h1>
        <div class="sub">${live ? fmt.clock(this.t0) + " – " + t("käynnissä") : fmt.range(this.t0, this.t0 + this.dur * 1000)}${clockNote(m.recorder)} · ${esc(m.device?.name || "")}${demoNote(m)}${recordedOn(m.recorder)}${m.end_reason ? ` · ${t("päättyi: {0}", esc(endReason(m.end_reason)))}` : ""}</div>
      </div></div>
      <div class="btn-row rec-actions fade-in">
        <button class="btn sm" id="nv-run" disabled title="${t("Analyysi tunnistaa lisälyönnit EKG:stä (VES/SVES) ja laskee ne asennoittain, sekä sykkeen ja sykevälivaihtelun.")}">${icon("scan")}<span>${t("Analysoi nyt")}</span></button>
        <a class="btn sm" id="nv-viewer" href="#/viewer/${encodeURIComponent(this.id)}" title="${t("Koko tallenne yhdellä näytöllä")}">${icon("beat")}${t("Tarkastele EKG:tä")}</a>
        <button class="btn sm" id="nv-pdf" ${live ? `disabled title="${t("Raportin voi tehdä, kun tallennus on päättynyt")}"` : ""}>
          <svg viewBox="0 0 24 24" width="15" height="15" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M12 4v11m0 0-4-4m4 4 4-4M5 19h14"/></svg>${t("PDF-raportti")}</button>
        <button class="btn sm ghost-danger" id="nv-del" ${live ? `disabled title="${t("Lopeta tallennus ennen poistamista")}"` : ""}>
          <svg viewBox="0 0 24 24" width="15" height="15" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round"><path d="M4 7h16M10 11v6M14 11v6M6 7l1 12a2 2 0 0 0 2 2h6a2 2 0 0 0 2-2l1-12M9 7V4h6v3"/></svg>${t("Poista")}</button>
      </div>
      <div class="an-state" id="nv-anstate" hidden></div>
      ${this.resultTiles()}
      <div class="grid stats small fade-in">
        ${stat(t("Kesto"), fmt.dur(this.dur).replace(" min", "<small>min</small>").replace(" h", "<small>h</small>"), `${fmt.clock(this.t0)}–${fmt.clock(this.t0 + this.dur * 1000)}`, "system", "time")}
        ${stat(t("Tallennettu"), s ? `${fmt.pct(s.coverage, 1)}<small>%</small>` : "–", gapTotal > 1 ? t("katkoja {0}", fmt.dur(gapTotal)) : t("ei katkoja"), "system", "database")}
        ${stat(t("Signaalin laatu"), s ? `${fmt.pct(s.quality_score)}<small>%</small>` : "–", s ? t("heikkoa {0} %", fmt.pct((s.quality_windows.poor + s.quality_windows.none) / Math.max(1, Object.values(s.quality_windows).reduce((a, b) => a + b, 0)), 1)) : t("lasketaan lopuksi"), "system", "signal")}
        ${(() => {
          const e = d.analysis && d.analysis.result && d.analysis.result.ectopy;
          return e && e.method === "ecg" ? stat(t("Lyöntejä"), fmt.int(e.beats), t("EKG:n R-piikit"), "system", "hash") : stat(t("Lyöntejä"), s ? `${fmt.int(s.rr_count)}` : "–", t("vyön RR-välit"), "system", "hash");
        })()}
        ${stat(t("Yhteyskatkot"), String(Math.max(0, m.connections.length - 1)), t("{0} yhteysjaksoa", m.connections.length), "system", "gap")}
      </div>

      <section class="card fade-in" id="nv-an" hidden></section>

      <section class="card timeline fade-in">
        <div class="card-head"><span class="card-title">${t("Aikajana")}</span><span class="meta" id="nv-cursor"></span></div>
        <div class="track posture"><span class="lbl">${t("Asento")}</span><canvas id="nv-posture"></canvas></div>
        <div class="track hr"><span class="lbl">${t("Syke")}</span><canvas id="nv-hr"></canvas></div>
        <div class="track overview"><span class="lbl">${t("EKG")}</span><canvas id="nv-ov"></canvas></div>
        <div class="track axis"><canvas id="nv-axis"></canvas></div>
        <div class="legend">
          ${postureLegend(d.posture, this.classes)}
          <span><i style="background:repeating-linear-gradient(45deg,rgba(148,163,184,.35) 0 2px,transparent 2px 4px)"></i>${t("Ei dataa")}</span>
          <span><i style="background:var(--fair)"></i>${t("EKG: häiriö")}</span>
          <span><i style="background:var(--none)"></i>${t("EKG: ei kontaktia")}</span>
          ${d.posture.calibrated ? "" : `<span class="faint">${t("Kalibroimaton: asennot ovat ryhmiä A–D. Kalibroi Live-näkymässä tai merkitse asentoja alla.")}</span>`}
        </div>
        ${(d.posture.warnings || []).map((w) => `<div class="warn" style="margin:12px 20px 0">${esc(w)}</div>`).join("")}
      </section>

      <section class="card fade-in symcard" id="nv-sym"></section>

      <section class="card detail fade-in">
        <div class="card-head">
          <span class="card-title">${t("EKG")}</span>
          <span class="num" id="nv-dt" style="font-weight:600"></span>
          <span class="meta" id="nv-dmeta"></span>
          <div class="ect-nav" id="nv-enav" ${this.ectopics.length ? "" : "hidden"}>
            <button class="btn sm" id="nv-eprev" title="${t("Edellinen lisälyönti")}">‹</button>
            <span class="ect-count"><i></i><span id="nv-ecount">${t("Lisälyönnit {0}", this.ectopics.length)}</span></span>
            <button class="btn sm" id="nv-enext" title="${t("Seuraava lisälyönti")}">›</button>
          </div>
        </div>
        <canvas id="nv-detail"></canvas>
        <div class="foot">
          <button class="btn sm" id="nv-prev" title="${t("Taaksepäin")} (←)">‹</button>
          <button class="btn sm" id="nv-next" title="${t("Eteenpäin")} (→)">›</button>
          <div class="play-group">
            <button class="btn sm play" id="nv-play" title="${t("Toista")} (${t("välilyönti")})" aria-label="${t("Toista")}">${PLAY_SVG}</button>
            <div class="seg" id="nv-speeds" title="${t("Toistonopeus")}">${PLAY_SPEEDS.map((v) => `<button data-speed="${v}" class="${v === this.speed ? "on" : ""}">${v}×</button>`).join("")}</div>
            <label class="check" title="${t("Toisto pysähtyy lisälyöntiin ja oiremerkintään.")}"><input type="checkbox" id="nv-stopat" ${this.stopAt ? "checked" : ""}> ${t("Pysähdy havaintoon")}</label>
              <label class="check" title="${t("Toisto hidastuu 1×-nopeuteen {0} s ennen lisälyöntiä tai oiremerkintää ja {0} s sen jälkeen.", SLOW_S)}"><input type="checkbox" id="nv-slowat" ${this.slowAt ? "checked" : ""}> ${t("Hidasta havainnoissa")}</label>
          </div>
          <div class="seg" id="nv-spans">${[5, 10, 30, 60, 300, 900, 1800, 3600].map((v) => `<button data-span="${v}">${v < 60 ? v + " s" : v < 3600 ? v / 60 + " min" : v / 3600 + " h"}</button>`).join("")}</div>
          <span class="hint">${t("Vedä siirtääksesi, klikkaa aikajanaa hypätäksesi.")}</span>
        </div>
      </section>

      <section class="card fade-in calcard" id="nv-cal"></section>`;
    this.renderSymptoms();
    this.renderCal();
    this.renderAnalysis(d.analysis);
    $("#nv-pdf").onclick = (e) => downloadPdf(this.id, e.currentTarget);
    $("#nv-del").onclick = async () => {
      const label = `${day.wd} ${day.date}, ${fmt.range(this.t0, this.t0 + this.dur * 1000)} (${fmt.dur(this.dur)})`;
      if (await deleteRecording(this.id, label)) location.hash = "#/recordings";
    };

    // start the detail window at the first 10 s that contain good data, 30 min in
    // #/recording/<id>/<seconds> opens at that moment (centred); otherwise 30 min in
    this.t = this.startAt != null && isFinite(this.startAt)
      ? clamp(this.startAt - this.span / 2, 0, Math.max(0, this.dur - this.span))
      : Math.min(Math.max(0, this.dur - this.span), 1800);
    this.startAt = null;
    this.drawTimeline();
    this.loadOrientation(() => {
      const hint = this.el.querySelector(".detail .foot .hint");
      if (hint) hint.textContent += " " + t("Alareunan nuoli näyttää rintakehän suunnan jalkopäästä katsottuna: ylös selällään, alas vatsallaan, sivulle kyljellään.");
    });
    this.ovData = await this.fetchEcg(0, this.dur, $("#nv-ov").clientWidth);
    this.drawOverview();
    this.bind();
    this.setSpan(10);
  }

  // fields shared with the viewer, from the session payload in this.d
  prepare() {
    const d = this.d, m = d.meta;
    this.t0 = m.started_wall_ns / 1e6;
    this.dur = d.duration;
    this.classes = postureClasses(d.posture);
    const ar = d.analysis && d.analysis.result;
    const ectRes = ar && (ar.ectopy || ar.ectopy_rr);
    this.ect = ectRes || null;
    this.ectopics = ectRes ? ectRes.events.slice().sort((a, b) => a - b) : [];
    this.ectKinds = new Map((ectRes && ectRes.details || []).map((x) => [x.t, x]));
    this.ectFromEcg = !!(ectRes && ectRes.method === "ecg"); // ECG times are exact R peaks
    this.refined = new Map(); // RR-estimate time -> R peak found in the ECG (strap-RR fallback only)
    this.symptoms = (m.events || []).filter((e) => e.kind === "symptom" && e.wall_ns)
      .map((e) => ({ id: e.id, t: (e.wall_ns - m.started_wall_ns) / 1e9, note: e.note || "" }));
    this.marks = this.marks || [];
  }

  // facing direction per second (only with a calibration)
  loadOrientation(onLoad) {
    api(`/api/sessions/${encodeURIComponent(this.id)}/orientation`).then((o) => {
      if (this.dead || !o.calibrated) return;
      this.orient = o;
      if (onLoad) onLoad();
      this.drawDetail();
    }).catch(() => {});
  }

  unmount() {
    window.removeEventListener("keydown", this.onKey); window.removeEventListener("resize", this.onResize);
    clearTimeout(this._poll); this.dead = true;
    this.playing = false; cancelAnimationFrame(this._raf);
  }

  // ---------------------------------------------------------------- calibration card

  renderCal() {
    const p = this.d.posture, cals = this.d.calibrations || [];
    const cur = p.calibrated ? p.calibration : null;
    const chosen = cur && cur.how === "chosen" ? cur.id : "";
    const marking = !!this.marking;
    const have = new Set(this.marks.map((x) => x.posture));
    $("#nv-cal").innerHTML = `
      <div class="card-head"><span class="card-title">${t("Asennon kalibrointi")}</span>
        <span class="meta">${cur && cur.how === "default" ? (cur.flipped ? t("vakioakselit, vyö ylösalaisin") : t("vakioakselit"))
          : cur ? `${esc(calLabel(cur.id))} · ${esc(calSource(cur.source))} · ${esc(CAL_HOW[cur.how] || "")}` : t("ei kalibrointia")}</span></div>
      <div class="btn-row">
        <select id="nv-calsel" ${cals.length ? "" : "disabled"}>
          <option value="">${t("Automaattinen (uusin ennen tallennetta)")}</option>
          ${cals.map((c) => `<option value="${esc(c.id)}" ${c.id === chosen ? "selected" : ""}>${esc(calLabel(c.id))} · ${esc(calSource(c.source))}</option>`).join("")}
        </select>
        <button class="btn sm ${marking ? "primary" : ""}" id="nv-mark">${marking ? t("Lopeta merkintä") : t("Merkitse asentoja tästä tallenteesta")}</button>
      </div>
      ${marking ? `
        <p class="hint" style="margin:12px 0 8px">${t("Vedä <b>Asento</b>-raidalla jakso, jonka aikana tiedät olleesi tietyssä asennossa. Selällään ja vasen kylki tarvitaan, muut tarkentavat.")}</p>
        <div class="chips">${this.marks.map((x, i) => `<span class="chip"><i class="sw" style="background:var(${POSTURE[x.posture].color})"></i>${POSTURE[x.posture].label} <b class="num">${fmt.clock(this.t0 + x.start * 1000)}–${fmt.clock(this.t0 + x.end * 1000)}</b><button class="chip-x" data-rm="${i}" aria-label="${t("Poista")}">✕</button></span>`).join("") || `<span class="faint">${t("Ei merkintöjä vielä.")}</span>`}</div>
        <div class="btn-row" style="margin-top:12px"><button class="btn primary sm" id="nv-mkcal" ${have.has("supine") && have.has("left") ? "" : "disabled"}>${t("Luo kalibrointi merkinnöistä")}</button>
          <span class="hint" id="nv-markerr"></span></div>` : ""}`;
    $("#nv-calsel").onchange = async (e) => {
      await api(`/api/sessions/${encodeURIComponent(this.id)}/calibration`, { method: "PUT", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ calibration_id: e.target.value || null }) });
      this.reload();
    };
    $("#nv-mark").onclick = () => { this.marking = !this.marking; this.renderCal(); this.drawTimeline(); };
    this.el.querySelectorAll("[data-rm]").forEach((b) => (b.onclick = () => { this.marks.splice(+b.dataset.rm, 1); this.renderCal(); this.drawTimeline(); }));
    const mk = $("#nv-mkcal");
    if (mk) mk.onclick = async () => {
      const r = await fetch(`/api/sessions/${encodeURIComponent(this.id)}/calibration-from-segments`, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ segments: this.marks }) });
      const j = await r.json();
      if (!r.ok) { $("#nv-markerr").textContent = j.detail || t("Epäonnistui"); return; }
      this.marking = false; this.marks = [];
      this.reload();
    };
  }

  async reload() {
    const y = window.scrollY;
    this.cache.clear();
    this.unmount(); // drop window listeners; mount() binds fresh ones
    this.dead = false;
    await this.mount();
    window.scrollTo(0, y);
  }

  askPosture(ev, a, b) {
    const pop = document.createElement("div");
    pop.className = "popover";
    pop.innerHTML = `<div class="hint" style="margin-bottom:6px">${t("{0}–{1} oli:", fmt.clock(this.t0 + a * 1000), fmt.clock(this.t0 + b * 1000))}</div>` +
      LYING.map((k) => `<button class="btn sm" data-p="${k}"><i class="sw" style="background:var(${POSTURE[k].color})"></i>${POSTURE[k].label}</button>`).join("") +
      `<button class="btn sm" data-p="">${t("Peru")}</button>`;
    pop.style.left = `${Math.min(ev.clientX, window.innerWidth - 220)}px`;
    pop.style.top = `${ev.clientY + 12}px`;
    document.body.appendChild(pop);
    const done = (k) => { pop.remove(); this.pending = null; if (k) this.marks.push({ posture: k, start: a, end: b }); this.renderCal(); this.drawTimeline(); };
    pop.querySelectorAll("[data-p]").forEach((x) => (x.onclick = () => done(x.dataset.p)));
    setTimeout(() => document.addEventListener("pointerdown", function out(e) { if (!pop.contains(e.target)) { document.removeEventListener("pointerdown", out); if (pop.isConnected) done(""); } }), 0);
  }

  // ---------------------------------------------------------------- analysis card

  // the analysis results on top: dimmed with "–" until the recording has been analysed
  resultTiles() {
    const d = this.d, s = d.summary, r = d.analysis && d.analysis.result;
    const e = r && (r.ectopy || r.ectopy_rr);
    // without results: dimmed "analysoimatta", or while the analysis runs "–" breathes over "analysoidaan"
    const st = d.analysis && d.analysis.status, busy = !!st && (st.state === "queued" || st.state === "running");
    const wait = (html) => (e ? html : html.replace('class="tile stat', `class="tile stat an-wait ${busy ? "pend" : "wait"}`));
    const sub = e ? null : busy ? t("analysoidaan") : t("analysoimatta");
    const hours = rateHours(e, this.dur * (s && s.coverage != null ? s.coverage : 1));
    const share = e && e.share != null ? (e.share * 100 === 0 ? "0" : dec(e.share * 100, e.share * 100 < 0.1 ? 2 : 1)) : null;
    const perH = (n) => (n == null ? "–" : dec(n / hours, n / hours < 10 ? 1 : 0));
    const ecg = e && e.method === "ecg";
    // the common 24 h Holter reference (VES over 10 % of beats) is shown only on day-long recordings:
    // a short one says little about a whole day. A neutral note, not a verdict or a colour.
    const vesHigh = ecg && e.beats > 0 && e.ves / e.beats > 0.1 && hours >= 20;
    const rv = (ecg && e.review) || {};
    const vesSub = sub || (ecg ? reviewSub(e.ves, rv.ves, rv.all) + (vesHigh ? ` · <a href="#/about/lisalyonnit">${t("runsaasti, näytä lääkärille")}</a>` : "") : t("vain EKG-analyysista"));
    return `<div class="grid stats results fade-in">
        ${wait(stat(t("Lisälyönnit"), share != null ? `${share}<small>%</small>` : "–", sub || (ecg ? reviewSub(e.count || 0, rv.all) : t("{0} kpl", fmt.int(e.count || 0))), "heart", "heartPulse", reviewTip(rv.all)))}
        ${wait(stat("VES / h", ecg ? perH(e.ves) : "–", vesSub, "heart", "dot:--ves", reviewTip(rv.ves)))}
        ${wait(stat("SVES / h", ecg ? perH(e.sves) : "–", sub || (ecg ? reviewSub(e.sves, rv.sves, rv.all) : t("vain EKG-analyysista")), "heart", "dot:--sves", reviewTip(rv.sves)))}
        ${stat(t("Keskisyke"), s && s.hr_mean ? `${Math.round(s.hr_mean)}<small>bpm</small>` : "–", s && s.hr_min ? t("vaihteluväli {0}–{1}", s.hr_min, s.hr_max) : "", "heart", "heart")}
      </div>`;
  }

  renderAnalysis(a) {
    if (this.dead) return;
    const st = a.status, res = a.result;
    const busy = st.state === "queued" || st.state === "running";
    const canRun = st.state !== "recording" && !busy;
    for (const tile of document.querySelectorAll(".results .an-wait")) {
      tile.classList.toggle("wait", !busy); tile.classList.toggle("pend", busy);
      $(".s", tile).textContent = busy ? t("analysoidaan") : t("analysoimatta");
    }
    const btn = $("#nv-run");
    btn.disabled = !canRun;
    btn.classList.toggle("primary", !res && canRun);
    // "Analysoidaan…" is said once, on the status line: the button keeps its own name, disabled
    $("span", btn).textContent = busy ? t("Analysoi") : res ? t("Analysoi uudelleen") : t("Analysoi nyt"); // the icon stays
    btn.onclick = async () => {
      btn.disabled = true; $("span", btn).textContent = t("Analysoi");
      await api(`/api/sessions/${encodeURIComponent(this.id)}/analyze`, { method: "POST" });
      this.pollAnalysis(true);
    };
    // one status line only while there is no finished analysis (or it is out of date or failed)
    const at = st.scheduled_at && st.scheduled_at !== "end" ? st.scheduled_at.replace(":", LANG === "fi" ? "." : ":") : null;
    const when = st.state === "recording" || st.deferred === "recording" ? t("ajetaan, kun käynnissä oleva tallennus päättyy")
      : st.scheduled_at === "end" ? t("ajetaan pian") : at ? t("ajetaan klo {0}", at) : t("aloita Analysoi nyt -painikkeesta");
    const prog = Math.round((st.progress || 0.03) * 100);
    const line = busy ? [`${t("Analysoidaan…")}<div class="progress"><i style="width:${prog}%"></i></div><span class="pct num">${prog} %</span>`, "busy"]
      : st.state === "error" ? [esc(t("Analyysi epäonnistui: {0}", st.error || "")), "err"]
      : !res ? [`${t("Analysoimatta")} · ${esc(when)}`, ""] : null;
    const row = $("#nv-anstate");
    row.hidden = !line;
    if (busy && row.classList.contains("busy") && $(".progress i", row)) {
      // update in place: rebuilding the bar on every poll would restart its sheen
      $(".progress i", row).style.width = `${prog}%`;
      $(".pct", row).textContent = `${prog} %`;
    } else if (line) { row.className = `an-state ${line[1]}`; row.innerHTML = line[0]; }
    const card = $("#nv-an");
    card.hidden = !res;
    if (res) {
      const created = res.created_at ? Date.parse(res.created_at) : null;
      card.innerHTML = `<div class="card-head"><span class="card-title">${t("Analyysi")}</span>
          ${created ? `<span class="meta">${t("Analysoitu")} ${new Date(created).toLocaleDateString(LOCALE, { day: "numeric", month: "numeric" })} ${fmt.clock(created)}</span>` : ""}</div>
        ${this.resultHtml(res)}`;
      if (res.hrv) this.drawHrv(res);
      this.loadRespSummary();
    }
    if (busy) this.pollAnalysis(false);
  }

  pollAnalysis(now) {
    clearTimeout(this._poll);
    this._poll = setTimeout(async () => {
      if (this.dead) return;
      const a = await api(`/api/sessions/${encodeURIComponent(this.id)}/analysis`);
      const wasBusy = this._busy;
      this._busy = a.status.state === "queued" || a.status.state === "running";
      if (wasBusy && !this._busy && a.status.state === "done") { this.reload(); return; }
      this.renderAnalysis(a);
    }, now ? 300 : 1200);
    this._busy = true;
  }

  // Irregular rhythm that fits atrial fibrillation: a plain notice with the episodes, what to do
  // with them and when to call for help. Not an alarm: the detector is often wrong (Methods page).
  afNoteHtml(ect) {
    const eps = (ect && ect.method === "ecg" && ect.af_episodes) || [];
    if (!eps.length) return "";
    const links = eps.slice(0, 8).map((e) => `<a href="#/viewer/${encodeURIComponent(this.id)}/${Math.round(e.start + 5)}">${fmt.clock(this.t0 + e.start * 1000)} (${fmt.dur(e.duration_s)})</a>`).join(", ")
      + (eps.length > 8 ? ` ${t("ja {0} muuta", eps.length - 8)}` : "");
    return `<div class="warn af-note" role="note">
        <b>${eps.length === 1 ? t("Tallenteessa on jakso, joka sopii eteisvärinään.") : t("Tallenteessa on {0} jaksoa, jotka sopivat eteisvärinään.", eps.length)}</b>
        ${t("Tämä ei ole diagnoosi: tunnistus erehtyy usein, ja osa tällaisista jaksoista on häiriötä tai tiheitä lisälyöntejä. Näytä jaksot lääkärille, esimerkiksi PDF-raportin avulla.")}
        <div class="af-eps">${t("Jaksot:")} ${links}</div>
        <div class="af-help">${t("Jos sinulla on nyt rintakipua, voimakasta hengenahdistusta, pyörtymistä tai aivohalvauksen oireita, soita 112. Muuten neuvoa saa Päivystysavusta numerosta 116117.")}</div>
      </div>`;
  }

  resultHtml(r) {
    const p = r.posture || {}, hrv = r.hrv || {}, hp = r.hr_by_posture || {}, hb = hrv.by_posture || {};
    const ect = r.ectopy || r.ectopy_rr || {}, eb = ect.by_posture || {};
    const fromEcg = ect.method === "ecg";
    // small shares stay visible: 0,01 % rather than 0,0 %
    const pct = (x) => {
      if (x == null) return "–";
      const v = x * 100;
      if (v === 0) return "0 %";
      return `${dec(v, v < 0.1 ? 2 : 1)} %`;
    };
    const rate = (x) => (x == null ? "–" : x === 0 ? "0" : dec(x, x < 10 ? 1 : 0));
    const sec = p.seconds || {};
    const lying = LYING.reduce((a, k) => a + (sec[k] || 0), 0) || 1;
    // every class that has time or ectopics, so the rows add up to the total
    const rows = p.calibrated ? [...LYING, "upright", "moving", "unknown"].filter((k) => (sec[k] || 0) > 0 || (eb[k] && eb[k].count)) : [];
    const sumRows = rows.reduce((a, k) => a + (eb[k] ? eb[k].count : 0), 0);
    const bar = rows.filter((k) => LYING.includes(k)).map((k) => `<i style="width:${((sec[k] / lying) * 100).toFixed(2)}%;background:var(${POSTURE[k].color})" title="${POSTURE[k].label}"></i>`).join("");
    return `${this.afNoteHtml(ect)}
      <div class="grid an-grid">
        <div class="an-wide ect-sum">
          <div><div class="an-k">${t("Lisälyönnit")} ${fromEcg ? `(${t("EKG")})` : `(${t("RR-arvio")})`} ${infoLink("lisalyonnit")}</div><div class="an-big"><span class="num">${ect.count != null ? fmt.int(ect.count) : "–"}</span><small>${t("kpl")}</small></div></div>
          ${fromEcg ? `<div><div class="an-k">VES / SVES</div><div class="an-big"><span class="num">${ect.ves} / ${ect.sves}</span></div></div>
          <div><div class="an-k">${t("Pareja")}</div><div class="an-big"><span class="num">${ect.couplets || 0}</span></div></div>` : ""}
          <div><div class="an-k">${t("Osuus lyönneistä")}</div><div class="an-big"><span class="num">${pct(ect.share)}</span></div></div>
          <div><div class="an-k">${t("Bigeminiajaksot")}</div><div class="an-big"><span class="num">${ect.bigeminy_runs ?? "–"}</span></div></div>
          ${fromEcg && ect.runs ? `<div><div class="an-k">${t("Sarjat (≥3)")}</div><div class="an-big"><span class="num">${ect.runs.length}</span></div></div>` : ""}
          ${fromEcg && ect.af_seconds != null ? `<div title="${t("Sopii eteisvärinään. Ei diagnoosi.")}"><div class="an-k">${t("Epäsäännöllinen rytmi")}</div><div class="an-big"><span class="num">${ect.af_seconds ? fmt.dur(ect.af_seconds) : "0"}</span></div></div>` : ""}
          <div class="hint" style="flex:1;min-width:240px">${fromEcg
            ? t("R-piikit EKG:stä: ennenaikainen lyönti, jota seuraa tauko. VES = leveä tai erimuotoinen QRS (todennäköisesti kammioperäinen), SVES = normaalimuotoinen. Selaa kohdat EKG-näkymän ‹ › -painikkeilla.")
              + noiseNote(ect)
            : t("Ennenaikainen lyönti + kompensatorinen tauko vyön RR-väleistä. Analysoi uudelleen, niin tunnistus tehdään EKG:stä.")}</div>
        </div>
        <div>
          <div class="an-k">${t("Asennoittain")} ${infoLink("asento")}</div>
          ${p.calibrated ? `<div class="stack">${bar}</div>
          <table class="mini">
            <tr><th>${t("Asento")}</th><th>${t("Aika")}</th><th>${t("Osuus")}</th><th>${t("Lisälyönnit")}</th><th>/ h</th><th>${t("% lyönneistä")}</th><th>${t("Syke")}</th><th>RMSSD</th></tr>
            ${rows.map((k) => `<tr><td><i class="sw" style="background:var(${POSTURE[k].color})"></i>${POSTURE[k].label}</td>
              <td class="num">${sec[k] ? fmt.dur(sec[k]) : "–"}</td><td class="num">${LYING.includes(k) ? Math.round((sec[k] / lying) * 100) + " %" : "–"}</td>
              <td class="num"><b>${eb[k] ? eb[k].count : 0}</b></td><td class="num">${eb[k] && eb[k].per_hour != null ? rate(eb[k].per_hour) : "–"}</td>
              <td class="num"><span class="ect-bar" style="--w:${eb[k] && eb[k].share ? Math.min(100, Math.max(4, eb[k].share * 1000)) : 0}%"></span>${eb[k] && eb[k].share != null ? pct(eb[k].share) : "–"}</td>
              <td class="num">${hp[k] ? Math.round(hp[k].mean) : "–"}</td><td class="num">${hb[k] ? Math.round(hb[k].rmssd_median) + " ms" : "–"}</td></tr>`).join("")}
          </table>
          <div class="hint">${t("Yhteensä <b>{0}</b> lisälyöntiä · {1} asennonvaihtoa · kääntymistä {2}", sumRows, p.transitions, fmt.dur(sec.moving || 0))}</div>`
          : `<p class="hint">${t("Ei kalibrointia, joten asentoja ei voitu nimetä. Kalibroi tai merkitse asentoja yllä, niin analyysi ajetaan uudelleen.")}</p>`}
        </div>
        <div>
          <div class="an-k">${t("Sykevälivaihtelu (RMSSD, 5 min)")} ${infoLink("hrv")}</div>
          <div class="an-big"><span class="num">${hrv.rmssd_median != null ? Math.round(hrv.rmssd_median) : "–"}</span><small>${t("ms mediaani")}</small>
            <span class="an-sub">SDNN ${hrv.sdnn_median != null ? Math.round(hrv.sdnn_median) : "–"} ms · ${t("hylätty {0} % väleistä", hrv.rejected_share != null ? dec(hrv.rejected_share * 100, 1) : "–")} · ${hrv.source === "ecg" ? t("EKG:n R-piikeistä") : t("vyön RR-väleistä")}</span></div>
          <canvas id="nv-hrv"></canvas>
          <div class="hint">${t("Lisälyönnit ja niiden tauot on poistettu suodattimella (±20 % paikallisesta mediaanista).")}</div>
          <div class="an-k an-resp-k">${t("Hengitystiheys (1 min)")} ${infoLink("hengitys")}</div>
          <div id="nv-resp"><div class="hint">${t("Lasketaan…")}</div></div>
        </div>
      </div>`;
  }

  // breathing rate: computed (and cached) on first request, so it is fetched after the analysis is shown
  loadRespSummary() {
    const el = $("#nv-resp"); if (!el) return;
    if (this._resp) { el.innerHTML = this.respHtml(this._resp); return; }
    api(`/api/sessions/${encodeURIComponent(this.id)}/respiration`).then((r) => {
      if (this.dead) return;
      this._resp = r;
      const e = $("#nv-resp"); if (e) e.innerHTML = this.respHtml(r);
    }).catch(() => { const e = $("#nv-resp"); if (e) e.innerHTML = `<div class="hint">–</div>`; });
  }

  respHtml(r) {
    const rows = r.rows || [];
    const v = rows.map((x) => x.rate).filter((x) => x != null);
    if (!v.length) return `<div class="an-big"><span class="num">–</span></div><div class="hint">${t("Luotettavaa hengitystiheyttä ei saatu.")}</div>`;
    const mean = v.reduce((a, b) => a + b, 0) / v.length;
    const sd = Math.sqrt(v.reduce((a, b) => a + (b - mean) ** 2, 0) / v.length);
    const sum = r.summary || {};
    return `<div class="an-big"><span class="num">${dec(mean, 1)}</span><small>${t("/min keskiarvo")}</small>
        <span class="an-sub">${t("vaihteluväli {0}–{1} /min", dec(sum.p10, 1), dec(sum.p90, 1))} · ${t("keskihajonta {0} /min", dec(sd, 1))} · ${t("mediaani {0}", dec(sum.median, 1))}</span></div>
      <div class="hint">${t("Arvio saatiin {0} %:iin minuuteista. Vaihteluväli on 10.–90. persentiili. Suuntaa antava.", Math.round((sum.covered || 0) * 100))}</div>`;
  }

  // theme switched: canvases not covered by the resize handler
  onTheme() { if (this._hrvRes) this.drawHrv(this._hrvRes); }

  drawHrv(r) {
    this._hrvRes = r;
    const cv = $("#nv-hrv"); if (!cv) return;
    const { ctx, w, h } = setupCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    const win = (r.hrv.windows || []).filter((x) => x.rmssd != null);
    if (!win.length) return;
    const hi = Math.ceil(Math.max(...win.map((x) => x.rmssd)) / 20) * 20 + 10;
    const X = (t) => (t / this.dur) * (w - 36) + 32, Y = (v) => h - 14 - (v / hi) * (h - 24);
    ctx.font = "10px " + css("--mono"); ctx.fillStyle = css("--faint"); ctx.strokeStyle = css("--line");
    for (let v = 0; v <= hi; v += hi > 80 ? 40 : 20) { ctx.beginPath(); ctx.moveTo(32, Math.round(Y(v)) + 0.5); ctx.lineTo(w, Math.round(Y(v)) + 0.5); ctx.stroke(); ctx.fillText(String(v), 2, Y(v) + 3); }
    ctx.strokeStyle = tint("--hr-rgb", ".35"); ctx.lineWidth = 1.2; ctx.beginPath();
    win.forEach((x, i) => (i ? ctx.lineTo(X(x.t + 150), Y(x.rmssd)) : ctx.moveTo(X(x.t + 150), Y(x.rmssd)))); ctx.stroke();
    for (const x of win) {
      ctx.fillStyle = css(x.posture && POSTURE[x.posture] ? POSTURE[x.posture].color : "--hr");
      ctx.beginPath(); ctx.arc(X(x.t + 150), Y(x.rmssd), 3.2, 0, Math.PI * 2); ctx.fill();
    }
    if (r.hrv.rmssd_median != null) {
      ctx.setLineDash([4, 4]); ctx.strokeStyle = tint("--ink-rgb", ".4"); ctx.beginPath();
      ctx.moveTo(32, Y(r.hrv.rmssd_median)); ctx.lineTo(w, Y(r.hrv.rmssd_median)); ctx.stroke(); ctx.setLineDash([]);
    }
  }

  X(t, w) { return (t / this.dur) * w; }

  drawSymptoms(ctx, w, h, flag = false) {
    ctx.save();
    ctx.strokeStyle = css("--sym"); ctx.fillStyle = css("--sym"); ctx.lineWidth = 1.5;
    for (const s of this.symptoms || []) {
      const x = Math.round(this.X(s.t, w)) + 0.5;
      ctx.globalAlpha = 0.9;
      ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, h); ctx.stroke();
      if (flag) { ctx.beginPath(); ctx.moveTo(x - 5, 0); ctx.lineTo(x + 5, 0); ctx.lineTo(x, 7); ctx.closePath(); ctx.fill(); }
    }
    ctx.restore();
  }

  renderSymptoms() {
    const el = $("#nv-sym"); if (!el) return;
    const res = this.d.analysis && this.d.analysis.result;
    const er = res && (res.ectopy || res.ectopy_rr);
    const ev = er ? er.events : null;
    const rows = this.symptoms.map((s) => {
      // the beat is felt, then the button is pressed: look 15 s back and 2 s forward
      let found = null;
      if (ev) for (const x of ev) if (x >= s.t - 15 && x <= s.t + 2 && (found == null || Math.abs(s.t - x) < Math.abs(s.t - found))) found = x;
      const ci = Math.floor((s.t / this.dur) * this.classes.length);
      const c = this.classes[Math.max(0, Math.min(this.classes.length - 1, ci))];
      return { ...s, found, posture: c };
    });
    const hits = rows.filter((r) => r.found != null).length;
    el.innerHTML = `
      <div class="card-head"><span class="card-title">${t("Oiremerkinnät")}</span>${infoLink("oireet")}
        <span class="meta">${rows.length ? (ev ? t("{0}/{1} merkinnässä lisälyönti 15 s sisällä", hits, rows.length) : t("analysoimatta")) : ""}</span></div>
      ${rows.length ? `<table class="mini">
        <tr><th>${t("Aika")}</th><th>${t("Asento")}</th><th>${t("Lisälyönti")}</th><th></th></tr>
        ${rows.map((r) => `<tr><td class="num"><b>${fmt.clockSec(this.t0 + r.t * 1000)}</b></td>
          <td>${r.posture ? `<i class="sw" style="background:var(${POSTURE[r.posture].color})"></i>${POSTURE[r.posture].label}` : "–"}</td>
          <td class="hint">${!ev ? t("analysoidaan myöhemmin") : r.found != null
            ? `<span style="color:var(--sym)">●</span> ${r.found <= r.t ? t("lisälyönti {0} s ennen", dec(Math.abs(r.t - r.found), 1)) : t("lisälyönti {0} s jälkeen", dec(Math.abs(r.t - r.found), 1))}`
            : t("ei lisälyöntiä lähellä")}</td>
          <td style="text-align:right;white-space:nowrap"><button class="btn sm" data-show="${r.t}">${t("Näytä EKG")}</button>
            <button class="btn sm ghost-danger" data-del="${esc(r.id)}" title="${t("Poista merkintä")}">✕</button></td></tr>`).join("")}
      </table>
      <div class="hint">${t("Merkinnät näkyvät aikajanalla pystyviivoina. Lisälyönti etsitään 15 s ennen merkintää ja 2 s sen jälkeen.")}</div>`
      : `<p class="hint">${t("Ei merkintöjä. Paina tallennuksen aikana Live-näkymän <b>Merkitse oire</b> -painiketta, niin näet täällä, mitä EKG:ssä tapahtui sillä hetkellä.")}</p>`}`;
    el.querySelectorAll("[data-show]").forEach((b) => (b.onclick = () => {
      if (this.span > 30) this.setSpan(10);
      this.goto(+b.dataset.show - this.span * 0.7);
      $("#nv-detail").scrollIntoView({ behavior: "smooth", block: "center" });
    }));
    el.querySelectorAll("[data-del]").forEach((b) => (b.onclick = async () => {
      if (!(await confirmDialog({ title: t("Poistetaanko merkintä?"), body: t("Oiremerkintä poistetaan tästä tallenteesta."), confirm: t("Poista"), danger: true }))) return;
      const r = await fetch(`/api/sessions/${encodeURIComponent(this.id)}/events/${encodeURIComponent(b.dataset.del)}`, { method: "DELETE" });
      if (r.ok) this.reload(); else toast(t("Poisto epäonnistui."));
    }));
  }

  drawGaps(ctx, w, h) {
    ctx.save();
    ctx.fillStyle = css("--gap");
    for (const [a, b] of this.d.gaps) {
      const x0 = this.X(a, w), x1 = Math.max(x0 + 1, this.X(b, w));
      ctx.fillRect(x0, 0, x1 - x0, h);
      ctx.strokeStyle = tint("--line-rgb", ".28"); ctx.lineWidth = 1;
      ctx.beginPath();
      for (let x = x0 - h; x < x1; x += 4) { ctx.moveTo(Math.max(x0, x), Math.max(0, x0 - x) + 0); ctx.lineTo(Math.min(x1, x + h), Math.min(h, x1 - x)); }
      ctx.stroke();
    }
    ctx.restore();
  }

  drawTimeline() {
    // posture strip
    let { ctx, w, h } = setupCanvas($("#nv-posture"));
    ctx.clearRect(0, 0, w, h);
    const n = this.classes.length;
    this.classes.forEach((c, i) => {
      if (c == null) return;
      ctx.fillStyle = css(POSTURE[c].color);
      const x0 = (i / n) * w, x1 = ((i + 1) / n) * w;
      const pad = h > 12 ? 3 : 0; // the viewer's strip is only a few pixels: fill it all
      ctx.fillRect(x0, pad, x1 - x0 + 0.6, h - 2 * pad);
    });
    this.drawGaps(ctx, w, h);
    this.drawSymptoms(ctx, w, h, true);
    // user-marked calibration segments (and the one being dragged)
    for (const mk of [...(this.marks || []), ...(this.pending ? [this.pending] : [])]) {
      const x0 = this.X(Math.min(mk.start, mk.end), w), x1 = this.X(Math.max(mk.start, mk.end), w);
      ctx.fillStyle = tint("--fg-rgb", ".22"); ctx.fillRect(x0, 0, Math.max(2, x1 - x0), h);
      ctx.strokeStyle = mk.posture ? css(POSTURE[mk.posture].color) : css("--text"); ctx.lineWidth = 2;
      ctx.strokeRect(x0 + 1, 1, Math.max(2, x1 - x0 - 2), h - 2);
    }
    $("#nv-posture").style.cursor = this.marking ? "col-resize" : "";

    // heart rate
    ({ ctx, w, h } = setupCanvas($("#nv-hr")));
    ctx.clearRect(0, 0, w, h);
    const hr = this.d.hr, N = hr.mean.length;
    const vals = hr.mean.filter((v) => v != null);
    const lo = Math.floor((Math.min(...vals, 50) - 5) / 10) * 10, hi = Math.ceil((Math.max(...vals, 70) + 8) / 10) * 10;
    const Y = (v) => 6 + (1 - (v - lo) / (hi - lo)) * (h - 12);
    this.hrY = Y;
    ctx.font = "11px " + css("--mono"); ctx.fillStyle = css("--faint"); ctx.strokeStyle = css("--line"); ctx.lineWidth = 1;
    for (let v = lo; v <= hi; v += 10) {
      ctx.beginPath(); ctx.moveTo(0, Math.round(Y(v)) + 0.5); ctx.lineTo(w, Math.round(Y(v)) + 0.5); ctx.stroke();
    }
    ctx.fillText(`${hi}`, 4, Y(hi) + 12); ctx.fillText(`${lo}`, 4, Y(lo) - 4);
    const xb = (i) => ((i + 0.5) / N) * w;
    // min/max band (clipped to a 25-75 style envelope by smoothing extremes)
    ctx.fillStyle = css("--hr-band");
    let open = false;
    const flushBand = (from, to) => {
      ctx.beginPath();
      for (let i = from; i <= to; i++) ctx.lineTo(xb(i), Y(Math.min(hr.max[i], hr.mean[i] + 12)));
      for (let i = to; i >= from; i--) ctx.lineTo(xb(i), Y(Math.max(hr.min[i], hr.mean[i] - 12)));
      ctx.closePath(); ctx.fill();
    };
    let start = -1;
    for (let i = 0; i <= N; i++) {
      const ok = i < N && hr.mean[i] != null;
      if (ok && start < 0) start = i;
      if (!ok && start >= 0) { flushBand(start, i - 1); start = -1; }
    }
    const grad = ctx.createLinearGradient(0, 0, 0, h);
    grad.addColorStop(0, css("--hr-hi")); grad.addColorStop(0.5, css("--hr")); grad.addColorStop(1, css("--hr"));
    ctx.strokeStyle = isEyesaver() ? css("--hr") : grad; ctx.lineWidth = 1.8; ctx.lineJoin = "round";
    ctx.beginPath(); open = false;
    for (let i = 0; i < N; i++) {
      const v = hr.mean[i];
      if (v == null) { open = false; continue; }
      if (open) ctx.lineTo(xb(i), Y(v)); else { ctx.moveTo(xb(i), Y(v)); open = true; }
    }
    ctx.stroke();
    this.drawGaps(ctx, w, h);
    this.drawSymptoms(ctx, w, h);

    // axis
    ({ ctx, w, h } = setupCanvas($("#nv-axis")));
    ctx.clearRect(0, 0, w, h);
    ctx.font = "11px " + css("--mono"); ctx.fillStyle = css("--muted"); ctx.strokeStyle = css("--line-hi");
    const first = new Date(this.t0); first.setMinutes(0, 0, 0); first.setHours(first.getHours() + 1);
    const stepH = this.dur > 6 * 3600 && w < 700 ? 2 : 1;
    for (let tm = first.getTime(); tm < this.t0 + this.dur * 1000; tm += 3600e3 * stepH) {
      const x = this.X((tm - this.t0) / 1000, w);
      ctx.beginPath(); ctx.moveTo(Math.round(x) + 0.5, 0); ctx.lineTo(Math.round(x) + 0.5, 5); ctx.stroke();
      const lbl = fmt.clock(tm);
      ctx.fillText(lbl, clamp(x - 16, 0, w - 34), 17);
    }
  }

  drawOverview() {
    const cv = $("#nv-ov");
    const { ctx, w, h } = setupCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    const o = this.ovData;
    if (o && o.mode === "envelope") {
      const n = o.min.length, mid = h / 2;
      // robust scale: 98th percentile of bucket ranges
      // Height = amplitude range per bucket relative to the recording's typical range, so
      // artefacts (tall, amber) and electrode-off periods (flat, grey) stand out.
      const ranges = o.max.map((v, i) => (v == null ? null : v - o.min[i]));
      const sorted = ranges.filter((r) => r != null).sort((a, b) => a - b);
      const med = Math.max(200, sorted[sorted.length >> 1] || 1);
      const groups = { trace: [], "--fair": [], "--none": [] };
      const classify = (o.end - o.start) / n >= 2; // buckets shorter than a couple of beats aren't comparable
      for (let i = 0; i < n; i++) {
        const r = ranges[i]; if (r == null) continue;
        const rel = r / med;
        const half = clamp(rel * 0.36, 0.04, 0.5) * h;
        groups[!classify ? "trace" : rel > 2.2 ? "--fair" : rel < 0.25 ? "--none" : "trace"].push([((i + 0.5) / n) * w, half]);
      }
      ctx.lineWidth = Math.max(1, w / n + 0.3);
      for (const [color, pts] of Object.entries(groups)) {
        ctx.strokeStyle = css(color === "trace" ? "--ecg-trace" : color); ctx.globalAlpha = color === "trace" ? 0.5 : 0.95;
        ctx.beginPath();
        for (const [x, half] of pts) { ctx.moveTo(x, mid - half); ctx.lineTo(x, mid + half); }
        ctx.stroke();
      }
      ctx.globalAlpha = 1;
    }
    this.drawGaps(ctx, w, h);
    this.drawSymptoms(ctx, w, h);
    this.drawEctopics(ctx, w, h);
    // brush
    const x0 = this.X(this.t, w), x1 = Math.max(x0 + 3, this.X(this.t + this.span, w));
    ctx.fillStyle = tint("--fg-rgb", ".10"); ctx.fillRect(x0, 0, x1 - x0, h);
    ctx.strokeStyle = tint("--ink-rgb", ".85"); ctx.lineWidth = 1.5; ctx.strokeRect(x0 + 0.75, 0.75, x1 - x0 - 1.5, h - 1.5);
  }

  async fetchEcg(a, b, points) {
    const key = `${a.toFixed(2)}|${b.toFixed(2)}|${points}`;
    if (this.cache.has(key)) return this.cache.get(key);
    const d = await api(`/api/sessions/${encodeURIComponent(this.id)}/ecg?start=${a}&end=${b}&points=${Math.round(points)}`);
    this.cache.set(key, d);
    if (this.cache.size > 60) this.cache.delete(this.cache.keys().next().value);
    return d;
  }

  setSpan(span) {
    const center = this.t + this.span / 2;
    this.span = span;
    this.t = clamp(center - span / 2, 0, Math.max(0, this.dur - span));
    this.el.querySelectorAll("#nv-spans button").forEach((b) => b.classList.toggle("on", +b.dataset.span === span));
    this.loadDetail();
  }

  // index of the ectopic beat at the centre of the window (or -1)
  currentEctopic() {
    const c = this.t + this.span / 2;
    return this.ectopics.findIndex((e) => Math.abs(this.markTime(e) - c) < Math.min(1.5, this.span / 4));
  }

  jumpEctopic(dir) {
    const e = this.ectopics;
    if (!e.length) return;
    if (this.span > 30) this.setSpan(10);
    const c = this.t + this.span / 2;
    let k;
    if (dir > 0) { k = e.findIndex((x) => this.markTime(x) > c + 0.5); if (k < 0) k = 0; }
    else { k = -1; for (let i = e.length - 1; i >= 0; i--) if (this.markTime(e[i]) < c - 0.5) { k = i; break; } if (k < 0) k = e.length - 1; }
    this.goto(this.markTime(e[k]) - this.span / 2);
  }

  markTime(e) { return this.refined.has(e) ? this.refined.get(e) : e; }

  updateEctopicCount() {
    const el = $("#nv-ecount"); if (!el) return;
    const k = this.currentEctopic();
    el.textContent = k >= 0 ? t("Lisälyönti {0}/{1}", k + 1, this.ectopics.length) : t("Lisälyönnit {0}", this.ectopics.length);
  }

  // The RR estimate is timed from the strap's HR notification (≈1 s off): snap it to the
  // premature R peak in the ECG, i.e. the candidate peak with the shortest preceding interval.
  refineEctopics(t, v, fs) {
    if (!t.length) return;
    const amp = Math.max(...v.map(Math.abs));
    const peaks = [];
    let last = -1e9;
    for (let i = 1; i < v.length - 1; i++) {
      const a = Math.abs(v[i]);
      if (a > 0.5 * amp && a >= Math.abs(v[i - 1]) && a >= Math.abs(v[i + 1])) {
        if (t[i] - last > 0.25) { peaks.push(t[i]); last = t[i]; }
        else if (a > Math.abs(v[t.indexOf(last)] || 0)) { peaks[peaks.length - 1] = t[i]; last = t[i]; }
      }
    }
    for (const e of this.ectopics) {
      if (this.refined.has(e) || e < t[0] + 2 || e > t[t.length - 1] - 1) continue;
      let best = null, bestRr = 1e9;
      for (let i = 1; i < peaks.length; i++) {
        if (peaks[i] < e - 2 || peaks[i] > e + 1.5) continue;
        const rr = peaks[i] - peaks[i - 1];
        if (rr < bestRr) { bestRr = rr; best = peaks[i]; }
      }
      if (best != null) this.refined.set(e, best);
    }
  }

  drawEctopics(ctx, w, h) {
    // each mark in its beat class's colour: VES red, SVES yellow, unclassed (strap RR) in the text colour
    ctx.save();
    const fill = { ves: css("--ves"), sves: css("--sves") }, other = css("--text");
    for (const e of this.ectopics || []) {
      const x = this.X(e, w);
      const info = this.ectKinds && this.ectKinds.get(e);
      ctx.fillStyle = (info && fill[info.kind]) || other;
      ctx.beginPath(); ctx.moveTo(x - 3.5, 0); ctx.lineTo(x + 3.5, 0); ctx.lineTo(x, 6); ctx.closePath(); ctx.fill();
    }
    ctx.restore();
  }

  goto(t) { this.pause(); this.t = clamp(t, 0, Math.max(0, this.dur - this.span)); this.drawOverview(); this.drawDetail(); this.loadDetail(); }

  // ---------------------------------------------------------------- playback
  // The window moves at `speed` × real time. Data comes in raw chunks fetched ahead of the window;
  // with "stop at finding" on, playback stops with the extra beat or symptom mark on the centre line.

  togglePlay() { if (this.playing) this.pause(); else this.play(); }

  // seconds from time c to the nearest extra beat or symptom mark (Infinity if none)
  findingDist(c) {
    if (!this._findT) this._findT = [...this.ectopics.map((e) => this.markTime(e)), ...(this.symptoms || []).map((s) => s.t)].sort((a, b) => a - b);
    const f = this._findT;
    let lo = 0, hi = f.length;
    while (lo < hi) { const m = (lo + hi) >> 1; if (f[m] < c) lo = m + 1; else hi = m; }
    return Math.min(lo < f.length ? f[lo] - c : Infinity, lo > 0 ? c - f[lo - 1] : Infinity);
  }

  play() {
    if (this.playing || !this.dur || this.dead) return;
    if (this.span > PLAY_MAX_SPAN) this.setSpan(10);
    if (this.t >= this.dur - this.span - 0.05) this.t = 0; // at the end: start again from the beginning
    this.playing = true; this._last = null; this.playL = null; this._v = null; this._findT = null;
    this.updatePlayButton();
    this._raf = requestAnimationFrame(this.tick);
  }

  pause() {
    if (!this.playing) return;
    this.playing = false; cancelAnimationFrame(this._raf);
    this.updatePlayButton();
    if (!this.dead && $("#nv-detail")) { this.drawOverview(); this.loadDetail(); }
  }

  updatePlayButton() {
    const b = $("#nv-play"); if (!b) return;
    const label = this.playing ? t("Tauko") : t("Toista");
    b.innerHTML = this.playing ? PAUSE_SVG : PLAY_SVG;
    b.classList.toggle("on", this.playing);
    b.title = `${label} (${t("välilyönti")})`; b.setAttribute("aria-label", label);
  }

  playStep(now) {
    if (!this.playing || this.dead || !$("#nv-detail")) return;
    const dt = this._last == null ? 0 : Math.min(0.1, (now - this._last) / 1000);
    this._last = now;
    if (this.playFeed()) {
      const max = Math.max(0, this.dur - this.span);
      // "slow at findings": 1× from SLOW_S before a finding until SLOW_S after it. Outside that the
      // speed follows the distance to the nearest finding along an ease-in-out curve over about one
      // second of playback at full speed, so it brakes in time and picks up again just as smoothly.
      let target = this.speed;
      if (this.slowAt && this.speed > 1) {
        const dist = this.findingDist(this.t + this.span / 2) - SLOW_S;
        const ramp = Math.max(2, this.speed * SLOW_RAMP_S);
        const p = clamp(dist / ramp, 0, 1), e = p * p * (3 - 2 * p); // smoothstep
        target = 1 + (this.speed - 1) * e;
      }
      this._v = this._v == null ? target : this._v + (target - this._v) * Math.min(1, dt * 12);
      let nt = Math.min(max, this.t + dt * this._v), stop = nt >= max;
      if (this.stopAt && nt > this.t) {
        const c0 = this.t + this.span / 2 + 1e-6, c1 = nt + this.span / 2;
        let hit = null;
        for (const e of this.ectopics) { const m = this.markTime(e); if (m > c0 && m <= c1 && (hit == null || m < hit)) hit = m; }
        for (const s of this.symptoms || []) if (s.t > c0 && s.t <= c1 && (hit == null || s.t < hit)) hit = s.t;
        if (hit != null) { nt = hit - this.span / 2; stop = true; }
      }
      this.t = clamp(nt, 0, max);
      this.drawDetail();
      if (stop || now - (this._ovAt || 0) > 250) { this._ovAt = now; this.drawOverview(); }
      if (stop) { this.pause(); return; }
    }
    this._raf = requestAnimationFrame(this.tick);
  }

  // make sure raw data covers the window (and a little ahead); false while it is still loading
  playFeed() {
    const L = clamp(this.span * 2, 20, 80); // ≤ 80 s keeps the server in raw mode at 6000 points
    if (this.playL !== L) { this.playL = L; this.chunks = new Map(); this.chunkReq = new Set(); this._mergeKey = null; }
    const first = Math.floor(Math.max(0, this.t - 4) / L); // 4 s margin so the high-pass filter has settled
    const last = Math.floor(Math.min(this.dur, this.t + this.span + 0.5) / L);
    const ahead = Math.floor(Math.min(this.dur, this.t + this.span + Math.max(3, this.speed * 1.5)) / L);
    for (let i = first; i <= ahead && this.chunkReq.size < 3; i++) if (!this.chunks.has(i) && !this.chunkReq.has(i)) this.fetchChunk(i, L);
    for (const k of [...this.chunks.keys()]) if (k < first) this.chunks.delete(k);
    for (let i = first; i <= last; i++) if (!this.chunks.has(i)) return false;
    const key = `${first}-${last}`;
    if (key !== this._mergeKey) {
      const parts = []; for (let i = first; i <= last; i++) parts.push(this.chunks.get(i));
      this.detail = { mode: "raw", fs: parts[0].fs, start: parts[0].start, end: parts[parts.length - 1].end,
        t: [].concat(...parts.map((p) => p.t)), v: [].concat(...parts.map((p) => p.v)) };
      this._mergeKey = key;
    }
    return true;
  }

  fetchChunk(i, L) {
    this.chunkReq.add(i);
    const a = i * L, b = Math.min(this.dur, (i + 1) * L);
    api(`/api/sessions/${encodeURIComponent(this.id)}/ecg?start=${a}&end=${b}&points=6000`)
      .then((d) => {
        if (this.playL !== L) return;
        if (d.mode !== "raw") throw new Error("envelope");
        this.chunks.set(i, d);
      })
      .catch(() => { if (this.playing) { this.pause(); toast(t("EKG:n lataus epäonnistui.")); } })
      .finally(() => { if (this.playL === L) this.chunkReq.delete(i); });
  }

  loadDetail() {
    clearTimeout(this._dl);
    if (this.playing) { this._mergeKey = null; this.drawDetail(); return; } // playback feeds its own data
    this.drawOverview();
    this.drawDetail();
    this._dl = setTimeout(async () => {
      const w = $("#nv-detail").clientWidth;
      // fetch with margin so small drags redraw instantly
      const a = Math.max(0, this.t - this.span * 0.5), b = Math.min(this.dur, this.t + this.span * 1.5);
      const seq = (this._seq = (this._seq || 0) + 1);
      const data = await this.fetchEcg(Math.round(a * 10) / 10, Math.round(b * 10) / 10, w * 4);
      if (seq !== this._seq) return; // a newer request superseded this one
      this.detail = data;
      this.drawDetail();
    }, 60);
  }

  drawDetail() {
    if (!$("#nv-detail")) return;
    this.drawDetailBody();
    this.drawUnderCursor();
    this.drawCursor();
  }

  drawUnderCursor() {} // the viewer draws its beat labels here, under the centre line and posture circle

  // dashed centre line with the exact time above it; playback stops findings on this line
  drawCursor() {
    const cv = $("#nv-detail");
    const ctx = cv.getContext("2d"), w = cv.clientWidth, h = cv.clientHeight;
    const x = Math.round(w / 2) + 0.5;
    const ms = this.t0 + (this.t + this.span / 2) * 1000;
    const label = `${fmt.clockSec(ms)}${LANG === "fi" ? "," : "."}${Math.floor((((ms % 1000) + 1000) % 1000) / 100)}`;
    const boxTop = this.drawFacing(ctx, x, h); // the line ends at the posture box, if there is one
    ctx.save();
    ctx.font = "600 12px " + css("--mono");
    const pw = ctx.measureText(label).width + 16, ph = 20, py = 21; // below the extra-beat labels (y ≈ 13)
    ctx.strokeStyle = tint("--ink-rgb", ".5"); ctx.lineWidth = 1; ctx.setLineDash([4, 4]);
    ctx.beginPath(); ctx.moveTo(x, py + ph); ctx.lineTo(x, boxTop ?? h); ctx.stroke(); ctx.setLineDash([]);
    ctx.beginPath();
    if (ctx.roundRect) ctx.roundRect(x - pw / 2, py, pw, ph, 6); else ctx.rect(x - pw / 2, py, pw, ph);
    ctx.fillStyle = tint("--bg-rgb", ".88"); ctx.fill();
    ctx.strokeStyle = tint("--ink-rgb", ".3"); ctx.stroke();
    ctx.fillStyle = tint("--ink-rgb", ".95"); ctx.textAlign = "center"; ctx.textBaseline = "middle";
    ctx.fillText(label, x, py + ph / 2 + 0.5);
    ctx.restore();
  }

  // roll angle (deg, 0 = supine, left side positive) at time tc, interpolated between seconds along the short way round
  rollAt(tc) {
    const r = this.orient.roll, i = Math.floor(tc), f = tc - i;
    const a = r[i], b = r[i + 1];
    if (a == null && b == null) return null;
    if (a == null) return b;
    if (b == null) return a;
    return a + f * ((((b - a) % 360) + 540) % 360 - 180);
  }

  // box at the bottom of the centre line: arrow = which way the chest faces seen from the foot end
  // (up = supine, right = left side, left = right side, down = prone); turns smoothly between samples. Returns the box's top edge, or null.
  drawFacing(ctx, x, h) {
    const o = this.orient;
    if (!o || !o.roll || !o.roll.length) return null;
    const tc = this.t + this.span / 2;
    const i = clamp(Math.floor(tc), 0, o.cls.length - 1);
    const name = o.cls[i] >= 0 ? o.names[o.cls[i]] : "unknown";
    const target = this.rollAt(tc);
    if (target == null) this._dispRoll = null;
    else if (this._dispRoll == null || this.playing) this._dispRoll = target;
    else {
      const d = ((((target - this._dispRoll) % 360) + 540) % 360) - 180;
      if (Math.abs(d) > 1.5) {
        this._dispRoll += d * 0.22; // ease towards a new posture after a jump
        if (!this._easing) { this._easing = true; requestAnimationFrame(() => { this._easing = false; if (!this.dead) this.drawDetail(); }); }
      } else this._dispRoll = target;
    }
    const upright = name === "upright";
    if (!upright && this._dispRoll == null) return null; // no posture data here: no box
    const r = 16, by = h - 2 * r - 8, cx = x, cy = by + r;
    ctx.save();
    ctx.beginPath(); ctx.arc(cx, cy, r, 0, Math.PI * 2);
    ctx.fillStyle = css("--bg-2"); ctx.fill(); // opaque: whatever is under it is hidden, not shown through
    ctx.strokeStyle = tint("--ink-rgb", ".3"); ctx.lineWidth = 1; ctx.stroke();
    ctx.strokeStyle = ctx.fillStyle = tint("--ink-rgb", ".95");
    if (upright) {
      ctx.beginPath(); ctx.arc(cx, cy, 3, 0, Math.PI * 2); ctx.fill(); // sitting or standing: no facing direction
    } else {
      // seen from the foot end, like the 3D figure: left side (roll +90°) faces right on screen
      ctx.translate(cx, cy); ctx.rotate((this._dispRoll * Math.PI) / 180);
      ctx.lineWidth = 1.4; ctx.lineCap = "round"; ctx.lineJoin = "round";
      ctx.beginPath(); ctx.moveTo(0, 9); ctx.lineTo(0, -9); ctx.stroke();
      ctx.beginPath(); ctx.moveTo(-4.5, -4.5); ctx.lineTo(0, -9); ctx.lineTo(4.5, -4.5); ctx.stroke();
    }
    ctx.restore();
    return by;
  }

  drawDetailBody() {
    const cv = $("#nv-detail");
    const { ctx, w, h } = setupCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    const pxPerSec = w / this.span;
    // gain: 1 = the default scale (10 mm/mV on the 25 mm/s grid when there is room); the grid keeps
    // its size and only the trace is scaled, as on ECG paper
    const gain = this.gain || 1;
    const pxPerMm = Math.min(h / 3.4, Math.max(40, pxPerSec * 0.4 * 2.5)), pxPerMv = pxPerMm * gain;
    const mid = h * 0.55;
    drawPaper(ctx, w, h, pxPerSec, pxPerMm, -this.t * pxPerSec, mid);
    const start = this.t, end = this.t + this.span;
    const tStart = this.t0 + start * 1000;
    $("#nv-dt").textContent = `${fmt.clockSec(tStart)} – ${fmt.clockSec(tStart + this.span * 1000)}`;
    this.updateEctopicCount();
    const d = this.detail;
    // gaps
    ctx.fillStyle = css("--gap");
    for (const [a, b] of this.d.gaps) if (b > start && a < end) ctx.fillRect((a - start) * pxPerSec, 0, (b - a) * pxPerSec, h);
    for (const sy of this.symptoms || []) {
      if (sy.t < start || sy.t > end) continue;
      const x = Math.round((sy.t - start) * pxPerSec) + 0.5;
      ctx.save(); ctx.strokeStyle = css("--sym"); ctx.setLineDash([5, 4]); ctx.lineWidth = 1.5;
      ctx.beginPath(); ctx.moveTo(x, 18); ctx.lineTo(x, h); ctx.stroke(); ctx.setLineDash([]);
      ctx.fillStyle = css("--sym"); ctx.font = "600 11px " + css("--font"); ctx.fillText(t("oire"), x + 5, 14); ctx.restore();
    }
    if (!d) return;
    const color = css("--ecg-trace"), mark = css("--ves"), soft = isEyesaver() || css("--trace-glow") === "0";
    if (d.mode === "raw") {
      $("#nv-dmeta").textContent = t("täysi tarkkuus · {0} Hz · 25 mm/s-ruudukko", dec(d.fs, 2)) + (gain !== 1 ? ` · ${10 * gain} mm/mV` : "");
      const v = highpass(d.v, d.fs, 0.5);
      ctx.lineJoin = "round"; ctx.lineCap = "round";
      for (const pass of soft ? [1] : [0, 1]) { // no glow in the eye-saver mode or on light paper
        ctx.beginPath(); ctx.strokeStyle = color; ctx.lineWidth = pass ? 1.6 : 5; ctx.globalAlpha = pass ? 1 : 0.14;
        let pen = false, prevT = null;
        for (let i = 0; i < d.t.length; i++) {
          const t = d.t[i];
          if (t < start - 1 || t > end + 1) { pen = false; continue; }
          if (prevT != null && t - prevT > 0.5) pen = false;
          prevT = t;
          const x = (t - start) * pxPerSec, y = mid - (v[i] / 1000) * pxPerMv;
          if (pen) ctx.lineTo(x, y); else { ctx.moveTo(x, y); pen = true; }
        }
        ctx.stroke();
      }
      ctx.globalAlpha = 1;
      if (!this.ectFromEcg) this.refineEctopics(d.t, v, d.fs);
      let lastLabelEnd = -1e9; // labels of close beats (couplets) would overlap: show the first only
      for (const e of this.ectopics) {
        const tm = this.markTime(e);
        if (tm < start || tm > end) continue;
        const x = Math.round((tm - start) * pxPerSec) + 0.5;
        ctx.save();
        ctx.fillStyle = mark; ctx.globalAlpha = 0.1; ctx.fillRect(x - 0.12 * pxPerSec, 0, 0.24 * pxPerSec, h); ctx.globalAlpha = 1;
        ctx.fillStyle = mark; ctx.beginPath(); ctx.moveTo(x - 6, 4); ctx.lineTo(x + 6, 4); ctx.lineTo(x, 13); ctx.closePath(); ctx.fill();
        const info = this.ectKinds.get(e);
        const lbl = info ? { ves: "VES", sves: "SVES" }[info.kind] || t("lisälyönti") : this.refined.has(e) ? t("lisälyönti") : t("lisälyönti") + " (≈)";
        ctx.font = "600 11px " + css("--font");
        const text = info && info.run ? `${lbl} · ${t("sarja")}` : info && info.couplet ? `${lbl} · ${t("pari")}` : lbl;
        if (x + 8 > lastLabelEnd + 6) { ctx.fillText(text, x + 8, 13); lastLabelEnd = x + 8 + ctx.measureText(text).width; }
        ctx.restore();
      }
      // sample dots when zoomed in far enough to show the 7.7 ms resolution
      if (pxPerSec / d.fs > 5) {
        ctx.fillStyle = color;
        for (let i = 0; i < d.t.length; i++) {
          const x = (d.t[i] - start) * pxPerSec; if (x < -2 || x > w + 2) continue;
          ctx.beginPath(); ctx.arc(x, mid - (v[i] / 1000) * pxPerMv, 1.6, 0, Math.PI * 2); ctx.fill();
        }
      }
    } else {
      const inView = this.ectopics.filter((e) => e >= start && e <= end).length;
      $("#nv-dmeta").textContent = `${t("harvennettu (min/max)")}${this.ectopics.length ? ` · ${t("{0} lisälyöntiä tällä välillä", inView)}` : ""} · ${t("tuplaklikkaa tarkentaaksesi")}`;
      const n = d.min.length, bw = (d.end - d.start) / n;
      const cs = d.min.map((v, i) => (v == null ? null : (v + d.max[i]) / 2));
      // local baseline: moving median of bucket centres
      const base = cs.map((_, i) => { const win = cs.slice(Math.max(0, i - 40), i + 40).filter((x) => x != null).sort((a, b) => a - b); return win.length ? win[win.length >> 1] : 0; });
      ctx.strokeStyle = color; ctx.globalAlpha = this.ectopics.length ? 0.4 : 0.85; ctx.lineWidth = Math.max(1, (bw * pxPerSec));
      ctx.beginPath();
      for (let i = 0; i < n; i++) {
        if (d.min[i] == null) continue;
        const t = d.start + (i + 0.5) * bw; if (t < start || t > end) continue;
        const x = (t - start) * pxPerSec;
        ctx.moveTo(x, mid - ((d.max[i] - base[i]) / 1000) * pxPerMv);
        ctx.lineTo(x, mid - ((d.min[i] - base[i]) / 1000) * pxPerMv + 0.5);
      }
      ctx.stroke(); ctx.globalAlpha = 1;
      // compressed view: every ectopic beat as a thin line, clusters show up as dense bands
      ctx.save();
      // per-bucket count along the bottom (1 min buckets, or 10 s when zoomed to ≤ 5 min)
      if (this.ectopics.length) {
        const bucket = this.span > 300 ? 60 : 10, nbk = Math.ceil(this.span / bucket);
        const counts = new Array(nbk).fill(0);
        for (const e of this.ectopics) if (e >= start && e < end) counts[Math.floor((e - start) / bucket)]++;
        const top = Math.max(3, ...counts), bh = 34;
        ctx.fillStyle = tint("--bg-rgb", ".55"); ctx.fillRect(0, h - bh - 6, w, bh + 6);
        ctx.fillStyle = color;
        counts.forEach((c, i) => {
          if (!c) return;
          const hh = Math.max(2, (c / top) * bh), x0 = (i * bucket) * pxPerSec;
          ctx.fillRect(x0 + 0.5, h - 3 - hh, Math.max(1, bucket * pxPerSec - 1), hh);
        });
        ctx.font = "10px " + css("--mono"); ctx.fillStyle = tint("--ink-rgb", ".6");
        ctx.fillText(`max ${top} / ${bucket === 60 ? "min" : "10 s"}`, 6, h - bh - 10);
      }
      for (const e of this.ectopics) {
        if (e < start || e > end) continue;
        const x = Math.round((e - start) * pxPerSec) + 0.5;
        const info = this.ectKinds.get(e);
        ctx.strokeStyle = info && info.kind === "sves" ? css("--sves") : mark;
        ctx.globalAlpha = 0.8; ctx.lineWidth = 1;
        ctx.beginPath(); ctx.moveTo(x, 12); ctx.lineTo(x, h - 46); ctx.stroke();
        ctx.globalAlpha = 1; ctx.fillStyle = ctx.strokeStyle;
        ctx.beginPath(); ctx.moveTo(x - 3.5, 3); ctx.lineTo(x + 3.5, 3); ctx.lineTo(x, 10); ctx.closePath(); ctx.fill();
      }
      ctx.restore();
    }
    ctx.strokeStyle = tint("--ink-rgb", ".55"); ctx.lineWidth = 1.5;
    ctx.beginPath(); ctx.moveTo(14, mid + pxPerMv * 0.5); ctx.lineTo(14, mid - pxPerMv * 0.5); ctx.stroke();
    ctx.fillStyle = tint("--ink-rgb", ".55"); ctx.font = "11px " + css("--mono"); ctx.fillText("1 mV", 20, mid - pxPerMv * 0.5 + 10);
  }

  bind() {
    const tip = $("#tooltip");
    const tracks = ["#nv-posture", "#nv-hr", "#nv-ov"].map((s) => $(s));
    const tAt = (cv, ev) => clamp(((ev.clientX - cv.getBoundingClientRect().left) / cv.clientWidth) * this.dur, 0, this.dur);

    for (const cv of tracks) {
      cv.addEventListener("mousemove", (ev) => {
        const tm = tAt(cv, ev);
        const i = Math.floor((tm / this.dur) * this.d.hr.mean.length);
        const hr = this.d.hr.mean[i];
        const c = this.classes[Math.floor((tm / this.dur) * this.classes.length)];
        const inGap = this.d.gaps.some(([a, b]) => tm >= a && tm <= b);
        tip.innerHTML = `<span class="t">${fmt.clockSec(this.t0 + tm * 1000)}</span><br>${inGap ? t("ei dataa") : `${t("Syke")} <b>${hr != null ? Math.round(hr) : "–"}</b> bpm · ${c ? POSTURE[c].label : "–"}`}`;
        tip.style.display = "block";
        tip.style.left = `${Math.min(ev.clientX + 14, window.innerWidth - 180)}px`;
        tip.style.top = `${ev.clientY + 14}px`;
        $("#nv-cursor").textContent = fmt.clockSec(this.t0 + tm * 1000);
      });
      cv.addEventListener("mouseleave", () => { tip.style.display = "none"; $("#nv-cursor").textContent = ""; });
      cv.addEventListener("click", (ev) => { if (!(this.marking && cv.id === "nv-posture")) this.goto(tAt(cv, ev) - this.span / 2); });
    }
    // marking calibration segments by dragging on the posture strip
    const ps = $("#nv-posture");
    ps.addEventListener("pointerdown", (ev) => {
      if (!this.marking) return;
      ps.setPointerCapture(ev.pointerId);
      const t = tAt(ps, ev);
      this.pending = { start: t, end: t };
    });
    ps.addEventListener("pointermove", (ev) => { if (this.marking && this.pending && ev.buttons) { this.pending.end = tAt(ps, ev); this.drawTimeline(); } });
    ps.addEventListener("pointerup", (ev) => {
      if (!this.marking || !this.pending) return;
      const a = Math.min(this.pending.start, this.pending.end), b = Math.max(this.pending.start, this.pending.end);
      if (b - a < 20) { this.pending = null; this.drawTimeline(); return; } // ignore clicks / tiny drags
      this.askPosture(ev, Math.round(a), Math.round(b));
    });
    const ov = $("#nv-ov");
    let brushing = false;
    ov.addEventListener("mousedown", (ev) => { brushing = true; this.goto(tAt(ov, ev) - this.span / 2); });
    window.addEventListener("mouseup", () => { brushing = false; });
    ov.addEventListener("mousemove", (ev) => { if (brushing) this.goto(tAt(ov, ev) - this.span / 2); });

    const det = $("#nv-detail");
    let drag = null;
    det.addEventListener("pointerdown", (ev) => { this.pause(); drag = { x: ev.clientX, t: this.t }; det.setPointerCapture(ev.pointerId); det.classList.add("dragging"); });
    det.addEventListener("pointermove", (ev) => {
      if (!drag) return;
      const dt = ((drag.x - ev.clientX) / det.clientWidth) * this.span;
      this.t = clamp(drag.t + dt, 0, Math.max(0, this.dur - this.span));
      this.drawDetail(); this.drawOverview();
    });
    det.addEventListener("pointerup", () => { if (drag) { drag = null; det.classList.remove("dragging"); this.loadDetail(); } });
    // double-click: zoom to 10 s around that moment (handy after spotting a cluster at 30 min / 1 h)
    det.addEventListener("dblclick", (ev) => {
      const tm = this.t + ((ev.clientX - det.getBoundingClientRect().left) / det.clientWidth) * this.span;
      this.span = 10;
      this.el.querySelectorAll("#nv-spans button").forEach((b) => b.classList.toggle("on", +b.dataset.span === 10));
      this.goto(tm - 5);
    });
    det.addEventListener("wheel", (ev) => {
      if (Math.abs(ev.deltaX) > Math.abs(ev.deltaY)) {
        ev.preventDefault();
        this.pause();
        this.t = clamp(this.t + (ev.deltaX / det.clientWidth) * this.span, 0, Math.max(0, this.dur - this.span));
        this.drawDetail(); this.drawOverview(); this.loadDetail();
      }
    }, { passive: false });
    $("#nv-prev").onclick = () => this.goto(this.t - this.span * 0.8);
    if (this.ectopics.length) {
      $("#nv-eprev").onclick = () => this.jumpEctopic(-1);
      $("#nv-enext").onclick = () => this.jumpEctopic(1);
    }
    $("#nv-next").onclick = () => this.goto(this.t + this.span * 0.8);
    this.el.querySelectorAll("#nv-spans button").forEach((b) => (b.onclick = () => {
      if (+b.dataset.span > PLAY_MAX_SPAN) this.pause(); // long spans are min/max envelopes, not playable
      this.setSpan(+b.dataset.span);
    }));
    this.tick = (now) => this.playStep(now);
    $("#nv-play").onclick = () => this.togglePlay();
    this.el.querySelectorAll("#nv-speeds button").forEach((b) => (b.onclick = () => {
      this.speed = +b.dataset.speed;
      this.el.querySelectorAll("#nv-speeds button").forEach((x) => x.classList.toggle("on", x === b));
    }));
    // "stop at" and "slow at" findings exclude each other: turning one on turns the other off
    const stopBox = $("#nv-stopat"), slowBox = $("#nv-slowat");
    stopBox.onchange = () => { this.stopAt = stopBox.checked; if (this.stopAt) { this.slowAt = false; slowBox.checked = false; } };
    slowBox.onchange = () => { this.slowAt = slowBox.checked; if (this.slowAt) { this.stopAt = false; stopBox.checked = false; } };
    this.onKey = (ev) => {
      if (ev.key === "ArrowLeft") this.goto(this.t - this.span * 0.8);
      if (ev.key === "ArrowRight") this.goto(this.t + this.span * 0.8);
      if (ev.key === " " && !/^(INPUT|TEXTAREA|SELECT|BUTTON)$/.test(ev.target.tagName) && !ev.target.isContentEditable) {
        ev.preventDefault(); this.togglePlay();
      }
    };
    window.addEventListener("keydown", this.onKey);
    this.onResize = () => { if (!$("#nv-posture")) return; this.drawTimeline(); this.drawOverview(); this.drawDetail(); };
    window.addEventListener("resize", this.onResize);
  }
}

// ------------------------------------------------------------------ advanced viewer
// One-screen dashboard for reading a whole recording (aimed at ~1440 × 900): posture, the moment on
// the centre line and a findings list on top, the whole night below that, then a wide ECG with beat
// labels and RR intervals, and the analysis results along the bottom. Built on RecordingView, so the
// ECG, playback and timeline behave exactly as on the recording page.

const VW_SPANS = [5, 10, 30, 60, 300];
const VW_FILTERS = [
  ["all", "Kaikki"], ["ves", "VES"], ["sves", "SVES"], ["group", "Parit ja sarjat"],
  ["rhythm", "Rytmi"], ["rate", "Syke ja tauot"], ["symptom", "Oireet"],
  ["suggested", "Ehdotukset"], ["noise", "Pois jätetyt"],
];
// why a detection is not counted (set aside by the noise filter or by hand)
const ASIDE_WHY = { noise: "kohinaa viereisissä lyönneissä", lonely: "muoto ei toistu", belt: "vyö ei nähnyt lisälyöntiä", manual: "merkitty häiriöksi" };
const VW_COLOR = { ves: "var(--ves)", sves: "var(--sves)", group: "var(--ves)", rhythm: "var(--hrv)", rate: "var(--hr)", symptom: "var(--sym)", noise: "var(--muted)" };
const VW_KEYS = [
  ["Välilyönti", "Toista tai pysäytä"], ["← →", "Siirry taaksepäin tai eteenpäin"],
  ["↓ ↑ / N P", "Seuraava tai edellinen löydös"], ["#", "Siirry havaintoon numerolla"], ["V / S", "Seuraava VES tai SVES"],
  ["1–5", "Näkymän leveys 5 s – 5 min"], ["?", "Näytä tai piilota tämä ohje"],
  ["H", "Keskiviivan havainto häiriöksi (uudelleen: poista merkintä)"], ["Y", "Keskiviivan havainto varmaksi"],
  ["C", "Mittain päälle tai pois (myös Shift + veto)"], ["D", "RR-välit pisteinä tai tiheyskarttana"], ["Esc", "Poista mittaus"],
  ["M", "Näytä tai piilota valikko"], ["E", "Silmäystävällinen tila päälle tai pois"],
  ["Vedä", "Siirrä kohtaa koko tallenteen kaistoilla"],
  ["RR-pisteet", "Jokainen lyönti on piste: korkeus = edeltävä RR-väli."],
];
const PAUSE_MS = 2000; // pauses at least this long are listed as findings
// zoom ladder colours (hex, read from the theme): 10 min box, 2 min box, ECG window
const ladder = (i) => css(["--l1", "--l2", "--l3"][i]);
const vwFont = (px) => px + (isEyesaver() ? 1 : 0); // canvas text one step larger in the eye-saver mode, like the small labels

function bsearch(a, x) { // first index with a[i] >= x
  let lo = 0, hi = a.length;
  while (lo < hi) { const m = (lo + hi) >> 1; if (a[m] < x) lo = m + 1; else hi = m; }
  return lo;
}

class ViewerView extends RecordingView {
  constructor(el, id, startAt = null) {
    super(el, id, startAt);
    this.filter = "all"; this.items = []; this.curItem = -1;
    try { this.rrMode = localStorage.getItem("openholter.rrmode") === "density" ? "density" : "dots"; } catch { this.rrMode = "dots"; }
  }

  async mount() {
    document.body.classList.add("viewer-mode");
    ViewerView.setupTopbar();
    this.el.innerHTML = `<div class="hint">${t("Ladataan…")}</div>`;
    const W = Math.max(400, Math.min(2400, Math.round(this.el.clientWidth - 140)));
    let list = [];
    try {
      [this.d, list] = await Promise.all([
        api(`/api/sessions/${encodeURIComponent(this.id)}?points=${W}`),
        api("/api/sessions").catch(() => []),
      ]);
    } catch (e) {
      this.el.innerHTML = `<a class="back" href="#/recordings">← ${t("Tallenteet")}</a><div class="hint">${t("Tallennetta ei voitu ladata ({0}).", esc(e.message))}</div>`;
      return;
    }
    if (this.dead) return;
    this.prepare();
    const d = this.d, m = d.meta, live = m.state === "recording";
    const day = fmt.dayTitle(this.t0);
    const opts = (Array.isArray(list) ? list : []).map((x) => x.meta).filter((x) => x && x.started_wall_ns)
      .sort((a, b) => b.started_wall_ns - a.started_wall_ns)
      .map((x) => {
        const t0 = x.started_wall_ns / 1e6, dy = fmt.dayTitle(t0);
        const end = x.ended_wall_ns ? x.ended_wall_ns / 1e6 : null;
        const label = `${dy.wd} ${dy.date} · ${end ? fmt.range(t0, end) + " · " + fmt.dur((end - t0) / 1000) : fmt.clock(t0) + " – " + t("käynnissä")}`;
        // only the weekday is capitalised (CSS capitalize would also turn "min" into "Min")
        return `<option value="${esc(x.id)}" ${x.id === this.id ? "selected" : ""}>${esc(label.charAt(0).toUpperCase() + label.slice(1))}</option>`;
      }).join("");

    this.el.innerHTML = `
      <div class="vw" id="vw">
        <div class="vw-head">
          <a class="back" href="#/recording/${encodeURIComponent(this.id)}" title="${t("Tavallinen tallennenäkymä")}">←</a>
          <select id="vw-sel" aria-label="${t("Tallenne")}">${opts || `<option>${esc(day.wd)} ${esc(day.date)}</option>`}</select>
          <span class="vw-sub">${live ? t("tallennus käynnissä") : fmt.dur(this.dur)} · ${esc(m.device?.name || "")}</span>
          <span class="spacer"></span>
          <span class="vw-hover num" id="nv-cursor"></span>
          <button class="btn sm" id="vw-tpl-btn" aria-pressed="false" title="${t("Lyönnit ryhmiteltynä QRS-muodon mukaan. Uusi painallus palauttaa löydökset.")}"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M2 13h3l2-7 3 13 3-9 2 3h7"/></svg>${t("Lyöntimuodot")}</button>
          <button class="btn sm" id="vw-eye" aria-pressed="${isEyesaver()}" title="${t("Silmäystävällinen tila pitkään katseluun: himmeämmät värit, ei hehkua, isompi teksti")}"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M2.5 12s3.5-6.5 9.5-6.5 9.5 6.5 9.5 6.5-3.5 6.5-9.5 6.5S2.5 12 2.5 12z"/><circle cx="12" cy="12" r="2.8"/></svg>${t("Silmäystävällinen")}</button>
          <button class="btn sm" id="vw-help-btn" aria-expanded="false" title="${t("Pikanäppäimet")} (?)">?</button>
          <button class="btn sm" id="vw-menu" aria-label="${t("Näytä valikko")}" title="${t("Näytä valikko")} (M)"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" aria-hidden="true"><path d="M4 7h16M4 12h16M4 17h16"/></svg></button>
          <button class="btn sm" id="nv-pdf" ${live ? "disabled" : ""}>${t("PDF-raportti")}</button>
        </div>
        <div class="vw-help" id="vw-help" hidden>
          <div class="vw-k">${t("Pikanäppäimet")}</div>
          ${VW_KEYS.map(([k, v]) => `<div><kbd>${t(k)}</kbd><span>${t(v)}</span></div>`).join("")}
        </div>

        <div class="vw-top">
          <section class="card vw-pose">
            <div class="vw-k">${t("Asento")}</div>
            <div class="vw-fig" id="vw-fig"></div>
            <div class="vw-pose-l" id="vw-pose-l">–</div>
          </section>
          <section class="card vw-now">
            <div class="vw-k">${t("Keskiviivan kohta")}</div>
            <div class="vw-now-grid" id="vw-now"></div>
          </section>
          <section class="card vw-find">
            <div class="vw-find-head">
              <div class="vw-chips" id="vw-chips"></div>
              <label class="vw-jump" title="${t("Kirjoita havainnon numero ja paina Enter")}">#<input id="vw-jump" type="text" inputmode="numeric" pattern="[0-9]*" autocomplete="off" aria-label="${t("Siirry havaintoon numero")}"></label></div>
            <div class="vw-sugg" id="vw-sugg" hidden></div>
            <div class="vw-list" id="vw-list"><div class="hint">${t("Ladataan…")}</div></div>
            <div class="vw-tpl" id="vw-tpl" hidden></div>
          </section>
        </div>

        <section class="card vw-over">
          <div class="track posture"><span class="lbl">${t("Asento")}</span><canvas id="nv-posture"></canvas></div>
          <div class="track hr"><span class="lbl">${t("Syke")}</span><canvas id="nv-hr"></canvas></div>
          <div class="track resp"><span class="lbl">${t("Hengitys")}</span><canvas id="vw-resp" title="${t("Hengitystiheys minuutin jaksoissa. Haalea = vain yksi lähde. Aukko = ei luotettavaa arviota.")}"></canvas></div>
          <div class="track rr"><span class="lbl">${t("RR-välit")}<button class="vw-rrmode" id="vw-rrmode" title="${t("Pisteet tai tiheyskartta")} (D)"></button></span><canvas id="vw-rr"></canvas></div>
          <div class="track axis"><span class="lbl">${t("Koko tallenne")}</span><canvas id="nv-axis"></canvas></div>
          <div class="track mid l1"><span class="lbl">10 min</span><canvas id="vw-mid" title="${t("Vedä siirtääksesi.")}"></canvas></div>
          <div class="track mid l2"><span class="lbl">2 min</span><canvas id="vw-ctx" title="${t("Vedä siirtääksesi.")}"></canvas></div>
          <canvas id="nv-ov" hidden></canvas>
        </section>

        <section class="card detail vw-ecg">
          <div class="vw-ecg-head">
            <span class="card-title">${t("EKG")}</span>
            <span class="num" id="nv-dt"></span>
            <span class="meta" id="nv-dmeta"></span>
            <div class="vw-mark" id="vw-mark" hidden></div>
            <button class="btn sm vw-cal-btn" id="vw-cal" aria-pressed="false" title="${t("Mittain: vedä EKG:n päällä mitataksesi välin (myös Shift + veto). Esc poistaa.")} (C)"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" aria-hidden="true"><path d="M5 4v16M19 4v16M5 12h14M8 9l-3 3 3 3M16 9l3 3-3 3"/></svg>${t("Mittain")}</button>
            <div class="seg vw-gain" id="vw-gain" title="${t("Vahvistus")}">${[0.5, 1, 2].map((g) => `<button data-gain="${g}" class="${g === 1 ? "on" : ""}">${10 * g}</button>`).join("")}<span class="vw-gain-u">mm/mV</span></div>
          </div>
          <div class="vw-ecg-wrap"><canvas id="nv-detail"></canvas>
            <span class="vw-centre-t num" id="vw-centre-t" aria-hidden="true"></span></div>
          <div class="foot">
            <button class="btn sm" id="nv-prev" title="${t("Taaksepäin")} (←)">‹</button>
            <button class="btn sm" id="nv-next" title="${t("Eteenpäin")} (→)">›</button>
            <div class="play-group">
              <button class="btn sm play" id="nv-play" title="${t("Toista")} (${t("välilyönti")})" aria-label="${t("Toista")}">${PLAY_SVG}</button>
              <div class="seg" id="nv-speeds" title="${t("Toistonopeus")}">${PLAY_SPEEDS.map((v) => `<button data-speed="${v}" class="${v === this.speed ? "on" : ""}">${v}×</button>`).join("")}</div>
              <label class="check" title="${t("Toisto pysähtyy lisälyöntiin ja oiremerkintään.")}"><input type="checkbox" id="nv-stopat" ${this.stopAt ? "checked" : ""}> ${t("Pysähdy havaintoon")}</label>
              <label class="check" title="${t("Toisto hidastuu 1×-nopeuteen {0} s ennen lisälyöntiä tai oiremerkintää ja {0} s sen jälkeen.", SLOW_S)}"><input type="checkbox" id="nv-slowat" ${this.slowAt ? "checked" : ""}> ${t("Hidasta havainnoissa")}</label>
            </div>
            <div class="seg" id="nv-spans">${VW_SPANS.map((v, i) => `<button data-span="${v}" title="${i + 1}">${v < 60 ? v + " s" : v / 60 + " min"}</button>`).join("")}</div>
            <div class="ect-nav" id="nv-enav" ${this.ectopics.length ? "" : "hidden"}>
              <button class="btn sm" id="nv-eprev" title="${t("Edellinen havainto")} (P)">‹</button>
              <span class="ect-count"><i></i><span id="nv-ecount"></span></span>
              <button class="btn sm" id="nv-enext" title="${t("Seuraava havainto")} (N)">›</button>
            </div>
          </div>
        </section>

        <div class="vw-stats" id="vw-stats"></div>
      </div>`;

    this.fit();
    this.t = this.startAt != null && isFinite(this.startAt)
      ? clamp(this.startAt - this.span / 2, 0, Math.max(0, this.dur - this.span))
      : Math.min(Math.max(0, this.dur - this.span), 1800);
    this.startAt = null;
    this.renderChips();
    this.renderStats();
    this.drawTimeline();
    this.ovData = null; // the whole-night ECG row is replaced by the ±5 min strip
    if (this.dead) return;
    this.drawOverview();
    this.bind();
    this.bindViewer();
    this.setSpan(10);
    this.initFigure();
    this.loadOrientation();
    this.loadBeats();
    this.loadResp();
    this.renderFindings();
  }

  // breathing rate per 60 s window (computed once on the server and cached)
  loadResp() {
    api(`/api/sessions/${encodeURIComponent(this.id)}/respiration`).then((r) => {
      if (this.dead) return;
      this.resp = r;
      this.renderStats(); this.drawOverview(); this.updateNow();
    }).catch(() => { this.resp = { rows: [], summary: {} }; this.drawResp(); });
  }

  respAt(c) {
    const rows = this.resp && this.resp.rows; if (!rows || !rows.length) return null;
    const step = this.resp.step_s || 30;
    let best = null, bd = step;
    for (const r of rows) { const d = Math.abs(r.t - c); if (d < bd && r.rate != null) { bd = d; best = r; } }
    return best;
  }

  drawResp() {
    const cv = $("#vw-resp"); if (!cv) return;
    const { ctx, w, h } = setupCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    const lo = 4, hi = 30, Y = (v) => 3 + (1 - (clamp(v, lo, hi) - lo) / (hi - lo)) * (h - 6);
    ctx.font = `${vwFont(10)}px ` + css("--mono"); ctx.fillStyle = css("--faint"); ctx.strokeStyle = css("--line"); ctx.lineWidth = 1;
    for (const v of [10, 20]) { ctx.beginPath(); ctx.moveTo(0, Math.round(Y(v)) + 0.5); ctx.lineTo(w, Math.round(Y(v)) + 0.5); ctx.stroke(); ctx.fillText(String(v), 3, Y(v) - 2); }
    const rows = (this.resp && this.resp.rows) || [];
    if (!this.resp) { ctx.fillStyle = css("--muted"); ctx.fillText(t("Lasketaan hengitystä…"), 30, h / 2 + 4); return; }
    const step = this.resp.step_s || 30, col = css("--l2");
    ctx.lineWidth = 1.8; ctx.lineJoin = "round";
    for (const q of ["fair", "good"]) { // the less certain parts first and faint, then the sure ones on top
      ctx.strokeStyle = col; ctx.globalAlpha = q === "good" ? 1 : 0.4;
      ctx.beginPath(); let prev = null;
      for (const r of rows) {
        const ok = r.rate != null && (q === "fair" || r.quality === "good");
        if (!ok) { prev = null; continue; }
        const x = this.X(r.t, w), y = Y(r.rate);
        if (prev && r.t - prev.t <= step * 1.5) ctx.lineTo(x, y); else ctx.moveTo(x, y);
        prev = r;
      }
      ctx.stroke();
    }
    ctx.globalAlpha = 1;
    this.drawGaps(ctx, w, h);
    const xc = Math.round(this.X(this.t + this.span / 2, w)) + 0.5;
    ctx.strokeStyle = css("--l3"); ctx.globalAlpha = 0.8; ctx.lineWidth = 1;
    ctx.beginPath(); ctx.moveTo(xc, 0); ctx.lineTo(xc, h); ctx.stroke(); ctx.globalAlpha = 1;
  }

  unmount() {
    super.unmount();
    document.body.classList.remove("viewer-mode", "topbar-open");
    if (this.fig) { this.fig.dispose(); this.fig = null; }
  }

  onTheme() {
    super.onTheme();
    if (this.tpl && this.findTab === "tpl") this.renderTemplates();
  }

  setEyesaver(on) {
    Eyesaver.set(on);
    $("#vw-eye").setAttribute("aria-pressed", String(on));
    this.rrCache = null;
    this.drawTimeline(); this.drawOverview(); this.drawDetail();
    if (this.tpl && this.findTab === "tpl") this.renderTemplates();
  }

  // the top bar is hidden in the viewer; a thin strip along the top edge brings it back
  static setupTopbar() {
    if (document.getElementById("topbar-peek")) return;
    const peek = document.createElement("div");
    peek.id = "topbar-peek";
    document.body.appendChild(peek);
    const bar = document.querySelector(".topbar");
    let timer = null;
    peek.addEventListener("mouseenter", () => { clearTimeout(timer); document.body.classList.add("topbar-open"); });
    bar.addEventListener("mouseenter", () => clearTimeout(timer));
    bar.addEventListener("mouseleave", () => { timer = setTimeout(() => document.body.classList.remove("topbar-open"), 350); });
  }

  // the dashboard fills the window below the top bar (it scrolls only on very small screens)
  fit() {
    const vw = $("#vw"); if (!vw) return;
    vw.style.height = `${Math.max(760, window.innerHeight - vw.getBoundingClientRect().top - window.scrollY - 12)}px`;
  }

  async initFigure() {
    const el = $("#vw-fig"); if (!el) return;
    this.fig = await Figure3D.create(el, { interactive: false });
    if (this.dead) { if (this.fig) this.fig.dispose(); this.fig = null; return; }
    if (!this.fig) el.innerHTML = postureFigure("supine");
    this.updateNow();
  }

  // ---------------------------------------------------------------- beats

  loadBeats() {
    const rr = $("#vw-rr");
    this.beatsNote = t("Ladataan lyöntejä…");
    this.drawRR();
    // recordings analysed before beat lists were saved get them computed once (can take a while)
    const slow = setTimeout(() => { this.beatsNote = t("Lasketaan lyöntejä ensimmäistä kertaa…"); this.drawRR(); }, 1500);
    api(`/api/sessions/${encodeURIComponent(this.id)}/beats`).then((b) => {
      clearTimeout(slow);
      if (this.dead) return;
      this.setBeats(b.t_ms || []);
      this.renderFindings(); this.renderStats(); this.drawOverview(); this.drawDetail();
    }).catch((e) => {
      clearTimeout(slow);
      this.beatsNote = t("Lyöntilistaa ei saatu ({0}).", e.message); this.drawRR();
      this.renderFindings();
    });
  }

  setBeats(ms) {
    this.beatsMs = ms; // kept for redrawing the labels after a hand mark
    const n = ms.length, b = new Float64Array(n);
    for (let i = 0; i < n; i++) b[i] = ms[i] / 1000;
    this.beats = b;
    // kind per beat: 0 = normal, 1 = VES, 2 = SVES (from the analysis details, matched by time)
    const kind = new Int8Array(n);
    this.beatDet = new Map(); // beat index -> analysis detail
    for (const dt of (this.ect && this.ect.details) || []) {
      const i = bsearch(b, dt.t - 0.004);
      if (i < n && Math.abs(b[i] - dt.t) < 0.01) { kind[i] = dt.kind === "sves" ? 2 : 1; this.beatDet.set(i, dt); }
    }
    this.beatKind = kind;
    this.beatMarked = new Set(); // beats marked as noise by hand: "×" under the ECG
    for (const e of (this.ect && this.ect.set_aside) || []) {
      if (e.reason !== "manual") continue;
      const i = bsearch(b, e.t - 0.004);
      if (i < n && Math.abs(b[i] - e.t) < 0.01) this.beatMarked.add(i);
    }
    // RR before each beat (ms); NaN across data gaps or when implausible
    const rr = new Float64Array(n).fill(NaN);
    const gaps = this.d.gaps || [];
    let g = 0;
    for (let i = 1; i < n; i++) {
      const a = b[i - 1], c = b[i];
      while (g < gaps.length && gaps[g][1] < a) g++;
      const crossesGap = g < gaps.length && gaps[g][0] < c && gaps[g][1] > a;
      const v = (c - a) * 1000;
      if (!crossesGap && v >= 200 && v <= 10000) rr[i] = v;
    }
    this.rr = rr;
    // heart rate extremes over 8 beats, longest pauses
    let hiI = -1, loI = -1, hiV = 0, loV = Infinity, sum = 0, cnt = 0;
    const K = 8;
    for (let i = 1; i < n; i++) {
      if (!isNaN(rr[i])) { sum += rr[i]; cnt++; }
      if (i > K && !isNaN(rr[i - K])) { sum -= rr[i - K]; cnt--; }
      if (i >= K && cnt === K) {
        const hr = 60000 / (sum / K);
        if (hr > hiV) { hiV = hr; hiI = i; }
        if (hr < loV) { loV = hr; loI = i; }
      }
    }
    this.hrMax = hiI >= 0 ? { t: b[hiI], v: hiV } : null;
    this.hrMin = loI >= 0 ? { t: b[loI], v: loV } : null;
    const pauses = [];
    for (let i = 1; i < n; i++) if (rr[i] >= PAUSE_MS) pauses.push({ t: b[i - 1], v: rr[i] });
    pauses.sort((x, y) => y.v - x.v);
    this.pauses = pauses.slice(0, 25);
    let longest = 0, lt = null;
    for (let i = 1; i < n; i++) if (rr[i] > longest) { longest = rr[i]; lt = b[i - 1]; }
    this.longest = lt != null ? { t: lt, v: longest } : null;
    this.rrCache = null;
  }

  nearestBeat(tc) {
    const b = this.beats; if (!b || !b.length) return -1;
    const i = bsearch(b, tc);
    if (i >= b.length) return b.length - 1;
    if (i > 0 && tc - b[i - 1] < b[i] - tc) return i - 1;
    return i;
  }

  // ---------------------------------------------------------------- findings

  buildItems() {
    const items = [], ect = this.ect || {};
    const kindName = (k) => ({ ves: "VES", sves: "SVES" }[k] || t("VES ja SVES"));
    for (const s of this.symptoms) items.push({ t: s.t, tags: ["symptom"], c: "symptom", label: t("Oiremerkintä"), sub: s.note || "" });
    for (const r of ect.runs || []) {
      items.push({ t: r.start, tags: ["group", r.kind === "sves" ? "sves" : "ves"], c: r.kind === "sves" ? "sves" : "ves",
        label: t("Sarja: {0} lyöntiä", r.beats), sub: `${kindName(r.kind)} · ${r.rate_bpm}/min${r.in_af ? " · " + t("epäsäännöllisellä jaksolla") : ""}` });
    }
    for (const a of ect.af_episodes || []) {
      items.push({ t: a.start, tags: ["rhythm"], c: "rhythm", label: t("Epäsäännöllinen rytmi"), sub: fmt.dur(a.duration_s) });
    }
    let lastPair = -1e9;
    for (const d of ect.details || []) {
      const k = d.kind === "sves" ? "sves" : "ves";
      if (d.run) continue; // shown as part of its run
      const tags = d.mark === "suggested" ? ["suggested"] : [];
      if (d.couplet) {
        if (d.t - lastPair < 2.5) continue; // second beat of the pair
        lastPair = d.t;
        items.push({ t: d.t, tags: ["group", k, ...tags], c: k, label: t("Pari"), sub: kindName(d.kind), st: markState(d), det: d });
        continue;
      }
      items.push({ t: d.t, tags: [k, ...tags], c: k, label: kindName(d.kind),
        sub: d.premature === false ? t("muodon perusteella") : "", st: markState(d), det: d });
    }
    for (const e of ect.set_aside || []) {
      if (e.reason === "manual") { // marked as noise by hand: stays in place with its number, not counted
        const k = e.kind === "sves" ? "sves" : "ves";
        items.push({ t: e.t, tags: [k, "noise"], c: "noise", label: kindName(e.kind), marked: true, det: e, sub: "", st: "noise" });
        continue;
      }
      items.push({ t: e.t, tags: ["noise"], c: "noise", label: t("Pois jätetty"), aside: true, det: e,
        sub: `${kindName(e.kind)} · ${t(ASIDE_WHY[e.reason] || "kohinaa")}` });
    }
    if (this.hrMax) items.push({ t: this.hrMax.t, tags: ["rate"], c: "rate", label: t("Suurin syke"), sub: `${Math.round(this.hrMax.v)} bpm` });
    if (this.hrMin) items.push({ t: this.hrMin.t, tags: ["rate"], c: "rate", label: t("Pienin syke"), sub: `${Math.round(this.hrMin.v)} bpm` });
    for (const p of this.pauses || []) {
      items.push({ t: p.t, tags: ["rate"], c: "rate", label: t("Tauko"), sub: `${dec(p.v / 1000, 1)} s` });
    }
    items.sort((a, b) => a.t - b.t);
    let n = 0; // fixed numbers in time order, the same with any filter; set-aside ones are not counted
    items.forEach((x) => { x.n = x.aside ? null : ++n; });
    this.allItems = items;
    this.numbered = n;
  }

  renderChips() {
    const el = $("#vw-chips"); if (!el) return;
    this.buildItems();
    // counts match the analysis: a beat marked as noise is listed but not counted (except under "Left out")
    const n = (f) => (f === "all" ? this.numbered : this.allItems.filter((x) => x.tags.includes(f) && (f === "noise" || !x.marked)).length);
    el.innerHTML = VW_FILTERS.map(([f, label]) => {
      const c = n(f);
      return c || f === "all" || f === this.filter
        ? `<button class="vw-chip ${f === this.filter ? "on" : ""}" data-f="${f}">${t(label)} <b>${c}</b></button>` : "";
    }).join("");
    el.querySelectorAll("[data-f]").forEach((b) => (b.onclick = () => this.setFilter(b.dataset.f)));
  }

  setFilter(f) {
    this.filter = f;
    this.renderFindings();
  }

  renderFindings() {
    const el = $("#vw-list"); if (!el) return;
    this.renderChips();
    this.items = this.filter === "all" ? this.allItems.filter((x) => !x.aside) : this.allItems.filter((x) => x.tags.includes(this.filter));
    if (!this.ect) {
      el.innerHTML = `<div class="hint">${t("Tallennetta ei ole vielä analysoitu. Analyysi tehdään tallennenäkymästä tai päivittäisen ajon yhteydessä.")}</div>`;
      return;
    }
    el.innerHTML = this.items.length
      ? this.items.map((x, i) => `<button class="vw-item${x.aside ? " aside" : ""}${x.marked ? " marked" : ""}${x.tags.includes("suggested") ? " sugg" : ""}" data-i="${i}">
          <span class="vw-n num">${x.n ? "#" + x.n : "–"}</span>
          <span class="num">${fmt.clockSec(this.t0 + x.t * 1000)}</span>
          <i style="background:${VW_COLOR[x.c]}"></i>
          <span class="vw-item-l">${esc(x.label)}</span><span class="vw-item-s">${esc(x.sub)}</span>
          <span class="vw-st ${x.st || ""}"${x.st && VW_STATE[x.st][1] ? ` title="${esc(t(VW_STATE[x.st][1]))}"` : ""}>${x.st ? `<span>${esc(t(VW_STATE[x.st][0]))}</span>` : ""}</span>
          <span class="vw-belt">${x.det && x.det.belt === "confirms" ? `<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round" role="img" aria-label="${esc(t("Vyön oma sykemittaus vahvistaa lyönnin"))}"><title>${esc(t("Vyön oma sykemittaus vahvistaa lyönnin"))}</title><path d="M5 12.5l4.5 4.5L19 7.5"/></svg>` : ""}</span></button>`).join("")
      : `<div class="hint">${t("Ei löydöksiä tällä suodattimella.")}</div>`;
    el.querySelectorAll("[data-i]").forEach((b) => (b.onclick = () => this.gotoItem(+b.dataset.i)));
    this.curItem = -1;
    this.markItem();
    this.updateEctopicCount();
    this.renderMarkBar();
    const nav = $("#nv-enav"); if (nav) nav.hidden = !this.allItems.length;
  }

  // jump to finding #n (shows all findings again if the filter hides it)
  gotoNumber(n) {
    const x = (this.allItems || []).find((it) => it.n === n);
    if (!x) { toast(t("Havaintoa #{0} ei ole. Numerot ovat 1–{1}.", n, (this.allItems || []).length)); return; }
    if (!x.tags.includes(this.filter) && this.filter !== "all") this.setFilter("all");
    else if (this.filter === "all" && !this.items.includes(x)) this.setFilter("all");
    this.gotoItem(this.items.indexOf(x));
  }

  // in the viewer the ‹ › navigator steps through the numbered findings, so its count matches the list
  jumpEctopic(dir) { this.stepItem(dir); }

  updateEctopicCount() {
    const el = $("#nv-ecount"); if (!el) return;
    const x = this.curItem >= 0 ? this.items[this.curItem] : null, total = this.numbered || 0;
    el.textContent = x ? (x.n ? t("Havainto #{0}/{1}", x.n, total) : t("Pois jätetty")) : t("Havainnot {0}", total);
  }

  gotoItem(i) {
    const x = this.items[i]; if (!x) return;
    if (this.span > 30) this.setSpan(10);
    this.glide(x.t - this.span / 2);
  }

  stepItem(dir) {
    if (!this.items.length) return;
    const c = this.t + this.span / 2;
    let i;
    if (dir > 0) { i = this.items.findIndex((x) => x.t > c + 0.3); if (i < 0) i = 0; }
    else { i = -1; for (let k = this.items.length - 1; k >= 0; k--) if (this.items[k].t < c - 0.3) { i = k; break; } if (i < 0) i = this.items.length - 1; }
    this.gotoItem(i);
  }

  stepKind(kind) { // next beat of one kind, independent of the list filter
    const c = this.t + this.span / 2;
    const ts = ((this.ect && this.ect.details) || []).filter((d) => d.kind === kind).map((d) => d.t);
    if (!ts.length) { toast(t("Ei {0}-lyöntejä tässä tallenteessa.", kind.toUpperCase())); return; }
    const nx = ts.find((x) => x > c + 0.3);
    if (this.span > 30) this.setSpan(10);
    this.glide((nx != null ? nx : ts[0]) - this.span / 2);
  }

  // highlight the finding on the centre line and keep it in view
  markItem() {
    const el = $("#vw-list"); if (!el) return;
    const c = this.t + this.span / 2;
    let best = -1, bd = Math.min(1.5, this.span / 4);
    this.items.forEach((x, i) => { const d = Math.abs(x.t - c); if (d < bd) { bd = d; best = i; } });
    if (best === this.curItem) return;
    el.querySelector(".vw-item.on")?.classList.remove("on");
    this.curItem = best;
    this.updateEctopicCount();
    this.renderMarkBar();
    if (best >= 0) {
      const b = el.querySelector(`[data-i="${best}"]`);
      if (b) { b.classList.add("on"); b.scrollIntoView({ block: "nearest" }); }
    }
  }

  // ---------------------------------------------------------------- hand marks on extra beats

  // the detection on the centre line (a counted or a set-aside extra beat), if any
  markTarget() {
    const x = this.curItem >= 0 ? this.items[this.curItem] : null;
    return x && x.det ? x : null;
  }

  // marking of the centre-line beat sits in the ECG header; the suggestions row (about the list)
  // stays in the findings card above the list, only while there are suggestions
  renderMarkBar() {
    const el = $("#vw-mark"), sg = $("#vw-sugg"); if (!el) return;
    const x = this.markTarget(), ect = this.ect || {};
    if (x) {
      const d = x.det, m = d.mark || (d.reason === "manual" ? "noise" : "");
      el.innerHTML = `<span class="vw-mark-l num">${x.n ? "#" + x.n : t("Pois jätetty")} · ${fmt.clockSec(this.t0 + d.t * 1000)}</span>
        <div class="seg" role="group" aria-label="${t("Merkintä")}">
          <button class="${m === "noise" ? "on" : ""}" data-mk="noise" aria-pressed="${m === "noise"}" title="${t("Ei lisälyönti vaan häiriö: ei lasketa lukuihin")} (H)">${t("Häiriö")}</button>
          <button class="${m === "sure" ? "on" : ""}" data-mk="sure" aria-pressed="${m === "sure"}" title="${x.aside ? t("Lisälyönti: palautetaan lukuihin") : t("Tarkistettu lisälyönti")} (Y)">${t("Varma")}</button>
        </div>
        <button class="btn sm" data-mk="similar" title="${t("Etsi samanmuotoiset havainnot ja merkitse ne ehdotuksiksi")}">${t("Merkitse samankaltaiset")}</button>`;
    }
    el.hidden = !x;
    const sugg = (ect.details || []).filter((y) => y.mark === "suggested").length;
    if (sg) {
      sg.innerHTML = sugg ? `<span>${t("{0} ehdotusta häiriöksi", sugg)}</span>
        <button class="btn sm" data-mk="accept">${t("Hyväksy")}</button>
        <button class="btn sm" data-mk="reject">${t("Hylkää")}</button>` : "";
      sg.hidden = !sugg || this.findTab === "tpl";
    }
    for (const box of [el, sg]) box && box.querySelectorAll("[data-mk]").forEach((b) => (b.onclick = () => this.markAction(b.dataset.mk)));
  }

  async markAction(what) {
    const id = encodeURIComponent(this.id), x = this.markTarget();
    let advance = false; // a new Häiriö/Varma verdict moves on to the next finding, so a list goes quickly
    try {
      if (what === "accept" || what === "reject") {
        await api(`/api/sessions/${id}/marks/suggestions`, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ accept: what === "accept" }) });
        toast(what === "accept" ? t("Ehdotukset merkittiin häiriöiksi.") : t("Ehdotukset hylättiin."));
      } else if (!x) {
        return;
      } else if (what === "similar") {
        const r = await api(`/api/sessions/${id}/marks/similar`, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ t: x.det.t }) });
        toast(r.suggested ? t("{0} samankaltaista merkittiin ehdotuksiksi. Hyväksy tai hylkää ne listan alta.", r.suggested)
          : r.found ? t("Samankaltaiset on jo merkitty.") : t("Samankaltaisia havaintoja ei löytynyt."));
      } else {
        const cur = x.det.mark || (x.det.reason === "manual" ? "noise" : "");
        await api(`/api/sessions/${id}/marks`, { method: "PUT", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ t: x.det.t, mark: cur === what ? null : what }) });
        advance = cur !== what; // taking a mark back (same button again) stays put, so it can be corrected
      }
    } catch (e) {
      toast(t("Merkintä epäonnistui: {0}", e.message));
      return;
    }
    await this.refreshAnalysis();
    if (advance) {
      const i = this.items.findIndex((y) => y.t > x.t + 0.3);
      if (i >= 0) this.gotoItem(i); else toast(t("Tämä oli listan viimeinen havainto."));
    }
    if (what === "similar" && (this.ect.details || []).some((d) => d.mark === "suggested")) this.setFilter("suggested");
  }

  // marks change the counts on the server: read the analysis again and redraw what depends on it
  async refreshAnalysis() {
    const a = await api(`/api/sessions/${encodeURIComponent(this.id)}/analysis`).catch(() => null);
    if (!a || this.dead) return;
    this.d.analysis = a;
    const ectRes = a.result && (a.result.ectopy || a.result.ectopy_rr);
    this.ect = ectRes || null;
    this.ectopics = ectRes ? ectRes.events.slice().sort((p, q) => p - q) : [];
    this.ectKinds = new Map((ectRes && ectRes.details || []).map((y) => [y.t, y]));
    if (this.beatsMs) this.setBeats(this.beatsMs);
    this.renderFindings();
    this.renderStats();
    this.drawTimeline();
    this.drawOverview();
    this.drawDetail();
  }

  // ---------------------------------------------------------------- panels

  updateNow() {
    const el = $("#vw-now"); if (!el) return;
    const now = performance.now();
    if (this.playing && now - (this._nowAt || 0) < 100) return; // 10 updates a second is plenty while playing
    this._nowAt = now;
    const c = this.t + this.span / 2;
    const tile = (k, v, cls = "") => `<div class="vw-tile ${cls}"><span>${k}</span><b class="num">${v}</b></div>`;
    let hr = "–", rrv = "–", beat = "–", prem = "–", beatCls = "";
    const i = this.nearestBeat(c);
    if (i >= 0 && Math.abs(this.beats[i] - c) < 2) {
      const vals = [];
      for (let k = Math.max(1, i - 4); k <= Math.min(this.beats.length - 1, i + 4); k++) if (!isNaN(this.rr[k])) vals.push(this.rr[k]);
      vals.sort((a, b) => a - b);
      if (vals.length >= 3) hr = `${Math.round(60000 / vals[vals.length >> 1])}<small>bpm</small>`;
      if (!isNaN(this.rr[i])) rrv = `${Math.round(this.rr[i])}<small>ms</small>`;
      const k = this.beatKind[i];
      const det = k ? this.beatDet.get(i) : null;
      beat = this.beatMarked && this.beatMarked.has(i) ? t("häiriö") : k === 1 ? "VES" : k === 2 ? "SVES" : t("normaali");
      if (det && det.run) beat += `<small>${t("sarja")}</small>`; else if (det && det.couplet) beat += `<small>${t("pari")}</small>`; // the qualifier small, so it fits
      beatCls = k === 1 ? "ves" : k === 2 ? "sves" : "";
      if (k && !isNaN(this.rr[i]) && vals.length >= 3) prem = `${Math.round((this.rr[i] / vals[vals.length >> 1]) * 100)}<small>%</small>`;
    } else if (this.d.hr && this.d.hr.mean.length) {
      const v = this.d.hr.mean[Math.floor((c / this.dur) * this.d.hr.mean.length)];
      if (v != null) hr = `${Math.round(v)}<small>bpm</small>`;
    }
    const sym = this.symptoms.find((s) => Math.abs(s.t - c) < 1.5);
    const br = this.respAt(c);
    el.innerHTML = tile(t("Syke"), hr) + tile(t("RR-väli"), rrv) + tile(t("RR / tavallinen"), prem)
      + tile(t("Lyönti"), beat, beatCls)
      + tile(t("Hengitys"), br ? `${dec(br.rate, 0)}<small>/min</small>` : "–", br && br.quality !== "good" ? "faint" : "")
      + tile(t("Oire"), sym ? `<span class="sym-dot"></span>` : "–", sym ? "sym" : "");
    // posture
    let name = this.classes[Math.floor(clamp(c / this.dur, 0, 0.9999) * this.classes.length)] || null;
    let roll = null;
    if (this.orient) {
      const s = clamp(Math.floor(c), 0, this.orient.cls.length - 1);
      name = this.orient.cls[s] >= 0 ? this.orient.names[this.orient.cls[s]] : null;
      roll = this.rollAt(c);
    }
    const pl = $("#vw-pose-l");
    if (pl) {
      const info = name ? POSTURE[name] : null;
      pl.innerHTML = info ? `<i class="sw" style="background:var(${info.color})"></i>${info.label}${roll != null && name !== "upright" ? ` <span class="num faint">${Math.round(roll)}°</span>` : ""}`
        : `<span class="faint">${t("Ei asentotietoa")}</span>`;
    }
    if (this.fig) {
      const known = name && POSE[name];
      this.fig.setGhost(!known);
      if (known) {
        const r = roll != null && name !== "upright" ? roll : POSE[name][0];
        this.fig.setPose(r, POSE[name][1]);
      }
    }
    this.markItem();
  }

  renderStats() {
    const el = $("#vw-stats"); if (!el) return;
    const ar = this.d.analysis && this.d.analysis.result, s = this.d.summary || {}, e = this.ect || {};
    const beats = e.method === "ecg" ? e.beats : null;
    const pctTxt = (x) => (x == null ? "–" : `${dec(x * 100, x * 100 < 1 ? 2 : 1)} %`);
    const tile = (k, v, sub, act = "", ic = "") => {
      const inner = `<span>${ic ? icon(ic) : ""}<em>${k}</em></span><b class="num">${v}</b><small>${sub || "&nbsp;"}</small>`;
      return act ? `<button class="vw-stat act" data-act="${act}">${inner}</button>` : `<div class="vw-stat">${inner}</div>`;
    };
    const hrv = ar && ar.hrv;
    const before = [...el.querySelectorAll(".vw-stat b.num")].map((b) => b.textContent);
    el.innerHTML = [
      tile(t("Syke min / keski / max"),
        `${this.hrMin ? Math.round(this.hrMin.v) : s.hr_min ?? "–"} / ${s.hr_mean ? Math.round(s.hr_mean) : "–"} / ${this.hrMax ? Math.round(this.hrMax.v) : s.hr_max ?? "–"}`,
        this.hrMax ? t("max klo {0}", fmt.clock(this.t0 + this.hrMax.t * 1000)) : "bpm", this.hrMax ? `goto:${this.hrMax.t}` : "", "heart"),
      tile(t("Lyöntejä"), beats != null ? fmt.int(beats) : "–", e.method === "ecg" ? t("EKG:n R-piikit") : "", "", "hash"),
      tile("VES", e.ves != null ? fmt.int(e.ves) : "–", beats ? pctTxt(e.ves / beats) + " " + t("lyönneistä") : "", e.ves ? "filter:ves" : "", "dot:--ves"),
      tile("SVES", e.sves != null ? fmt.int(e.sves) : "–", beats ? pctTxt(e.sves / beats) + " " + t("lyönneistä") : "", e.sves ? "filter:sves" : "", "dot:--sves"),
      tile(t("Parit / sarjat"), `${e.couplets ?? "–"} / ${(e.runs || []).length}`, t("vähintään 3 lisälyöntiä = sarja"), (e.couplets || (e.runs || []).length) ? "filter:group" : "", "layers"),
      tile(t("Epäsäännöllinen rytmi"), e.af_seconds != null ? fmt.dur(e.af_seconds) : "–", t("{0} jaksoa", (e.af_episodes || []).length), (e.af_episodes || []).length ? "filter:rhythm" : "", "shuffle"),
      tile(t("Pisin tauko"), this.longest ? `${dec(this.longest.v / 1000, 1)}<small>s</small>` : "–", this.longest ? t("klo {0}", fmt.clockSec(this.t0 + this.longest.t * 1000)) : "", this.longest ? `goto:${this.longest.t + this.longest.v / 2000}` : "", "hourglass"),
      (() => {
        const rs = this.resp && this.resp.summary;
        return tile(t("Hengitys"), rs && rs.median != null ? `${dec(rs.median, 0)}<small>/min</small>` : "–",
          rs && rs.median != null ? t("{0}–{1} /min, arvio {2} %:lle", dec(rs.p10, 0), dec(rs.p90, 0), Math.round(rs.covered * 100)) : "", "", "breath");
      })(),
      tile("RMSSD", hrv && hrv.rmssd_median != null ? `${Math.round(hrv.rmssd_median)}<small>ms</small>` : "–", t("5 min mediaani"), "", "hrv"),
      tile(t("Signaalin laatu"), s.quality_score != null ? `${fmt.pct(s.quality_score)}<small>%</small>` : "–", s.coverage != null ? t("tallennettu {0} %", fmt.pct(s.coverage, 1)) : "", "", "signal"),
    ].join("");
    if (before.length) el.querySelectorAll(".vw-stat b.num").forEach((b, i) => { if (!b.querySelector("small")) rollDigits(b, before[i]); });
    el.querySelectorAll("[data-act]").forEach((b) => (b.onclick = () => {
      const [k, v] = b.dataset.act.split(":");
      if (k === "filter") this.setFilter(v);
      else { if (this.span > 30) this.setSpan(10); this.glide(+v - this.span / 2); }
    }));
  }

  // ---------------------------------------------------------------- drawing

  drawDetail() {
    super.drawDetail();
    if (!$("#vw-now")) return;
    this.drawCaliper();
    this.updateNow();
    this.drawStrip("#vw-ctx", "ecg");
    if (this.playing) { this.drawRR(); this.drawStrip("#vw-mid", "#vw-ctx"); } // keep every level moving smoothly
  }

  drawOverview() {
    super.drawOverview();
    if ($("#vw-rr")) { this.drawRR(); this.drawResp(); this.drawStrip("#vw-mid", "#vw-ctx"); }
  }

  // the RR plot already shows every extra beat: on the ECG overview a short tick is enough
  drawEctopics(ctx, w) {
    ctx.save();
    for (const e of this.ectopics) {
      const info = this.ectKinds.get(e);
      ctx.fillStyle = info && info.kind === "sves" ? css("--sves") : css("--ves");
      ctx.fillRect(Math.round(this.X(e, w)), 0, 1, 5);
    }
    ctx.restore();
  }

  drawUnderCursor() { if ($("#vw-now")) this.annotateBeats(); }

  // in the viewer the centre time sits on the grid's faded top edge, so it covers no beat labels
  // (no posture circle here: the posture tile shows it)
  drawCursor() {
    const tEl = $("#vw-centre-t");
    if (!tEl) { super.drawCursor(); return; }
    const cv = $("#nv-detail");
    const ctx = cv.getContext("2d"), w = cv.clientWidth, h = cv.clientHeight;
    const x = Math.round(w / 2) + 0.5;
    ctx.save();
    ctx.strokeStyle = tint("--ink-rgb", ".5"); ctx.lineWidth = 1; ctx.setLineDash([4, 4]);
    ctx.beginPath(); ctx.moveTo(x, 26); ctx.lineTo(x, h); ctx.stroke();
    ctx.restore();
    const ms = this.t0 + (this.t + this.span / 2) * 1000;
    tEl.textContent = `${fmt.clockSec(ms)}${LANG === "fi" ? "," : "."}${Math.floor((((ms % 1000) + 1000) % 1000) / 100)}`;
  }

  // beat class under each beat and the RR interval (ms) between beats, Holter style, in a band
  // along the bottom edge (the posture circle keeps the middle)
  annotateBeats() {
    const b = this.beats; if (!b || this.span > 30) return;
    const cv = $("#nv-detail"), ctx = cv.getContext("2d"), w = cv.clientWidth, h = cv.clientHeight;
    const pps = w / this.span, y = h - 11;
    const i0 = Math.max(0, bsearch(b, this.t) - 1), i1 = bsearch(b, this.t + this.span);
    ctx.save();
    ctx.fillStyle = tint("--bg-rgb", ".55"); ctx.fillRect(0, h - 22, w, 22); // one band; the posture circle is drawn on top
    ctx.textAlign = "center"; ctx.textBaseline = "middle";
    for (let i = i0; i <= Math.min(i1, b.length - 1); i++) {
      const x = (b[i] - this.t) * pps;
      const k = this.beatKind[i];
      if (x >= -10 && x <= w + 10) { // labels under the posture circle are simply covered by it
        ctx.font = `600 ${vwFont(11)}px ` + css("--mono");
        const marked = this.beatMarked && this.beatMarked.has(i);
        ctx.fillStyle = marked ? css("--muted") : k === 1 ? css("--ves") : k === 2 ? css("--sves") : css("--beat-n");
        ctx.fillText(marked ? "×" : k === 1 ? "V" : k === 2 ? "S" : "N", x, y);
      }
      if (i > 0 && !isNaN(this.rr[i])) {
        const xa = (b[i - 1] - this.t) * pps;
        if (x - xa > 46 && x > 0 && xa < w) {
          ctx.font = `${vwFont(10)}px ` + css("--mono");
          ctx.fillStyle = css("--beat-rr");
          ctx.fillText(String(Math.round(this.rr[i])), (xa + x) / 2, y);
        }
      }
    }
    ctx.restore();
  }

  drawRR() {
    const cv = $("#vw-rr"); if (!cv) return;
    const { ctx, w, h } = setupCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    if (!this.beats) {
      ctx.font = "12px " + css("--font"); ctx.fillStyle = css("--muted");
      ctx.fillText(this.beatsNote || "", 8, h / 2 + 4);
      return;
    }
    const dpr = window.devicePixelRatio || 1;
    if (!this.rrCache || this.rrCache.w !== w || this.rrCache.h !== h) {
      const off = document.createElement("canvas");
      off.width = Math.round(w * dpr); off.height = Math.round(h * dpr);
      const o = off.getContext("2d"); o.setTransform(dpr, 0, 0, dpr, 0, 0);
      const vals = Array.from(this.rr).filter((v) => !isNaN(v)).sort((a, b) => a - b);
      const top = clamp(Math.ceil(((vals[Math.floor(vals.length * 0.999)] || 1500) * 1.1) / 250) * 250, 1250, 3000);
      const lo = 250, Y = (v) => 3 + (1 - (Math.min(v, top) - lo) / (top - lo)) * (h - 6);
      o.font = `${vwFont(10)}px ` + css("--mono"); o.fillStyle = css("--faint"); o.strokeStyle = css("--line"); o.lineWidth = 1;
      for (const v of [500, 1000, 1500, 2000, 2500]) {
        if (v > top) break;
        o.beginPath(); o.moveTo(0, Math.round(Y(v)) + 0.5); o.lineTo(w, Math.round(Y(v)) + 0.5); o.stroke();
        o.fillText(String(v), 3, Y(v) - 2);
      }
      const b = this.beats, rr = this.rr, k = this.beatKind;
      if (this.rrMode === "density") {
        // density: how many normal beats fall in each pixel (time × RR), on a log scale, so the main
        // band, its drift through the night and sparse outliers all stay visible at once
        const W = Math.max(1, Math.round(w)), H = Math.max(1, Math.round(h)), cnt = new Uint32Array(W * H);
        let mx = 0;
        for (let i = 1; i < b.length; i++) {
          if (k[i] || isNaN(rr[i])) continue;
          const x = Math.min(W - 1, Math.floor((b[i] / this.dur) * W)), y = clamp(Math.round(Y(rr[i])), 0, H - 1);
          const c = ++cnt[y * W + x]; if (c > mx) mx = c;
        }
        const img = new ImageData(W, H), L = Math.log1p(mx || 1);
        const [r0, g0, b0] = css("--density").split(",").map(Number);
        const [r1, g1, b1] = css("--density-hi").split(",").map(Number); // densest: white on dark, deep blue on light
        for (let p = 0; p < cnt.length; p++) {
          if (!cnt[p]) continue;
          const f = Math.log1p(cnt[p]) / L; // 0..1
          img.data[p * 4] = r0 + (r1 - r0) * f * f; img.data[p * 4 + 1] = g0 + (g1 - g0) * f * f; img.data[p * 4 + 2] = b0 + (b1 - b0) * f * f;
          img.data[p * 4 + 3] = Math.round(70 + 185 * f);
        }
        const tmp = document.createElement("canvas"); tmp.width = W; tmp.height = H;
        tmp.getContext("2d").putImageData(img, 0, 0);
        o.imageSmoothingEnabled = false; o.drawImage(tmp, 0, 0, w, h);
      } else {
        o.fillStyle = css("--rr-dot");
        for (let i = 1; i < b.length; i++) if (!k[i] && !isNaN(rr[i])) o.fillRect((b[i] / this.dur) * w, Y(rr[i]), 1, 1);
      }
      for (const [kind, col] of [[2, css("--sves")], [1, css("--ves")]]) {
        o.fillStyle = col;
        for (let i = 1; i < b.length; i++) if (k[i] === kind && !isNaN(rr[i])) o.fillRect((b[i] / this.dur) * w - 1, Y(rr[i]) - 1, 2.4, 2.4);
      }
      // the pause after each extra beat, so its "short-long" pair is visible
      o.fillStyle = css("--ves") + "73";
      for (let i = 1; i < b.length - 1; i++) if (k[i] === 1 && !isNaN(rr[i + 1])) o.fillRect((b[i + 1] / this.dur) * w - 0.5, Y(rr[i + 1]) - 0.5, 1.6, 1.6);
      this.rrCache = { w, h, off, Y };
    }
    ctx.drawImage(this.rrCache.off, 0, 0, w, h);
    this.drawGaps(ctx, w, h);
    this.drawSymptoms(ctx, w, h);
    // the 10 min strip's range (its colour), and the centre line
    const r = this.stripRange("#vw-mid");
    if (r) {
      const x0 = this.X(r[0], w), x1 = Math.max(x0 + 2, this.X(r[1], w));
      ctx.fillStyle = ladder(0) + "22"; ctx.fillRect(x0, 0, x1 - x0, h);
      ctx.strokeStyle = ladder(0); ctx.lineWidth = 1.5; ctx.strokeRect(x0 + 0.75, 0.75, x1 - x0 - 1.5, h - 1.5);
    }
    const xc = Math.round(this.X(this.t + this.span / 2, w)) + 0.5;
    ctx.strokeStyle = tint("--ink-rgb", ".8"); ctx.lineWidth = 1;
    ctx.beginPath(); ctx.moveTo(xc, 0); ctx.lineTo(xc, h); ctx.stroke();
  }

  // time range shown by a strip: centred on the centre line, clamped to the recording
  stripRange(sel) {
    const half = Math.min({ "#vw-mid": 300, "#vw-ctx": 60 }[sel] || 60, this.dur / 2);
    const c = this.t + this.span / 2;
    const a = clamp(c - half, 0, Math.max(0, this.dur - 2 * half));
    return [a, a + 2 * half];
  }

  // move to a new place with a short glide, so the boxes on every level slide there instead of jumping
  glide(target) {
    this.pause();
    const to = clamp(target, 0, Math.max(0, this.dur - this.span)), from = this.t;
    cancelAnimationFrame(this._glide);
    if (Math.abs(to - from) < 1e-3 || matchMedia("(prefers-reduced-motion: reduce)").matches) { this.goto(to); return; }
    const t0 = performance.now(), D = 280;
    const step = (now) => {
      if (this.dead) return;
      const p = Math.min(1, (now - t0) / D), e = 1 - Math.pow(1 - p, 3);
      if (p < 1) {
        this.t = from + (to - from) * e;
        this.drawOverview(); this.drawDetail();
        this._glide = requestAnimationFrame(step);
      } else this.goto(to);
    };
    this._glide = requestAnimationFrame(step);
  }

  // ECG strips as min/max envelopes that scroll with the centre line, with the next level's range boxed.
  // Together they make a zoom ladder: whole night → 10 min → 2 min → the ECG (a whole night in one row is
  // unreadable). Data is fetched with a margin on both sides, so the strip glides instead of jumping.
  // Buckets with an unusually large range (artefact) are amber, flat ones (no contact) grey.
  // child: the next level's selector (its range is boxed in that level's colour) or "ecg" (the ECG window)
  drawStrip(sel, child) {
    const cv = $(sel); if (!cv) return;
    this.strips = this.strips || {};
    const st = (this.strips[sel] = this.strips[sel] || {});
    const [a, b] = this.stripRange(sel), len = b - a;
    const w = cv.clientWidth;
    // refetch when the view nears an edge of the data, unless that edge is already the recording's own
    // start or end; never the same range twice (a cached reply resolves at once, and a repeat would
    // loop without giving the browser a chance to draw)
    const fa = Math.max(0, Math.round(a - len * 0.6)), fb = Math.min(Math.round(this.dur), Math.round(b + len * 0.6));
    const pts = Math.max(50, Math.min(6000, Math.round((w * (fb - fa)) / len)));
    const key = `${fa}|${fb}|${pts}`;
    const dd = st.data;
    const need = !dd || dd.w !== w || a < dd.a - 0.5 || b > dd.b + 0.5
      || (dd.a > 0.5 && a < dd.a + len * 0.15) || (dd.b < this.dur - 0.5 && b > dd.b - len * 0.15);
    if (need && !st.busy && w > 0 && key !== (dd && dd.key)) {
      st.busy = true;
      this.fetchEcg(fa, fb, pts).then((d) => {
        st.busy = false;
        if (this.dead) return;
        // one baseline and scale per fetch, so the strip doesn't pulse while it scrolls
        let base = 0, sc = 1, med = 200;
        if (d.mode === "envelope") {
          const cs = d.min.map((v, i) => (v == null ? null : (v + d.max[i]) / 2)).filter((v) => v != null).sort((p, q) => p - q);
          base = cs[cs.length >> 1] || 0;
          const sorted = d.max.map((v, i) => (v == null ? null : v - d.min[i])).filter((r) => r != null).sort((p, q) => p - q);
          med = Math.max(200, sorted[sorted.length >> 1] || 1);
          sc = Math.max(300, sorted[Math.floor(sorted.length * 0.95)] || 1);
        }
        st.data = { w, a: fa, b: fb, d, base, sc, med, key };
        requestAnimationFrame(() => { if (!this.dead) this.drawStrip(sel, child); }); // next frame, never in a loop
      }).catch(() => { st.busy = false; });
    }
    const { ctx, h } = setupCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    const X = (tm) => ((tm - a) / len) * w;
    const cd = st.data;
    if (cd && cd.d.mode === "envelope") {
      const d = cd.d, n = d.min.length, bw = (d.end - d.start) / n, mid = h / 2, k = (h * 0.45) / cd.sc;
      const classify = bw >= 1; // a bucket shorter than a beat isn't comparable to its neighbours
      const groups = { trace: [], "--fair": [], "--none": [] };
      const i0 = Math.max(0, Math.floor((a - d.start) / bw) - 1), i1 = Math.min(n - 1, Math.ceil((b - d.start) / bw) + 1);
      for (let i = i0; i <= i1; i++) {
        if (d.min[i] == null) continue;
        const rel = (d.max[i] - d.min[i]) / cd.med;
        groups[!classify ? "trace" : rel > 2.2 ? "--fair" : rel < 0.25 ? "--none" : "trace"].push(i);
      }
      ctx.lineWidth = 1;
      for (const [color, idx] of Object.entries(groups)) {
        ctx.strokeStyle = css(color === "trace" ? "--ecg-trace" : color); ctx.globalAlpha = color === "trace" ? 0.6 : 0.95;
        ctx.beginPath();
        for (const i of idx) {
          const x = X(d.start + (i + 0.5) * bw);
          ctx.moveTo(x, clamp(mid - (d.max[i] - cd.base) * k, 0, h)); ctx.lineTo(x, clamp(mid - (d.min[i] - cd.base) * k, 0, h) + 0.5);
        }
        ctx.stroke();
      }
      ctx.globalAlpha = 1;
    }
    ctx.fillStyle = css("--gap");
    for (const [ga, gb] of this.d.gaps) if (gb > a && ga < b) ctx.fillRect(X(ga), 0, Math.max(1, X(gb) - X(ga)), h);
    for (const e of this.ectopics) {
      if (e < a || e > b) continue;
      const info = this.ectKinds.get(e);
      ctx.fillStyle = info && info.kind === "sves" ? css("--sves") : css("--ves");
      ctx.fillRect(X(e) - 1, 0, 2, 5);
    }
    for (const s of this.symptoms) if (s.t >= a && s.t <= b) { ctx.fillStyle = css("--sym"); ctx.fillRect(X(s.t) - 1, 0, 2, h); }
    // the strip's own time range at its ends
    ctx.font = `${vwFont(10)}px ` + css("--mono"); ctx.fillStyle = css("--muted");
    ctx.textBaseline = "bottom";
    ctx.textAlign = "left"; ctx.fillText(fmt.clock(this.t0 + a * 1000), 3, h - 1);
    ctx.textAlign = "right"; ctx.fillText(fmt.clock(this.t0 + b * 1000), w - 3, h - 1);
    const range = child === "ecg" ? [this.t, this.t + this.span] : this.stripRange(child);
    const color = child === "ecg" ? ladder(2) : ladder(1);
    const x0 = X(range[0]), x1 = Math.max(x0 + 2, X(range[1]));
    ctx.fillStyle = color + "26"; ctx.fillRect(x0, 0, x1 - x0, h);
    ctx.strokeStyle = color; ctx.lineWidth = 1.5; ctx.strokeRect(x0 + 0.75, 0.75, x1 - x0 - 1.5, h - 1.5);
    if (child !== "ecg") { // where the ECG is
      const xc = Math.round(X(this.t + this.span / 2)) + 0.5;
      ctx.strokeStyle = css("--l3"); ctx.lineWidth = 1;
      ctx.beginPath(); ctx.moveTo(xc, 0); ctx.lineTo(xc, h); ctx.stroke();
    }
  }

  // press outside the window to jump there, then drag; the scale stays fixed for the whole drag
  bindStrip(sel) {
    const cv = $(sel); if (!cv) return;
    let drag = null;
    cv.addEventListener("pointerdown", (ev) => {
      const [ra, rb] = this.stripRange(sel);
      const sec = (rb - ra) / cv.clientWidth;
      const tm = ra + (ev.clientX - cv.getBoundingClientRect().left) * sec;
      if (tm < this.t || tm > this.t + this.span) this.goto(tm - this.span / 2);
      drag = { x: ev.clientX, t: this.t, sec };
      cv.setPointerCapture(ev.pointerId); cv.classList.add("dragging");
    });
    cv.addEventListener("pointermove", (ev) => { if (drag) this.goto(drag.t + (ev.clientX - drag.x) * drag.sec); });
    const end = () => { drag = null; cv.classList.remove("dragging"); };
    cv.addEventListener("pointerup", end); cv.addEventListener("pointercancel", end);
  }

  // ---------------------------------------------------------------- beat shapes

  showTab(tab) {
    this.findTab = tab;
    $("#vw-tpl-btn")?.setAttribute("aria-pressed", String(tab === "tpl"));
    $("#vw-list").hidden = tab !== "list"; $("#vw-chips").hidden = tab !== "list";
    this.renderMarkBar();
    this.el.querySelector(".vw-jump").hidden = tab !== "list";
    $("#vw-tpl").hidden = tab !== "tpl";
    if (tab === "tpl") this.loadTemplates();
  }

  loadTemplates() {
    const el = $("#vw-tpl"); if (!el || this.tpl || this._tplBusy) return;
    if (!this.ect) { el.innerHTML = `<div class="hint">${t("Tallennetta ei ole vielä analysoitu.")}</div>`; return; }
    this._tplBusy = true;
    el.innerHTML = `<div class="hint">${t("Ryhmitellään lyöntejä muodon mukaan…")}</div>`;
    api(`/api/sessions/${encodeURIComponent(this.id)}/templates`).then((r) => {
      this._tplBusy = false;
      if (this.dead) return;
      this.tpl = r; this.renderTemplates();
    }).catch((e) => { this._tplBusy = false; el.innerHTML = `<div class="hint">${t("Lyöntimuotoja ei saatu ({0}).", esc(e.message))}</div>`; });
  }

  tplLabel(g) {
    if (g.kind === "N") return t("Tavallinen lyönti");
    if (g.kind === "N_odd") return t("Poikkeava muoto");
    if (g.kind === "SVES") return "SVES";
    return g.label === "other" ? t("VES, muut muodot") : g.label === "all" ? "VES" : `VES ${g.label}`;
  }

  renderTemplates() {
    const el = $("#vw-tpl"), r = this.tpl; if (!el || !r) return;
    const groups = r.templates || [];
    if (!groups.length) { el.innerHTML = `<div class="hint">${t("Ei lyöntejä ryhmiteltäväksi.")}</div>`; return; }
    this.tplPos = this.tplPos || {};
    el.innerHTML = `<div class="vw-tpl-grid">${groups.map((g, i) => `
      <div class="vw-tpl-card ${g.kind === "N" ? "ref" : ""}" data-g="${i}">
        <div class="vw-tpl-fig"><canvas></canvas>
          ${g.t.length ? `<button class="vw-tpl-step prev" data-d="-1" aria-label="${t("Edellinen")}" title="${t("Edellinen")}">‹</button>
            <button class="vw-tpl-step next" data-d="1" aria-label="${t("Seuraava")}" title="${t("Seuraava")}">›</button>` : ""}</div>
        <div class="vw-tpl-l"><i style="background:${g.kind === "VES" ? "var(--ves)" : g.kind === "SVES" ? "var(--sves)" : g.kind === "N_odd" ? "var(--fair)" : "var(--muted)"}"></i>
          <b>${esc(this.tplLabel(g))}</b><span class="num" ${g.t.length ? "data-pos" : ""} title="${g.t.length ? "" : t("vertailukohta")}">${this.tplPos[i] != null ? `${this.tplPos[i] + 1}/${g.t.length}` : fmt.int(g.count)}</span></div>
      </div>`).join("")}</div>
      <div class="hint vw-tpl-hint">${t("Paksu: keskiarvomuoto. Ohut: esimerkit. Katkoviiva: tavallinen lyönti. Ryhmittely ei muuta analyysia.")}</div>`;
    el.querySelectorAll(".vw-tpl-card").forEach((card) => {
      const i = +card.dataset.g, g = groups[i];
      this.drawTemplate(card.querySelector("canvas"), g, groups);
      card.querySelectorAll("[data-d]").forEach((b) => (b.onclick = () => this.stepTemplate(i, +b.dataset.d)));
    });
  }

  // median waveform (thick), member beats (thin) and the usual beat (dashed) on one common scale
  drawTemplate(cv, g, groups) {
    const { ctx, w, h } = setupCanvas(cv);
    ctx.clearRect(0, 0, w, h);
    const peak = Math.max(300, ...groups.map((x) => Math.max(...x.mean.map(Math.abs))));
    const n = g.mean.length, X = (i) => (i / (n - 1)) * w, Y = (v) => h / 2 - (v / peak) * (h * 0.44);
    const line = (arr) => { ctx.beginPath(); arr.forEach((v, i) => (i ? ctx.lineTo(X(i), Y(v)) : ctx.moveTo(X(i), Y(v)))); ctx.stroke(); };
    const rpk = (this.tpl.pre_s * this.tpl.fs) / (n - 1) * w;
    ctx.strokeStyle = css("--line"); ctx.lineWidth = 1;
    ctx.beginPath(); ctx.moveTo(Math.round(rpk) + 0.5, 0); ctx.lineTo(Math.round(rpk) + 0.5, h); ctx.stroke();
    const col = g.kind === "VES" ? css("--ves") : g.kind === "SVES" ? css("--sves") : g.kind === "N_odd" ? css("--fair") : css("--ecg-trace");
    ctx.lineJoin = "round";
    ctx.strokeStyle = col; ctx.globalAlpha = 0.18; ctx.lineWidth = 1;
    for (const ex of g.examples) line(ex);
    const usual = groups.find((x) => x.kind === "N");
    if (usual && g !== usual) {
      ctx.globalAlpha = 0.7; ctx.strokeStyle = css("--muted"); ctx.setLineDash([3, 3]); line(usual.mean); ctx.setLineDash([]);
    }
    ctx.globalAlpha = 1; ctx.strokeStyle = col; ctx.lineWidth = 2; line(g.mean);
  }

  // step through the beats of one shape group (glides to each beat)
  stepTemplate(i, d) {
    const g = this.tpl.templates[i]; if (!g || !g.t.length) return;
    const cur = this.tplPos[i];
    const k = cur == null ? (d > 0 ? 0 : g.t.length - 1) : (cur + d + g.t.length) % g.t.length;
    this.tplPos[i] = k;
    const pos = this.el.querySelector(`.vw-tpl-card[data-g="${i}"] [data-pos]`);
    if (pos) pos.textContent = `${k + 1}/${g.t.length}`;
    if (this.span > 30) this.setSpan(10);
    this.glide(g.t[k] - this.span / 2);
  }

  // ---------------------------------------------------------------- calipers

  // the caliper: two lines and the interval between them in ms and as a rate; ends snap to R peaks
  drawCaliper() {
    const c = this.caliper; if (!c) return;
    const cv = $("#nv-detail"), ctx = cv.getContext("2d"), w = cv.clientWidth, h = cv.clientHeight;
    const X = (tm) => ((tm - this.t) / this.span) * w;
    const a = Math.min(c.a, c.b), b = Math.max(c.a, c.b), xa = X(a), xb = X(b);
    if (xb < -20 || xa > w + 20) return;
    const col = css("--l1"), y = 72; // below the clock above the centre line
    ctx.save();
    ctx.strokeStyle = col; ctx.fillStyle = col; ctx.lineWidth = 1.2;
    ctx.beginPath(); ctx.moveTo(Math.round(xa) + 0.5, y - 10); ctx.lineTo(Math.round(xa) + 0.5, h - 26);
    ctx.moveTo(Math.round(xb) + 0.5, y - 10); ctx.lineTo(Math.round(xb) + 0.5, h - 26); ctx.stroke();
    ctx.beginPath(); ctx.moveTo(xa, y); ctx.lineTo(xb, y); ctx.stroke();
    for (const [x, d] of [[xa, 1], [xb, -1]]) { ctx.beginPath(); ctx.moveTo(x, y); ctx.lineTo(x + 6 * d, y - 4); ctx.lineTo(x + 6 * d, y + 4); ctx.closePath(); ctx.fill(); }
    const ms = (b - a) * 1000;
    const label = ms >= 1 ? `${Math.round(ms)} ms · ${Math.round(60000 / ms)} /min` : "";
    if (label) {
      ctx.font = `600 ${vwFont(12)}px ` + css("--mono");
      const tw = ctx.measureText(label).width + 14, lx = clamp((xa + xb) / 2 - tw / 2, 2, w - tw - 2);
      ctx.fillStyle = css("--bg-2"); ctx.beginPath();
      if (ctx.roundRect) ctx.roundRect(lx, y - 26, tw, 19, 6); else ctx.rect(lx, y - 26, tw, 19);
      ctx.fill(); ctx.strokeStyle = col; ctx.stroke();
      ctx.fillStyle = css("--text"); ctx.textBaseline = "middle"; ctx.fillText(label, lx + 7, y - 16);
    }
    ctx.restore();
  }

  // time under the pointer; snaps to an R peak within 6 px
  caliperTime(ev) {
    const cv = $("#nv-detail"), w = cv.clientWidth;
    let tm = this.t + ((ev.clientX - cv.getBoundingClientRect().left) / w) * this.span;
    const i = this.nearestBeat(tm);
    if (i >= 0 && Math.abs(this.beats[i] - tm) * (w / this.span) < 6) tm = this.beats[i];
    return tm;
  }

  setCaliperMode(on) {
    this.calMode = on;
    const b = $("#vw-cal"); if (b) b.setAttribute("aria-pressed", String(on));
    $("#nv-detail").classList.toggle("measuring", on);
  }

  bindCaliper() {
    const det = $("#nv-detail");
    let move = null; // "a" | "b" | "new"
    // capture phase on the canvas itself: runs before the recording view's drag-to-pan handler
    det.addEventListener("pointerdown", (ev) => {
      const w = det.clientWidth, X = (tm) => ((tm - this.t) / this.span) * w, x = ev.clientX - det.getBoundingClientRect().left;
      const c = this.caliper;
      if (c && Math.abs(X(c.a) - x) < 7) move = "a";
      else if (c && Math.abs(X(c.b) - x) < 7) move = "b";
      else if (this.calMode || ev.shiftKey) { move = "new"; const tm = this.caliperTime(ev); this.caliper = { a: tm, b: tm }; }
      else return;
      ev.stopImmediatePropagation(); ev.preventDefault();
      this.pause();
      try { det.setPointerCapture(ev.pointerId); } catch { /* pointer already gone */ }
      this.drawDetail();
    }, { capture: true });
    det.addEventListener("pointermove", (ev) => {
      if (!move) return;
      ev.stopImmediatePropagation();
      const tm = this.caliperTime(ev);
      if (move === "a") this.caliper.a = tm; else this.caliper.b = tm;
      this.drawDetail();
    }, { capture: true });
    const end = (ev) => {
      if (!move) return;
      ev.stopImmediatePropagation();
      if (this.caliper && Math.abs(this.caliper.a - this.caliper.b) < 0.005) this.caliper = null; // a click, not a measurement
      move = null; this.drawDetail();
    };
    det.addEventListener("pointerup", end, { capture: true });
    det.addEventListener("pointercancel", end, { capture: true });
  }

  // ---------------------------------------------------------------- input

  bindViewer() {
    $("#vw-sel").onchange = (ev) => { location.hash = `#/viewer/${encodeURIComponent(ev.target.value)}`; };
    $("#nv-pdf").onclick = (e) => downloadPdf(this.id, e.currentTarget);
    const help = $("#vw-help"), hb = $("#vw-help-btn");
    const toggleHelp = () => { help.hidden = !help.hidden; hb.setAttribute("aria-expanded", String(!help.hidden)); };
    hb.onclick = toggleHelp;
    const rrBtn = $("#vw-rrmode");
    const setRr = (m) => {
      this.rrMode = m; this.rrCache = null;
      rrBtn.textContent = m === "density" ? t("tiheys") : t("pisteet");
      try { localStorage.setItem("openholter.rrmode", m); } catch { /* not remembered */ }
      this.drawRR();
    };
    rrBtn.onclick = () => setRr(this.rrMode === "density" ? "dots" : "density");
    setRr(this.rrMode);
    $("#vw-tpl-btn").onclick = () => this.showTab(this.findTab === "tpl" ? "list" : "tpl");
    this.bindCaliper();
    $("#vw-cal").onclick = () => this.setCaliperMode(!this.calMode);
    this.el.querySelectorAll("#vw-gain [data-gain]").forEach((b) => (b.onclick = () => {
      this.gain = +b.dataset.gain;
      this.el.querySelectorAll("#vw-gain [data-gain]").forEach((x) => x.classList.toggle("on", x === b));
      this.drawDetail();
    }));
    const jump = $("#vw-jump");
    jump.addEventListener("keydown", (ev) => {
      if (ev.key === "Enter") { const n = parseInt(jump.value, 10); if (n > 0) this.gotoNumber(n); jump.select(); }
      if (ev.key === "Escape") jump.blur();
    });
    $("#vw-eye").onclick = () => this.setEyesaver(!isEyesaver());
    const toggleMenu = () => document.body.classList.toggle("topbar-open");
    $("#vw-menu").onclick = toggleMenu;
    const tAt = (cv, ev) => clamp(((ev.clientX - cv.getBoundingClientRect().left) / cv.clientWidth) * this.dur, 0, this.dur);
    const rr = $("#vw-rr"), tip = $("#tooltip");
    // press and drag on any whole-night track moves the ECG window along with the pointer
    for (const sel of ["#vw-rr", "#vw-resp", "#nv-hr", "#nv-posture", "#nv-axis"]) {
      const cv = $(sel); let dragging = false;
      cv.addEventListener("pointerdown", (ev) => {
        if (sel === "#nv-posture" && this.marking) return; // that strip is for marking postures then
        dragging = true; cv.setPointerCapture(ev.pointerId); cv.classList.add("dragging");
        this.goto(tAt(cv, ev) - this.span / 2);
      });
      cv.addEventListener("pointermove", (ev) => { if (dragging) this.goto(tAt(cv, ev) - this.span / 2); });
      const end = () => { dragging = false; cv.classList.remove("dragging"); };
      cv.addEventListener("pointerup", end); cv.addEventListener("pointercancel", end);
    }
    rr.addEventListener("mousemove", (ev) => {
      const tm = tAt(rr, ev);
      $("#nv-cursor").textContent = fmt.clockSec(this.t0 + tm * 1000);
      if (!this.beats) return;
      const i = this.nearestBeat(tm);
      if (i < 1 || isNaN(this.rr[i])) { tip.style.display = "none"; return; }
      const k = this.beatKind[i];
      tip.innerHTML = `<span class="t">${fmt.clockSec(this.t0 + this.beats[i] * 1000)}</span><br>RR <b>${Math.round(this.rr[i])}</b> ms${k ? ` · ${k === 1 ? "VES" : "SVES"}` : ""}`;
      tip.style.display = "block";
      tip.style.left = `${Math.min(ev.clientX + 14, window.innerWidth - 180)}px`;
      tip.style.top = `${ev.clientY + 14}px`;
    });
    rr.addEventListener("mouseleave", () => { tip.style.display = "none"; $("#nv-cursor").textContent = ""; });
    this.bindStrip("#vw-ctx");
    this.bindStrip("#vw-mid");
    // keys on top of the recording view's (space, arrows)
    const base = this.onKey;
    window.removeEventListener("keydown", base);
    this.onKey = (ev) => {
      if (ev.metaKey || ev.ctrlKey || ev.altKey || /^(INPUT|TEXTAREA|SELECT)$/.test(ev.target.tagName)) return;
      const k = ev.key.toLowerCase();
      if (k === "n" || k === "arrowdown") this.stepItem(1);
      else if (k === "p" || k === "arrowup") this.stepItem(-1);
      else if (k === "v") this.stepKind("ves");
      else if (k === "s") this.stepKind("sves");
      else if (k === "?") toggleHelp();
      else if (k === "#" || k === "g") { jump.focus(); jump.select(); }
      else if (k === "m") toggleMenu();
      else if (k === "e") this.setEyesaver(!isEyesaver());
      else if (k === "escape" && !help.hidden) toggleHelp();
      else if (k === "escape" && (this.caliper || this.calMode)) { this.caliper = null; this.setCaliperMode(false); this.drawDetail(); }
      else if (k === "c") this.setCaliperMode(!this.calMode);
      else if (k === "d") rrBtn.click();
      else if (k === "h") this.markAction("noise");
      else if (k === "y") this.markAction("sure");
      else if (/^[1-5]$/.test(k)) { const sp = VW_SPANS[+k - 1]; if (sp > PLAY_MAX_SPAN) this.pause(); this.setSpan(sp); }
      else { base(ev); return; }
      ev.preventDefault();
    };
    window.addEventListener("keydown", this.onKey);
    const baseResize = this.onResize;
    window.removeEventListener("resize", baseResize);
    this.onResize = () => { if (!$("#vw")) return; this.fit(); this.rrCache = null; baseResize(); };
    window.addEventListener("resize", this.onResize);
  }
}

// #/viewer without a recording: pick one
const ViewerPicker = {
  async mount(view) {
    document.body.classList.remove("viewer-mode");
    view.innerHTML = `<div class="hint">${t("Ladataan…")}</div>`;
    let list = [];
    try { list = await api("/api/sessions"); } catch (e) { view.innerHTML = `<div class="hint">${esc(e.message)}</div>`; return; }
    const rows = list.filter((x) => x.meta && x.meta.started_wall_ns).sort((a, b) => b.meta.started_wall_ns - a.meta.started_wall_ns);
    view.innerHTML = `
      <div class="page-head fade-in"><div><h1>${t("EKG:n tarkastelu")}</h1>
        <div class="sub">${t("Koko tallenne yhdellä näytöllä: löydökset, RR-välit, EKG ja asento. Valitse tallenne.")}</div></div></div>
      <section class="card fade-in vw-pick">
        ${rows.length ? rows.map((x) => {
          const m = x.meta, t0 = m.started_wall_ns / 1e6, dy = fmt.dayTitle(t0), end = m.ended_wall_ns ? m.ended_wall_ns / 1e6 : null;
          return `<a class="vw-pick-row" href="#/viewer/${encodeURIComponent(m.id)}">
            <b style="text-transform:capitalize">${esc(dy.wd)} ${esc(dy.date)}</b>
            <span class="num">${end ? fmt.range(t0, end) : fmt.clock(t0) + " – " + t("käynnissä")}</span>
            <span class="faint">${end ? fmt.dur((end - t0) / 1000) : ""}</span><span class="spacer"></span><span>›</span></a>`;
        }).join("") : `<p class="hint">${t("Ei tallenteita vielä.")}</p>`}
      </section>`;
  },
};

async function downloadPdf(id, b) {
  const label = b.innerHTML;
  b.disabled = true; b.textContent = t("Luodaan PDF…");
  try {
    const r = await fetch(`/api/sessions/${encodeURIComponent(id)}/report.pdf?lang=${LANG}`, { headers: { "X-Lang": LANG } });
    if (!r.ok) throw new Error((await r.json().catch(() => ({}))).detail || r.status);
    const blob = await r.blob();
    const name = (r.headers.get("content-disposition") || "").match(/filename="?([^";]+)/);
    const a = document.createElement("a");
    a.href = URL.createObjectURL(blob); a.download = name ? name[1] : "openholter-ekg.pdf";
    document.body.appendChild(a); a.click(); a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 60000);
  } catch (err) { toast(t("PDF:n luonti epäonnistui: {0}", esc(err.message))); }
  b.disabled = false; b.innerHTML = label;
}

// a summary tile: its colour says which quantity it is (heart, hrv, breath, posture or system), never whether it is good
// extra beats per hour are counted over the time with a clean enough signal when the noise filter is
// on (noise is not time without extra beats); the report does the same
// a detection's hand mark and the strap's view, after its own note in the findings list
// the verdict column of a findings row: hand mark or suggestion (the strap's confirmation is its own column)
function markState(d) {
  if (d.mark === "sure") return d.restored ? "restored" : "sure";
  if (d.mark === "suggested") return "sugg";
  return null;
}
const VW_STATE = {
  noise: ["häiriö", ""],
  sure: ["varma", ""],
  sugg: ["häiriö?", "Ehdotus: häiriö. Hyväksy tai hylkää yllä."],
  restored: ["palautettu", "Palautettu häiriöstä"],
};

function rateHours(e, recorded) {
  const clean = e && e.method === "ecg" && e.noise_filter && e.clean_s ? Math.min(e.clean_s, recorded) : recorded;
  return Math.max(1e-6, clean / 3600);
}

// what the noise filter and the hand marks left out, for the analysis card
function noiseNote(ect) {
  if (!ect || ect.method !== "ecg") return "";
  const aside = (ect.set_aside || ect.noise_events || []).filter((e) => e.reason !== "manual");
  const man = ect.manual || {};
  const parts = [];
  if (ect.noise_filter && aside.length) parts.push(aside.length === 1 ? t("1 havainto jätettiin pois kohinan vuoksi.") : t("{0} havaintoa jätettiin pois kohinan vuoksi.", aside.length));
  if (man.noise) parts.push(t("Käsin hylätty {0}.", man.noise));
  if (man.sure) parts.push(t("Käsin palautettu {0}.", man.sure));
  if (man.suggested) parts.push(t("{0} ehdotusta odottaa EKG:n tarkastelussa.", man.suggested));
  if (ect.noise_filter === false) parts.push(t("Kohinasuodatus on pois päältä."));
  if (ect.noise_filter && ect.clean_s && ect.judged_s && ect.clean_s < 0.85 * ect.judged_s)
    parts.push(t("Tunnissa-luvut on laskettu {0} luotettavasta signaalista ({1} % ajasta).", fmt.dur(ect.clean_s), Math.round(100 * Math.min(1, ect.clean_s / ect.judged_s))));
  return parts.length ? " " + parts.join(" ") : "";
}

function stat(k, v, s, kind = "system", ic = "", tip = "") { return `<div class="tile stat ${kind}"${tip ? ` title="${esc(tip)}"` : ""}><div class="k">${ic ? icon(ic) : ""}${k}</div><div class="v">${v}</div><div class="s">${s || "&nbsp;"}</div></div>`; }

// Reviewed counts: the big number is always the best estimate (marks applied on the server); the bottom
// line says how far it has been checked, and the automatic count is only in the tile's tooltip.
function reviewSub(n, rv, all) {
  const k = t("{0} kpl", fmt.int(n));
  if (!rv) return k;
  if (!n && !rv.auto && all && all !== rv) { // nothing of this kind to check: follow the whole recording
    const done = all.unreviewed === 0 && all.auto + all.added > 0, any = all.auto - all.unreviewed + all.added > 0;
    return done ? `${k} · ✓ ${t("tarkistettu")}` : any ? k : `${k} · ${t("automaattinen")}`;
  }
  const checked = n - rv.unreviewed + rv.noise > 0;
  if (rv.unreviewed === 0 && checked) return `${k} · ✓ ${t("tarkistettu")}`;
  return `${k} · ${checked ? t("{0} tarkistamatta", fmt.int(rv.unreviewed)) : t("automaattinen")}`;
}
function reviewTip(rv) {
  if (!rv || !(rv.noise || rv.added)) return "";
  return t("Automaattinen analyysi {0}", rv.auto) + (rv.noise ? ", " + t("häiriöksi merkitty {0}", rv.noise) : "")
    + (rv.added ? ", " + t("lisätty käsin {0}", rv.added) : "") + ".";
}

// A number that changed rolls in digit by digit (the design system's `roll`): only the digits that differ
// move, up when the value grows. Calm when the user asks for less motion.
function rollDigits(el, before) {
  const after = el.textContent;
  if (before == null || before === after || matchMedia("(prefers-reduced-motion: reduce)").matches) return;
  const up = parseFloat(after.replace(/\s/g, "").replace(",", ".")) > parseFloat(before.replace(/\s/g, "").replace(",", "."));
  const same = before.length === after.length;
  el.innerHTML = [...after].map((c, i) => (same && before[i] === c ? esc(c) : `<span class="roll-d">${esc(c)}</span>`)).join("");
  el.querySelectorAll(".roll-d").forEach((s) => s.animate([{ transform: `translateY(${up ? 35 : -35}%)`, opacity: 0 }, { transform: "none", opacity: 1 }],
    { duration: 420, easing: "cubic-bezier(.2,.8,.2,1)" }));
}

// what made the recording, for the recording page's meta line; the model and versions as a tooltip
// (explains, say, the phone's reconnections)
// " (arvio)" after clock times when the recorder's clock was not set: the times may be off,
// the durations and times within the recording are still right
function clockNote(r) {
  return r && r.clock_set === false
    ? ` <span title="${esc(t("Laitteen kelloa ei ollut asetettu, joten kellonajat ovat arvioita. Kesto on oikein."))}">(${t("arvio")})</span>`
    : "";
}

// " · Demo" for a recording of simulated ECG: the phone's demo strap ("demo") or this app's
// simulator ("simulated"), so it is never taken for a real measurement
function demoNote(m) {
  const a = m && m.device && m.device.address;
  return a === "demo" || a === "simulated"
    ? ` · <span title="${esc(t("Simuloitu EKG, ei oikea mittaus."))}">${t("Demo")}</span>`
    : "";
}

function recordedOn(r) {
  if (!r || !r.kind) return "";
  const txt = { ios: t("tallennettu iPhonella"), esp32: t("tallennettu laitteella"), desktop: t("tallennettu tällä koneella") }[r.kind];
  if (!txt) return "";
  const tip = [r.hardware, r.os, r.app_version && `OpenHolter ${r.app_version}`].filter(Boolean).join(" · ");
  return ` · <span${tip ? ` title="${esc(tip)}"` : ""}>${txt}</span>`;
}

// why a recording ended, in the app's language; a reason it does not know (another recorder's own)
// is shown as it is
function endReason(r) {
  if (r == null || r === "") return "";
  r = String(r);
  if (r === "manual stop" || r === "user") return t("pysäytetty käsin");
  const seen = /strap not seen(?: for ([\d.]+) min)?/.exec(r);
  if (seen) return seen[1] ? t("vyötä ei nähty {0} min", dec(+seen[1], 0)) : t("vyötä ei nähty");
  if (/no skin contact/.test(r)) return t("vyö riisuttu");
  if (/interrupted/.test(r)) return t("sovellus pysähtyi");
  if (r === "write error") return t("kirjoitusvirhe");
  if (r === "storage full") return t("muisti täynnä");
  if (r === "battery empty") return t("laitteen akku loppui");
  return r;
}

// ------------------------------------------------------------------ methods (settings page)

const METHODS_HTML = `
  <div class="med-box" role="note">
    <b>Vain tutkimus- ja omaan käyttöön. Ei lääkinnällinen laite.</b>
    <p>OpenHolter on avoimen lähdekoodin tutkimusprojekti. Sitä ei ole tarkoitettu sairauksien diagnosointiin, hoitoon, seurantaan tai ehkäisyyn, eivätkä sen tulokset korvaa lääkärin arviota. Älä muuta lääkitystäsi tai hoitoasi niiden perusteella. OpenHolter ei tunnista sydäninfarktia eikä hälytä vaarallisista rytmihäiriöistä.</p>
    <p><b>Jos sinulla on sydänoireita, kuten rintakipua tai puristusta, hengenahdistusta, pyörtymistä tai huimausta, ota yhteys lääkäriin. Hätätilanteessa soita 112.</b></p>
  </div>
  <p class="hint">Menetelmät on kuvattu, jotta tulosten luotettavuuden ja rajoitukset voi arvioida itse tai lääkärin kanssa.</p>
  <details id="mittaus"><summary>Mittaus</summary>
    <ul>
      <li><b>Polar H10</b> -sykevyö: yksikytkentäinen EKG 130 Hz:llä mikrovoltteina, kiihtyvyysanturi 50 Hz:llä (±4 G, milli-G) ja vyön itse laskemat RR-välit 1/1024 s:n tarkkuudella (Bluetoothin Heart Rate -palvelu).</li>
      <li><b>EKG:n kaista</b> on Polarin mukaan 0,7–40 Hz. Näin korkea ylipäästö vääristää ST-tasoa (diagnostisessa EKG:ssä raja on 0,05 Hz), joten <b>ST-nousua tai -laskua ei voi arvioida</b> vyön EKG:stä, eikä OpenHolter analysoi sitä. Lyöntien tunnistukseen suodatus ei vaikuta.</li>
      <li><b>Ajoitus:</b> vyön näytteenottotaajuus on Polarin mukaan 130 Hz ± 2 %, joten todellinen taajuus mitataan vyön aikaleimoista. Vyön kellon ryömintä tietokoneen kelloon nähden korjataan jokaiselle yhteysjaksolle erikseen, joten kellonajat pysyvät sekunnin tarkkuudella koko tallenteen ajan.</li>
      <li>Yhteys Bluetooth LE:llä Polarin <i>Polar Measurement Data</i> (PMD) -protokollalla. Raa'at Bluetooth-viestit tallennetaan sellaisinaan, joten analyysin voi myöhemmin ajaa uudelleen paremmilla menetelmillä.</li>
      <li><b>Ajoitus:</b> näytteiden välit otetaan vyön omasta kellosta (noin 130,0x Hz). Kellonaika sovitetaan siihen yhteysjaksoittain lineaarisella ajelmakorjauksella, jota ankkuroivat nopeimmin perille tulleet kehykset (Bluetoothin viive on aina positiivinen).</li>
    </ul>
  </details>
  <details id="signaali"><summary>Signaalin laatu ja näyttö</summary>
    <ul>
      <li><b>Elektrodikontakti</b> arvioidaan 10 s:n ikkunoissa kolmella mittarilla: amplitudi (1.–99. persentiilin väli, alle 150 µV = ei kontaktia), korkeataajuinen kohina (derivaatan mediaani suhteessa amplitudiin) ja perustason vaellus (sekunnin mediaanien vaihtelu). Tuloksena on luokka hyvä, kohtalainen, heikko tai ei kontaktia.</li>
      <li><b>Ihokontakti:</b> H10 ilmoittaa sykeviestissään, onko se iholla. Riisuttu mutta yhdistetty vyö lähettää kohinaa ja keksityn sykkeen. Siksi kontaktittomat jaksot näytetään tilassa <i>Ei ihokontaktia</i>, niiden syke ja RR-välit jätetään pois analyysistä, ja automaattinen tallennus alkaa vasta kontaktista ja päättyy, kun kontaktia ei ole ollut aikakatkaisun aikaa.</li>
      <li><b>Bluetooth-taso</b> yhdistää signaalin voimakkuuden (RSSI, dBm) ja perille tulleiden EKG-näytteiden osuuden viimeisten 10 sekunnin aikana sekä pisimmän katkon.</li>
      <li><b>Näytön suodatus:</b> perustason vaellus poistetaan 1. asteen ylipäästösuodattimella: tallenteen näkymässä nollavaiheisena (0,5 Hz), live-näkymässä reaaliaikaisena (noin 0,4 Hz) ja PDF:ssä 1 s:n liukuvan keskiarvon vähennyksellä. Suodatus koskee vain esitystä, eikä tallennettua dataa muuteta.</li>
    </ul>
  </details>
  <details id="lisalyonnit"><summary>Lisälyönnit</summary>
    <ul>
      <li><b>R-piikit tunnistetaan EKG:stä</b> Pan–Tompkins-tyyppisesti: kaistanpäästö (noin 5–15 Hz), derivaatta, neliöinti, 150 ms:n liukuva integrointi ja viimeisiä lyöntejä seuraava kynnys, 200 ms:n refraktaariaika. Pitkältä väliltä haetaan puuttuva lyönti matalammalla kynnyksellä, ja T-aallot hylätään. R-piikki on suurin perustasokorjattu poikkeama integroidun huipun lähellä. Vyön omia RR-välejä ei käytetä, koska vyön oma tunnistus jättää leveät lisälyönnit usein huomaamatta.</li>
      <li><b>Häiriöt hylätään:</b> tallenteen ensimmäinen ja viimeinen minuutti (vyön pukeminen ja riisuminen), kontaktittomat jaksot, Bluetooth-katkot sekä lyönnit, joiden amplitudi tai ympäristön (±1 s) vaihteluväli on yli kolminkertainen tallenteen tavalliseen nähden.</li>
      <li>Lyönti on <b>ennenaikainen</b>, kun sen RR-väli on 12–20 % paikallista viitearvoa lyhyempi. Vaadittu määrä kasvaa paikallisen sykevaihtelun mukaan (3 × hajonta). <b>SVES</b> vaatii lisäksi äkillisen lyhenemisen (alle 90 % edellisestä välistä) ja sen, että seuraava väli on vähintään yhtä pitkä kuin ennenaikainen väli ja vähintään 85 % viitteestä. Eteisperäistä lyöntiä ei yleensä seuraa täysi tauko. <b>VES</b>:ltä vaaditaan, että seuraava väli on vähintään 95 % viitteestä. Tauko on <i>kompensatorinen</i>, kun välien summa on 1,75–2,25 kertaa viite. <b>Pari</b> = kaksi ennenaikaista peräkkäin, <b>sarja</b> = vähintään kolme peräkkäin yli 100/min.</li>
      <li><b>Muoto:</b> lyöntiä verrataan ympäröivien normaalien lyöntien mediaanimalliin (QRS-ikkuna −80…+120 ms). Jos korrelaatio on alle 0,85 tai QRS on vähintään 40 ms mallia leveämpi → <b>VES</b> (todennäköisesti kammioperäinen), muuten <b>SVES</b> (todennäköisesti eteisperäinen). 130 Hz:llä yksi näyte on 7,7 ms, joten leveys on karkea arvio. Lisäksi jokaista lyöntiä verrataan malliin: selvästi poikkeava, leveä tai suuri QRS on <b>VES</b>, vaikka lyönti ei tulisi etuajassa (korrelaatio alle 0,70 parhaallakin ±40 ms:n siirrolla, naapurilyönnit malliin sopivia).</li>
      <li>Viitearvo on peräkkäisten välien parikeskiarvon ((RR<sub>i</sub> + RR<sub>i+1</sub>) / 2) liukuva mediaani 31 lyönnin yli. Täysi kompensatorinen tauko ei muuta parikeskiarvoa, joten viite pysyy oikeana myös bigeminiassa. Pitkissä sarjoissa käytetään edeltävien lyöntien viitearvoa, jottei takykardia vedä omaa viitettään alas.</li>
      <li><b>Epäsäännöllinen rytmi:</b> jos sykevälit vaihtelevat kuviottomasti (31 välin ikkunan mediaani yli 5 %) eikä ennen QRS:ää näy toistuvaa P-aaltoa vähintään 30 s:n aikana, jakso raportoidaan epäsäännöllisenä rytminä, joka sopii eteisvärinään. Tämä ei ole diagnoosi. Jakson aikana SVES-merkintöjä ei tehdä. Bigeminia ja trigeminia eivät laukaise tätä, koska niissä kuvio toistuu.</li>
      <li><b>Kohina (versio 8):</b> lisälyönti on yksittäinen poikkeava lyönti puhtaiden lyöntien välissä, kun taas kohina kestää sekunteja ja vääristää myös viereiset lyönnit. Havainto jätetään siksi pois, jos jommankumman naapurilyönnin ympärillä (±0,6 s, enintään puoli lyöntiväliä) on vähintään kuusi terävää piikkiä, jotka ovat yli puolet tavallisen QRS:n korkeudesta. Pelkän muodon perusteella löydetty VES (ei ennenaikainen) hyväksytään lisäksi vain, jos tallenteessa on toinen samanmuotoinen VES (korrelaatio vähintään 0,85): sama kammiopesäke toistaa muotonsa, kohina ei. Kolmanneksi ennenaikainen lyönti jätetään pois, jos vyön oma lyöntitunnistin ei nähnyt sitä: sen RR-välit pysyivät tasaisina koko 7 sekunnin ajan. Oikea ennenaikainen lyönti näkyisi vyölle joko lyhyenä välinä tai, jos vyö ohittaisi sen, kaksinkertaisena välinä. Jos vyö näki saman lyhyen välin ja tauon, havainnon kohdalla on ✓-merkki. Pois jätetyt havainnot näkyvät EKG:n tarkastelussa omana ryhmänään syineen, ja suodatuksen voi kytkeä pois Asetuksista. Lisälyöntien tuntiluku lasketaan ajasta, jolloin signaali oli riittävän puhdas lisälyöntien arvioimiseen, koska kohinainen aika ei ole aikaa ilman lisälyöntejä. Mitattuna kohina vähensi väärien VES-havaintojen osuutta, mutta oikeita VES-lyöntejä menetettiin 2–5 prosenttiyksikköä ja voimakkaassa lihasjännityskohinassa enemmän (tarkemmin Validointi-kohdassa).</li>
      <li><b>Käsin merkitseminen:</b> EKG:n tarkastelussa keskiviivan havainnon voi merkitä häiriöksi (H), jolloin sitä ei lasketa lukuihin, tai varmaksi (Y), mikä palauttaa myös suodattimen pois jättämän havainnon. Merkitse samankaltaiset -toiminto etsii samanmuotoiset havainnot (QRS-alueen korrelaatio vähintään 0,9) ja merkitsee ne ehdotuksiksi, jotka voi hyväksyä tai hylätä yhdellä kertaa. Merkinnät tallentuvat tallenteen kansioon omaan tiedostoonsa, säilyvät uudelleenanalyysissä, ja PDF-raportti kertoo käsin hylättyjen ja palautettujen määrän.</li>
      <li><b>Bigeminiajakso:</b> vähintään kolme ennenaikaista lyöntiä joka toisena lyöntinä.</li>
      <li>Asennoittain lisälyöntien osuus lasketaan kussakin asennossa tapahtuneista lyönneistä, ja määrä tunnissa suhteutetaan asennossa vietettyyn aikaan.</li>
      <li id="ves-viite"><b>Viitearvo:</b> vuorokauden Holter-mittauksissa yli 10 %:n VES-osuutta kaikista lyönneistä pidetään runsaana, ja se on syy näyttää tallenne lääkärille. OpenHolter näyttää tämän huomautuksen VES / h -ruudussa vain, kun tallennetta on vähintään 20 tuntia. Lyhyt tallenne ei kerro koko vuorokaudesta, koska lisälyöntien määrä vaihtelee vuorokauden mittaan. SVES-lyönneille ei ole vastaavaa yksinkertaista prosenttirajaa. Tämä ei ole diagnoosi, eikä pieni osuus sulje pois sydänsairautta.</li>
      <li><b>Rajoitukset:</b> yksikytkentäinen rintakehä-EKG ei näe kaikkia muotoeroja, joten VES/SVES-jako on suuntaa antava. Osa VES-lyönneistä jää löytymättä, ja osa merkinnöistä on vääriä: tulos vaihtelee paljon aineistoittain. SVES-kokonaismäärä on epäluotettava, ja yksi virhe voi hylätä koko sarjan. Eteisvärinää jää löytymättä, varsinkin kun kammiovaste on tasainen. P-aallon raja on tarkistettu vain Holter-kytkennöillä, ei H10:llä. Katso <a href="#/about/validointi">Validointi</a>. Jos EKG:tä ei ole, käytetään varalla vyön RR-välejä.</li>
    </ul>
  </details>
  <details id="validointi"><summary>Validointi: MIT-BIH, INCART, SVDB ja AFDB</summary>
    <ul>
      <li>Lyöntianalyysi on testattu <b>MIT-BIH Arrhythmia Database</b> -aineistolla (PhysioNet): 48 puolen tunnin Holter-nauhoitusta, noin 87 000 lyöntiä, joista jokaisen on luokitellut kaksi kardiologia. Lisäksi testattiin St Petersburg <b>INCART</b> -tietokannalla (75 tallennetta, kytkentä II), <b>SVDB</b>:llä (MIT-BIH Supraventricular, 78 tallennetta) ja <b>AFDB</b>:llä (MIT-BIH Atrial Fibrillation, 23 tallennetta, 233 tuntia). Testi noudattaa ANSI/AAMI EC57 -standardia: luokat N/S/V/F/Q, 150 ms:n osumaikkuna, vertailu 5 minuutin kohdalta alkaen, tahdistetut tallenteet pois lisälyöntitilastoista.</li>
      <li>Signaali näytteistettiin 130 Hz:iin, ja analyysi ajettiin samalla koodilla kuin omille tallenteille. Versio 6 säädettiin vain MIT-BIH:n puoliskolla DS1. <b>SVDB ja AFDB ovat puhdas testi:</b> ne avattiin vasta parametrien lukitsemisen jälkeen. MIT-BIH ja INCART oli nähty edellisen version yhteydessä, joten niiden luvut ovat todennäköisesti optimistisia.</li>
    </ul>
    <div class="table-scroll"><table class="val-table">
      <thead><tr><th>Herkkyys / osuvuus</th><th>SVDB, puhdas testi (78)</th><th>MIT-BIH (44)</th><th>INCART (75)</th></tr></thead>
      <tbody>
        <tr><td>Lyöntien (QRS) tunnistus</td><td>99,9 / 99,4 %</td><td>99,9 / 99,7 %</td><td>99,8 / 99,0 %</td></tr>
        <tr><td>VES</td><td>59,6 / 79,5 %</td><td>82,4 / 90,8 %</td><td>78,1 / 89,9 %</td></tr>
        <tr><td>VES, ilman eteisvärinätallenteita</td><td>59,6 / 79,5 %</td><td>80,8 / 95,2 %</td><td>78,0 / 89,9 %</td></tr>
        <tr><td>VES, tyypillinen yksittäinen + tauko</td><td>88,5 %</td><td>96,0 %</td><td>92,3 %</td></tr>
        <tr><td>SVES</td><td>53,6 / 75,1 %</td><td>32,9 / 69,4 %</td><td>87,6 / 66,3 %</td></tr>
        <tr><td>SVES, tyypillinen yksittäinen + tauko</td><td>90,8 %</td><td>90,0 %</td><td>98,0 %</td></tr>
        <tr><td>Epäsäännöllinen rytmi (eteisvärinä), lyönnit</td><td>–</td><td>93,4 / 75,6 %</td><td>27,6 / 44,7 %</td></tr>
      </tbody>
    </table></div>
    <ul>
      <li><b>Herkkyys</b> = kuinka suuri osa oikeista lyönneistä löytyi. <b>Osuvuus</b> = kuinka suuri osa ohjelman merkinnöistä oli oikeita.</li>
      <li><b>Eteisvärinä, puhdas testi</b> (AFDB, sekunneittain): herkkyys 80,7 %, osuvuus 99,1 %.</li>
      <li><b>Tulkinta:</b> lyönnit löytyvät luotettavasti, ja tyypilliset yksittäiset lisälyönnit löytyvät noin 9 tapauksessa 10:stä. VES- ja SVES-kokonaismäärät ovat suuntaa antavia: puhtaassa testissä VES-lyönneistä löytyi noin 60 % ja SVES-lyönneistä 54 %, ja VES ei parantunut edellisestä versiosta. Eteisvärinähälytys on puhtaassa testissä yleensä oikea, mutta osa eteisvärinästä jää löytymättä.</li>
      <li><b>Rajoitus:</b> Aineistot on nauhoitettu Holter-laitteilla, ei Polar H10:llä. Tulos kertoo algoritmista, ei suoraan vyön kanssa saavutettavasta tarkkuudesta.</li>
      <li>Koko raportti, tallennekohtaiset tulokset ja ohje testin toistamiseen: <span class="mono">docs/VALIDATION.md</span> projektin lähdekoodissa. Testattu versio: OpenHolter 0.3.0, analyysiversio 6.</li>
    </ul>
  </details>
  <details id="hrv"><summary>Sykevälivaihtelu (HRV)</summary>
    <ul>
      <li>Sykevälit otetaan EKG:stä tunnistetuista R-piikeistä. Piikin ajankohta tarkennetaan näytteiden välille paraabelilla huippunäytteen ja sen naapureiden kautta, koska 130 Hz:n näyte on 7,7 ms. Lisälyönnittömissä jaksoissa tulos vastaa vyön omia 1 ms:n RR-välejä. Ilman käyttökelpoista EKG:tä käytetään vyön RR-välejä.</li>
      <li>Laskenta käyttää vain normaalien lyöntien välejä (NN). Pois jätetään lisälyöntien tunnistuksen löytämä lisälyönti (siihen päättyvä lyhyt väli ja sitä seuraava tauko) sekä epäsäännöllisen rytmin jaksot, joissa lyöntien vaihtelu ei ole sykevälivaihtelua. Lisäksi hylätään välit, jotka ovat 300–2000 ms:n ulkopuolella tai poikkeavat yli 20 % 11 lyönnin liukuvasta mediaanista. Pelkkä 20 %:n sääntö päästäisi noin joka viidennen lisälyönnin läpi, ja ne kasvattaisivat RMSSD:tä juuri niissä jaksoissa, joissa lisälyöntejä on paljon.</li>
      <li><b>RMSSD</b> (peräkkäisten NN-välien erotusten neliöllinen keskiarvo) ja <b>SDNN</b> (NN-välien keskihajonta) lasketaan 5 minuutin ikkunoissa. Nämä ovat Task Force 1996 -suosituksen aikatason mittarit. Ikkuna hyväksytään, jos siinä on vähintään 150 lyöntiä ja vähintään 80 % väleistä on hyväksyttyjä. Koko tallenteen arvo on ikkunoiden mediaani.</li>
      <li>Taajuustason mittareita (LF/HF) ei lasketa, koska ne ovat makuuasennossa ja lisälyöntien kanssa epäluotettavia.</li>
    </ul>
  </details>
  <details id="hengitys"><summary>Hengitystiheys</summary>
    <ul>
      <li>Hengitystiheys arvioidaan minuutin jaksoissa (30 s välein) kolmesta lähteestä: rintakehän liike vyön kiihtyvyysanturista, R-piikin korkeuden vaihtelu ja RR-välien vaihtelu (sydän lyö sisäänhengityksellä nopeammin). Jokaisesta otetaan voimakkain taajuushuippu alueelta 6–42 /min.</li>
      <li>Arvio annetaan, kun kaksi lähdettä on yhtä mieltä tai yksi on hyvin selkeä. Liikkeen aikana, lisälyöntien kohdalla ja jos arvio poikkeaa yli 4 /min ympäröivistä minuuteista, arviota ei anneta.</li>
      <li><b>Keskiarvo, keskihajonta ja vaihteluväli</b> lasketaan niistä minuuteista, joille arvio saatiin. Vaihteluväli on 10.–90. persentiili.</li>
      <li><b>Validointi</b> (puhdas testi, CEBS, terveet selällään levossa): arvio 64 %:iin minuuteista, arvioista 92 % enintään 2 /min vertailusta. Unen aikana ja oikealla H10:llä tarkkuutta ei ole mitattu. Uniapneaa ei tunnisteta. Koko raportti: <span class="mono">docs/VALIDATION.md</span>.</li>
    </ul>
  </details>
  <details id="asento"><summary>Kehon asento</summary>
    <ul>
      <li>Asento päätellään painovoimavektorin suunnasta kiihtyvyysanturin sekuntikeskiarvoista.</li>
      <li><b>Vakioakselit:</b> ilman kalibrointia asento lasketaan vyön omista akseleista horisontin suhteen. H10 kiinnittyy vyöhön aina samoin päin, joten selällään painovoima osoittaa anturin z-akselin suuntaan, vasemmalla kyljellä y-akselin suuntaan ja pystyssä x-akselia pitkin. Jos vyö on puettu ylösalaisin, se tunnistetaan pystyasennon aikana, ja kyljet vaihdetaan.</li>
      <li><b>Kalibrointi (valinnainen):</b> tarkentaa asentoa, jos vyö istuu kallellaan. Mitataan suunta selällään ja vasemmalla kyljellä (valinnaisesti myös oikealla kyljellä ja vatsallaan). Kehon pituusakseli on näiden ristitulo. Asento määräytyy pituusakselin ympäri lasketun kiertokulman mukaan lähimmästä kalibroidusta asennosta.</li>
      <li><b>Pystyssä</b>, kun pituusakselin suuntainen komponentti on yli 0,7 g (noin 45°). <b>Kääntyminen</b> (liike), kun suunta muuttuu yli 15° sekunnissa tai kiihtyvyyden suuruuden hajonta on yli 60 mG. Alle 30 s:n asentojaksot yhdistetään viereisiin.</li>
      <li>Jälkikalibroinnissa vertailusuunnat lasketaan käyttäjän merkitsemien jaksojen liikkumattomista sekunneista.</li>
    </ul>
  </details>
  <details id="oireet"><summary>Oiremerkinnät</summary>
    <ul><li>Painalluksen hetki tallennetaan palvelimen kellolla. Lisälyönti etsitään aikaväliltä 15 s ennen merkintää – 2 s sen jälkeen, koska lyönti tunnetaan ennen kuin painiketta ehtii painaa.</li></ul>
  </details>
  <details id="ohjelmisto"><summary>Ohjelmisto ja tietosuoja</summary>
    <ul>
      <li>Python: FastAPI ja Uvicorn (palvelin), bleak ja CoreBluetooth (Bluetooth), NumPy (laskenta), reportlab (PDF). Selaimessa Canvas-grafiikka ja three.js r160 (3D-hahmo, MIT-lisenssi), ei muita ulkoisia kirjastoja.</li>
      <li>Ajetaan taustapalveluna (macOS: LaunchAgent; Windows ja Linux: katso README). Tallenteet ovat gzip-pakattuina raakadatana kansiossa <span class="mono">~/openholter-data</span>, ja analyysit ajetaan erillisessä matalan prioriteetin prosessissa.</li>
      <li>Data pysyy tällä tietokoneella. Sovellus ei käytä pilvipalveluja, analytiikkaa eikä telemetriaa, ja käyttöliittymä ei lataa mitään internetistä.</li>
      <li>Avointa lähdekoodia GNU AGPL-3.0 -lisenssillä.</li>
    </ul>
  </details>`;

// ⓘ next to a figure: opens the matching section of the methods page
const INFO_SVG = `<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6"><circle cx="8" cy="8" r="6.4"/><path d="M8 7.2v4M8 4.7v.1" stroke-linecap="round"/></svg>`;
const infoLink = (sec, label = t("Miten tämä lasketaan?")) =>
  `<a class="info" href="#/about/${sec}" title="${label}" aria-label="${label}">${INFO_SVG}</a>`;

const AboutPage = {
  async mount(el, sec) {
    let s = {};
    try { s = await api("/api/settings"); } catch {}
    el.innerHTML = `
      <div class="page-head fade-in"><div><h1>${t("Menetelmät ja tekniikka")}</h1>
        <div class="sub">OpenHolter ${esc(s.version || "")}${s.build && s.build !== "dev" ? ` · build ${esc(fmtBuild(s.build))}` : ""} · ${t("EKG-tallennin Polar H10 -sykevyölle")}</div></div></div>
      <section class="card methods about-page fade-in">${LANG === "fi" ? METHODS_HTML : (typeof METHODS_HTML_EN !== "undefined" ? METHODS_HTML_EN : METHODS_HTML)}</section>`;
    const all = el.querySelectorAll(".methods details");
    all.forEach((d) => (d.open = !sec)); // whole page open, or just the section that was asked for
    const target = sec && el.querySelector(`#${CSS.escape(sec)}`);
    if (target) {
      target.open = true;
      target.classList.add("flash");
      requestAnimationFrame(() => target.scrollIntoView({ behavior: "smooth", block: "start" }));
    }
  },
  unmount() {},
};

// ------------------------------------------------------------------ settings

function rssiBars(rssi) {
  const lvl = rssi == null ? 0 : rssi > -60 ? 4 : rssi > -70 ? 3 : rssi > -80 ? 2 : 1;
  return `<span class="rssi" title="${rssi ?? "?"} dBm">${[1, 2, 3, 4].map((i) => `<i class="${i <= lvl ? "on" : ""}"></i>`).join("")}</span>`;
}

const SettingsPage = {
  markBg() { this.el.querySelectorAll("#st-bg [data-v]").forEach((x) => x.setAttribute("aria-pressed", String(x.dataset.v === Look.get("bg")))); },
  async mount(el) {
    this.el = el;
    el.innerHTML = `<div class="page-head fade-in"><div><h1>${t("Asetukset")}</h1><div class="sub">${t("Muutokset tallentuvat heti.")}</div></div></div><div id="st"></div>`;
    await this.load();
    this.timer = setInterval(() => this.refreshDevices(), 5000);
  },
  unmount() { clearInterval(this.timer); },
  async load() {
    try { this.s = await api("/api/settings"); } catch (e) { if ($("#st")) $("#st").innerHTML = `<div class="hint">${t("Lataus epäonnistui: {0}", esc(e.message))}</div>`; return; }
    if (!$("#st")) return;
    this.render();
  },
  async refreshDevices() {
    try { this.s = await api("/api/settings"); } catch { return; }
    if ($("#st-dev")) $("#st-dev").innerHTML = this.deviceHtml();
    if ($("#st-seen")) $("#st-seen").innerHTML = this.seenHtml();
    this.bindDevice();
  },
  async save(patch, el) {
    const box = el && el.closest(".field, .st-row"), msg = box ? $(".saved", box) : null;
    try {
      const r = await fetch("/api/settings", { method: "PUT", headers: { "Content-Type": "application/json" }, body: JSON.stringify(patch) });
      const j = await r.json();
      if (!r.ok) throw new Error(j.detail || r.status);
      this.s = j;
      if (msg) { msg.className = "saved ok"; msg.textContent = "✓ " + t("Tallennettu"); setTimeout(() => { if (msg.isConnected) msg.textContent = ""; }, 1800); }
      return true;
    } catch (e) {
      if (msg) { msg.className = "saved err"; msg.textContent = e.message; }
      return false;
    }
  },
  // The strap card's top row: the strap's name and state, a small neutral lock tag by the name, and
  // the action on the right (lock this strap / release). No separate notice box.
  deviceHtml() {
    const s = this.s, c = s.config, d = s.device;
    const locked = c.device_address;
    const tag = `<span class="belt-tag">${locked ? t("lukittu") : t("ei lukittu")}</span>`;
    const action = locked ? `<button class="btn sm" id="st-unlock">${t("Vapauta")}</button>`
      : d && d.address ? `<button class="btn sm" data-lock="${esc(d.address)}"><span class="st-lg">${t("Lukitse tämä vyö")}</span><span class="st-sm">${t("Lukitse")}</span></button>` : "";
    let name, hint, addr = "";
    if (d) {
      name = esc(d.name || "Polar H10");
      hint = [t("Yhdistetty"), d.model, d.firmware && t("laiteohjelmisto {0}", d.firmware)].filter(Boolean).map(esc).join(" · ");
      addr = d.address || "";
    } else if (locked) {
      name = `<span class="mono">${esc(locked)}</span>`;
      hint = `${esc(STATE_TEXT[s.state] || s.state)} · ${t("Pue vyö ja kostuta elektrodit.")}`;
      addr = locked;
    } else {
      name = `<span class="muted">${t("Ei vyötä")}</span>`;
      hint = t("Pue vyö ja kostuta elektrodit.");
    }
    return `<div class="st-l" ${addr ? `title="${esc(addr)}"` : ""}><div class="st-n"><span class="st-ell">${name}</span>${tag}</div><div class="st-h st-ell">${hint}</div></div>
      <div class="st-c">${action}</div>`;
  },
  // "Vaihda vyö": the straps heard nearby as rows, or one centred muted line when there are none
  seenHtml() {
    const s = this.s, locked = s.config.device_address, d = s.device;
    const rows = s.seen.map((x) => {
      const isLocked = locked && locked.toLowerCase() === x.address.toLowerCase();
      const isConn = d && d.address === x.address;
      const when = isConn ? t("yhdistetty") : x.ago < 15 ? t("kuuluu nyt") : t("nähty {0} min sitten", Math.round(x.ago / 60) || "<1");
      return `<div class="belt-row">${rssiBars(x.rssi)}
        <div class="belt-row-name"><b>${esc(x.name)}</b><div class="faint mono small">${esc(x.address)}</div></div>
        <span class="hint">${when}</span>
        ${isConn ? "" : isLocked ? `<span class="belt-tag">${t("lukittu")}</span>` : `<button class="btn sm" data-lock="${esc(x.address)}">${t("Valitse")}</button>`}</div>`;
    }).join("");
    if (rows) return `<div class="belt-list">${rows}</div>`;
    return d ? `<p class="belt-empty">${t("Etsintä on tauolla, kun vyö on yhdistetty.")}</p>`
      : `<p class="belt-empty searching">${t("Etsitään lähistön vöitä…")}</p>`;
  },
  bindDevice() {
    this.el.querySelectorAll("[data-lock]").forEach((b) => (b.onclick = async () => { b.disabled = true; await this.save({ device_address: b.dataset.lock }); this.render(); }));
    const u = $("#st-unlock"); if (u) u.onclick = async () => { await this.save({ device_address: null }); this.render(); };
  },
  calStatus() {
    const k = this.s.calibrations[0];
    const flipped = !k && Live.status && Live.status.upside_down;
    return k ? t("Kalibroitu {0}", calLabel(k.id)) : flipped ? t("vakioakselit, vyö ylösalaisin") : t("vakioakselit");
  },
  render() {
    const s = this.s, c = s.config, ro = s.readonly, disk = s.disk;
    const lan = !ro.auth_enabled && !["127.0.0.1", "localhost", "::1"].includes(ro.host);
    // One column of grouped rows, like the iPhone app's settings and macOS System Settings: the name and
    // at most one hint on the left, the control or value on the right on the name's line. A note that
    // concerns the whole group goes under its card. Two states are a switch, 2–3 short choices a
    // segment, anything else a menu (no free number fields). `stk`: a wide control that goes under the
    // name in a narrow window; switches, buttons, values and short menus stay on the right.
    const row = (name, hint, ctl, cls = "") => `<div class="st-row ${cls}"><div class="st-l"><div class="st-n">${name}</div>${hint ? `<div class="st-h">${hint}</div>` : ""}</div>
      <div class="st-c">${ctl}<span class="saved"></span></div></div>`;
    const wide = (name, body, cls = "") => `<div class="st-row wide ${cls}">${name ? `<div class="st-n">${name}</div>` : ""}<div class="st-w">${body}</div></div>`;
    const sw = (id, on) => `<label class="switch"><input type="checkbox" id="${id}" ${on ? "checked" : ""}><span class="slider"></span></label>`;
    const sel = (key, opts, label) => {
      if (!opts.some(([v]) => String(v) === String(c[key]))) opts = [...opts, [c[key], label(c[key])]]; // a hand-set value stays visible
      return `<select class="st-sel" data-key="${key}">${opts.map(([v, l]) => `<option value="${v}" ${String(c[key]) === String(v) ? "selected" : ""}>${l}</option>`).join("")}</select>`;
    };
    const segB = (id, opts, cur, attr = "data-v") => `<div class="seg" id="${id}">${opts.map(([k2, l]) =>
      `<button ${attr}="${k2}" class="${k2 === cur ? "on" : ""}" aria-pressed="${k2 === cur}">${l}</button>`).join("")}</div>`;
    const midEll = (x, n) => (x.length > n ? x.slice(0, Math.ceil(n * 0.4)) + "…" + x.slice(-Math.floor(n * 0.6)) : x);
    const anMode = c.analysis_time === "end" ? "end" : c.analysis_time ? "time" : "";
    const d = s.device, k = s.calibrations[0], find = c.find_strap !== false;
    const POSE_NAMES = { left: POSTURE.left.label, right: POSTURE.right.label, prone: POSTURE.prone.label };
    const minL = (m) => (m % 60 === 0 ? `${m / 60} h` : `${m} min`);
    $("#st").innerHTML = `
      <div class="settings-page fade-in">
      <h2 class="st-group">${t("Sykevyö")}</h2>
      <section class="card st-card">
        ${row(t("Hae vyötä"), find ? t("Pois päältä, kun tallennat puhelimella.") : t("Kone ei varaa vyötä, joten puhelin voi tallentaa."), sw("st-find", find), "st-sw")}
        ${find ? `<div class="st-row st-dev" id="st-dev">${this.deviceHtml()}</div>
        ${d ? row(t("Paristo"), "", `<span class="st-v">${d.battery ?? "–"} %</span>`) : ""}
        ${wide("", `<details class="st-more" ${!d && !c.device_address && !this.findJustOn ? "open" : ""}><summary>${t("Vaihda vyö")}</summary>
            <div id="st-seen">${this.seenHtml()}</div></details>`)}` : ""}
        ${row(`${t("Asennon kalibrointi")}${infoLink("asento")}`, `<span class="st-status">${esc(this.calStatus())}</span>`,
          `<button class="btn sm" id="st-cal">${t("Kalibroi")}</button>`)}
        ${k ? wide("", `<div class="st-cal">${["left", "right", "prone"].map((p) =>
            `<span><span class="muted">${POSE_NAMES[p]}</span> <b class="num">${String(Math.round(k.quality.angles[p])).replace("-", "−")}°</b>${k.refs[p] ? "" : ` <span class="faint">${t("arvio")}</span>`}</span>`).join("")}
            ${k.quality.warnings.length ? `<span class="st-warn"><button type="button" class="status-chip warn" aria-describedby="st-caltip">${INFO_SVG}${t("huomio")}</button>
              <span class="st-tip" role="tooltip" id="st-caltip"><b>${t("Kalibrointi kannattaa tehdä uudelleen")}</b>${k.quality.warnings.map((w) => `<span>${esc(w)}</span>`).join("")}</span></span>` : ""}</div>`, "sub") : ""}
      </section>
      ${find ? `<div class="st-h st-after">${t("Vyötä ei pariteta käyttöjärjestelmässä. Sulje Polar Beat ja Flow puhelimesta, etteivät ne varaa yhteyttä.")}</div>` : ""}

      <h2 class="st-group">${t("Tallennus")}</h2>
      <section class="card st-card">
        ${row(`<span title="${esc(t("Alkaa 10 s ihokontaktin jälkeen ja päättyy, kun vyö on ollut riisuttuna valitun ajan."))}">${t("Automaattinen aloitus")}</span>`,
          `<span class="switch-text">${!find ? t("Ei käytössä, kun vyön haku on pois") : c.auto_record ? t("Tallennus alkaa, kun vyö puetaan") : t("Tallennus aloitetaan käsin Live-näkymästä")}</span>`, sw("st-auto", c.auto_record), `st-sw${find ? "" : " st-dis"}`)}
        ${row(t("Lopeta, kun vyö on poissa"), "", sel("session_timeout_min", [5, 10, 30, 60].map((m) => [m, minL(m)]), minL), find ? "" : "st-dis")}
        ${row(t("Pidä kone hereillä"), t("Vyö löytyy vain, kun kone on hereillä."),
          sel("prevent_sleep", [["always", t("Aina")], ["plugged", t("Kun laturi on kiinni")], ["recording", t("Tallennuksen aikana")], ["never", t("Ei")]], (v) => v), "stk")}
      </section>

      <h2 class="st-group">${t("Analyysi")}</h2>
      <section class="card st-card">
        ${row(t("Analysoi tallenteet"), t("Ei koskaan tallennuksen aikana."),
          `<input type="time" id="st-antime" value="${anMode === "time" ? c.analysis_time : "12:00"}" ${anMode === "time" ? "" : "hidden"}>
           <select class="st-sel" id="st-anmode">${[["end", t("Heti lopuksi")], ["time", t("Kerran päivässä")], ["", t("Vain käsin")]].map(([v, l]) =>
            `<option value="${v}" ${anMode === v ? "selected" : ""}>${l}</option>`).join("")}</select>`, "stk")}
        ${row(`${t("Jätä kohinan aikaiset lisälyönnit pois")}${infoLink("lisalyonnit")}`, t("Pois jätetyt näkyvät analyysissa erikseen."), sw("st-noise", c.noise_filter !== false), "st-sw")}
        ${row(t("Analysoi kaikki uudelleen"), t("Raakadataan ei kosketa."), `<span class="saved" id="st-reall-msg"></span><button class="btn sm" id="st-reall">${t("Analysoi")}</button>`)}
      </section>

      <h2 class="st-group">${t("Ulkoasu ja kieli")}</h2>
      <section class="card st-card">
        ${row("Kieli · Language", t("PDF-raportti tehdään samalla kielellä."), segB("st-lang", Object.entries(LANGS), LANG, "data-lang"))}
        ${row(t("Teema"), "", segB("st-theme", [["auto", t("Automaattinen")], ["dark", t("Tumma")], ["light", t("Vaalea")]], Theme.pref(), "data-theme"), "stk")}
        ${row(t("Silmäystävällinen"), t("Lämpimät, himmeät sävyt"), sw("st-eye", Eyesaver.get()), "st-sw")}
        ${row(t("Laatat"), "", segB("st-tiles", [["frost", t("Himmeä lasi")], ["full", t("Täysi väri")], ["subtle", t("Hillitty")]], Look.get("tiles")), "stk")}
        ${wide(t("Tausta"), `<div class="bg-pick" id="st-bg">${[["flat", t("Tasainen")], ["dusk", t("Iltarusko")], ["lake", t("Järvi")], ["own", t("Oma kuva")]].map(([k2, l]) =>
            `<button data-v="${k2}" aria-pressed="${k2 === Look.get("bg")}"><b>${k2 === "own" ? `<svg class="ic" viewBox="0 0 24 24" aria-hidden="true"><rect x="3" y="3" width="18" height="18" rx="2"/><circle cx="9" cy="9" r="2"/><path d="m21 15-3.086-3.086a2 2 0 0 0-2.828 0L6 21"/></svg>` : ""}</b>${l}</button>`).join("")}</div>
            <input type="file" id="st-bg-file" accept="image/*" hidden>`)}
      </section>
      ${ro.desktop_app ? "" : `<div class="st-h st-after">${t("Ulkoasu tallentuu tähän selaimeen.")}</div>`}

      <h2 class="st-group">${t("Data ja tietoturva")}</h2>
      <section class="card st-card">
        ${row(`${t("Tallennuskansio")}${infoLink("ohjelmisto", t("Raakadata säilyy aina. Analyysit lasketaan tarvittaessa uudelleen."))}`, "",
          `<span class="st-v mono st-path" title="${esc(disk.path)}">${esc(midEll(disk.path, 40))}</span>${ro.desktop_app ? `<button class="btn sm" id="st-reveal">${t("Näytä")}</button>` : ""}`, "st-pathrow")}
        ${row(t("Tallenteet"), this.freeText(disk.free_bytes), `<span class="st-v">${fmt.int(disk.sessions)} · ${fmt.bytes(disk.bytes)}</span>`)}
        <div id="st-trash"></div>
        ${ro.desktop_app ? "" : `
        ${row(t("Salasana"), !ro.auth_enabled && lan ? t("Näkyy lähiverkossa ilman salasanaa.") : "",
          ro.auth_enabled ? `<span class="st-v">${esc(ro.auth_username)}</span><span class="status-chip">${t("käytössä")}</span>` : `<span class="status-chip warn">${t("pois päältä")}</span>`)}
        ${ro.auth_enabled ? "" : wide("", `<div class="st-h">${t("Aseta salasana palvelinkoneella ja käynnistä palvelu uudelleen:")}</div>
          <div class="st-cmd"><pre class="cmd">${esc(ro.set_password_cmd || "python -m openholter set-password")}</pre><button class="btn sm" id="st-copy">${t("Kopioi")}</button></div>`, "sub")}
        ${row(t("Osoite"), "", `<span class="st-v mono">${esc(ro.lan_url || location.origin)}</span>`)}`}
      </section>
      <div class="st-h st-after">${ro.desktop_app ? t("Käytössä vain tällä koneella.") + " " : ""}${t("Ei pilvipalveluita, analytiikkaa eikä telemetriaa.")}</div>

      <h2 class="st-group">${t("Yhteys ja anturit")}</h2>
      <section class="card st-card">
        ${row(t("Yhdistä uudelleen, jos dataa ei tule"), "", sel("data_timeout_s", [5, 10, 15, 30, 60].map((v) => [v, `${v} s`]), (v) => `${v} s`))}
        ${row(t("Kiihtyvyysanturi"), t("Asentoa varten. Tulee voimaan uudella yhteydellä."),
          sel("acc_sample_rate", [[25, "25 Hz"], [50, "50 Hz"], [100, "100 Hz"], [200, "200 Hz"]], (v) => `${v} Hz`)
          + sel("acc_range_g", [[2, "±2 G"], [4, "±4 G"], [8, "±8 G"]], (v) => `±${v} G`), "stk")}
      </section>
      </div>`;
    this.bindDevice();
    this.el.querySelectorAll("#st-lang [data-lang]").forEach((b) => (b.onclick = () => { if (b.dataset.lang !== LANG) setLang(b.dataset.lang); }));
    this.el.querySelectorAll("#st-theme [data-theme]").forEach((b) => (b.onclick = () => {
      Theme.set(b.dataset.theme);
      this.el.querySelectorAll("#st-theme [data-theme]").forEach((x) => { x.classList.toggle("on", x === b); x.setAttribute("aria-pressed", String(x === b)); });
    }));
    this.el.querySelectorAll("#st-tiles [data-v]").forEach((b) => (b.onclick = () => {
      Look.set("tiles", b.dataset.v);
      if (b.dataset.v === "frost" && Look.get("bg") === "flat") { Look.set("bg", "dusk"); this.markBg(); } // glass needs something behind it
      this.el.querySelectorAll("#st-tiles [data-v]").forEach((x) => { x.classList.toggle("on", x === b); x.setAttribute("aria-pressed", String(x === b)); });
    }));
    const file = $("#st-bg-file");
    this.el.querySelectorAll("#st-bg [data-v]").forEach((b) => (b.onclick = () => {
      if (b.dataset.v === "own") { file.click(); return; } // a photo is asked for every time, so it can be changed
      Look.set("bg", b.dataset.v); this.markBg();
    }));
    file.onchange = async () => {
      const f = file.files[0]; file.value = "";
      if (f && !(await Look.setOwn(f))) toast(t("Kuvaa ei voitu käyttää."));
      this.markBg();
    };
    $("#st-antime").onchange = (e) => { if (e.target.value) this.save({ analysis_time: e.target.value }, e.target); };
    $("#st-noise").onchange = async (e) => {
      if (!(await this.save({ noise_filter: e.target.checked }, e.target))) { e.target.checked = !e.target.checked; return; }
      const msg = $(".saved", e.target.closest(".st-row"));
      if (msg) msg.textContent = "✓ " + t("Analysoidaan uudelleen"); // the server re-queues the analyses on this change
    };
    $("#st-eye").onchange = (e) => Eyesaver.set(e.target.checked);
    const rv = $("#st-reveal");
    if (rv) rv.onclick = () => api("/api/reveal-data", { method: "POST" }).catch(() => toast(t("Kansiota ei voitu avata.")));
    $("#st-find").onchange = async (e) => {
      const on = e.target.checked;
      if (!on && Live.status && Live.status.recording) e.target.checked = true; // stays on until the question is answered
      e.target.disabled = true;
      if (await setFindStrap(on)) { this.s = await api("/api/settings"); this.findJustOn = on; this.render(); this.findJustOn = false; }
      else { e.target.checked = !on; e.target.disabled = false; }
    };
    this.el.querySelectorAll(".st-dis input, .st-dis select").forEach((x) => (x.disabled = true)); // saved value kept, not in use
    $("#st-auto").onchange = async (e) => {
      const on = e.target.checked;
      if (await this.save({ auto_record: on }, e.target)) {
        if (this.s.config.find_strap !== false) $(".switch-text", e.target.closest(".st-row")).textContent = on ? t("Tallennus alkaa, kun vyö puetaan") : t("Tallennus aloitetaan käsin Live-näkymästä");
      } else e.target.checked = !on;
    };
    $("#st-anmode").onchange = async (e) => {
      const m = e.target.value, time = $("#st-antime");
      const v = m === "time" ? (time.value || "12:00") : m;
      if (await this.save({ analysis_time: v }, e.target)) time.hidden = m !== "time";
    };
    this.el.querySelectorAll("select[data-key]").forEach((se) => (se.onchange = () => {
      const key = se.dataset.key;
      this.save({ [key]: typeof c[key] === "number" ? Number(se.value) : se.value }, se);
    }));
    const cp = $("#st-copy");
    if (cp) cp.onclick = async () => {
      try { await navigator.clipboard.writeText($(".st-cmd .cmd").textContent); cp.textContent = "✓ " + t("Kopioitu"); }
      catch { cp.textContent = t("Kopiointi ei onnistunut"); }
      setTimeout(() => { if (cp.isConnected) cp.textContent = t("Kopioi"); }, 1600);
    };
    $("#st-reall").onclick = async () => {
      const r = await api("/api/analyze-all", { method: "POST" });
      $("#st-reall-msg").className = "saved ok"; $("#st-reall-msg").textContent = "✓ " + t("{0} tallennetta jonossa", r.queued);
    };
    $("#st-cal").onclick = () => Calib.open(() => this.load());
    this.renderTrash();
  },
  // "Vapaata 8 Gt · noin 5 kuukautta tallennusta": round-the-clock recording at ~2 MB an hour
  freeText(free) {
    const days = free / 2e6 / 24;
    const span = days < 31 ? t("{0} päivää", Math.max(1, Math.floor(days)))
      : days < 365 ? t("{0} kuukautta", Math.floor(days / 30.4)) : t("{0} vuotta", Math.floor(days / 365));
    return t("Vapaata {0} · noin {1} tallennusta", `${(free / 1e9).toFixed(0)} ${t("Gt")}`, span);
  },
  async renderTrash() {
    const el = $("#st-trash"); if (!el) return;
    let items;
    try { items = await api("/api/trash"); } catch { return; }
    if (!$("#st-trash")) return;
    const total = items.reduce((a, x) => a + x.bytes, 0);
    const count = items.length === 1 ? t("1 tallenne") : t("{0} tallennetta", items.length);
    const note = `<div class="st-h">${t("Poistetut säilyvät 30 päivää.")}</div>`;
    el.className = "st-row wide st-trash";
    el.innerHTML = items.length ? `
      <details class="st-more"><summary><span class="st-l"><span class="st-n">${t("Roskakori")}</span>${note}</span>
        <span class="st-v">${fmt.int(items.length)} · ${fmt.bytes(total)}</span></summary>
        <table class="mini st-trash-t">
        <tr><th>${t("Tallenne")}</th><th>${t("Poistettu")}</th><th>${t("Poistuu lopullisesti")}</th><th>${t("Koko")}</th><th></th></tr>
        ${items.map((x) => {
          const t0 = x.started_wall_ns ? x.started_wall_ns / 1e6 : null, t1 = x.ended_wall_ns ? x.ended_wall_ns / 1e6 : null;
          const day = t0 ? new Date(t0).toLocaleDateString(LOCALE, { day: "numeric", month: "numeric" }) : "";
          const label = t0 ? `${day} ${t1 ? fmt.range(t0, t1) : fmt.clock(t0)}` : x.session_id;
          return `<tr><td><b>${esc(label)}</b></td><td class="hint">${esc(new Date(Date.parse(x.deleted_at)).toLocaleDateString(LOCALE, { day: "numeric", month: "numeric" }))}</td>
            <td class="hint">${x.purge_in_days < 1 ? t("alle vuorokauden päästä") : t("{0} pv päästä", Math.floor(x.purge_in_days))}</td><td class="num">${fmt.bytes(x.bytes)}</td>
            <td style="text-align:right;white-space:nowrap"><button class="btn sm" data-restore="${esc(x.name)}">${t("Palauta")}</button>
              <button class="btn sm ghost-danger" data-purge="${esc(x.name)}" data-label="${esc(label)}">${t("Poista pysyvästi")}</button></td></tr>`;
        }).join("")}</table>
        <div class="btn-row" style="margin-top:10px"><button class="btn sm ghost-danger" id="tr-empty">${t("Tyhjennä roskakori")}</button></div>
      </details>`
      : `<div class="st-disclose"><span class="st-l"><span class="st-n">${t("Roskakori")}</span>${note}</span><span class="st-v">${t("tyhjä")}</span></div>`;
    el.querySelectorAll("[data-restore]").forEach((b) => (b.onclick = async () => {
      const r = await fetch(`/api/trash/${encodeURIComponent(b.dataset.restore)}/restore`, { method: "POST" });
      const j = await r.json().catch(() => ({}));
      toast(r.ok ? t("Tallenne palautettu.") : esc(j.detail || t("Palautus epäonnistui.")));
      this.load();
    }));
    el.querySelectorAll("[data-purge]").forEach((b) => (b.onclick = async () => {
      const ok = await confirmDialog({ title: t("Poistetaanko pysyvästi?"), body: `<b>${esc(b.dataset.label)}</b><br><br>${t("EKG-data poistetaan tietokoneelta lopullisesti. Tätä ei voi perua.")}`, confirm: t("Poista pysyvästi"), danger: true });
      if (!ok) return;
      await fetch(`/api/trash/${encodeURIComponent(b.dataset.purge)}`, { method: "DELETE" });
      toast(t("Poistettu pysyvästi.")); this.load();
    }));
    const empty = $("#tr-empty");
    if (empty) empty.onclick = async () => {
      const ok = await confirmDialog({ title: t("Tyhjennetäänkö roskakori?"), body: `${count} (${fmt.bytes(total)}) ${t("poistetaan tietokoneelta lopullisesti. Tätä ei voi perua.")}`, confirm: t("Tyhjennä"), danger: true });
      if (!ok) return;
      await fetch("/api/trash", { method: "DELETE" });
      toast(t("Roskakori tyhjennetty.")); this.load();
    };
  },
};

// ------------------------------------------------------------------ router

let current = null;
async function route() {
  const hash = location.hash || "#/live";
  const view = $("#view");
  if (current && current.unmount) current.unmount();
  window.scrollTo(0, 0);
  const [, page, arg, arg2] = hash.split("/");
  const alias = { nights: "recordings", night: "recording" };
  if (alias[page]) { location.replace(`#/${alias[page]}${arg ? "/" + arg : ""}`); return; }
  document.querySelectorAll("[data-nav]").forEach((a) => a.classList.toggle("active", a.dataset.nav === (page === "recording" ? "recordings" : page)));
  if (page !== "viewer") document.body.classList.remove("viewer-mode");
  document.body.dataset.page = page || "live";  // lets the CSS drop repeats per page (phone Live)
  if (page === "recordings") { current = RecordingsPage; await RecordingsPage.mount(view); }
  else if (page === "settings") { current = SettingsPage; await SettingsPage.mount(view); }
  else if (page === "about") { current = AboutPage; await AboutPage.mount(view, arg); }
  else if (page === "viewer" && arg) { current = new ViewerView(view, decodeURIComponent(arg), arg2 != null ? Number(arg2) : null); await current.mount(); }
  else if (page === "viewer") { current = ViewerPicker; await ViewerPicker.mount(view); }
  else if (page === "recording" && arg) { current = new RecordingView(view, decodeURIComponent(arg), arg2 != null ? Number(arg2) : null); await current.mount(); }
  else if (page === "calibrate") { // bookmarkable: opens the calibration wizard on top of Live
    current = LivePage; LivePage.mount(view);
    Calib.open(() => { if (location.hash === "#/calibrate") location.replace("#/live"); });
  }
  else { current = LivePage; LivePage.mount(view); }
}

// "20261030.0940" -> "30.10.2026 09.40" / "30/10/2026 09:40"
function fmtBuild(b) {
  const m = /^(\d{4})(\d{2})(\d{2})\.(\d{2})(\d{2})$/.exec(b || "");
  return m ? t("{0}.{1}.{2} {3}.{4}", +m[3], +m[2], m[1], m[4], m[5]) : b;
}

api("/api/status").then((s) => {
  const el = document.getElementById("app-version");
  if (el) el.textContent = `OpenHolter ${s.version}${s.build && s.build !== "dev" ? ` · build ${fmtBuild(s.build)}` : " · " + t("kehitysversio")}`;
}).catch(() => {});

window.addEventListener("hashchange", route);
Theme.init();
Eyesaver.init();
Look.init();
translateStatic();
{
  const sw = document.getElementById("lang-switch");
  if (sw) {
    sw.innerHTML = Object.keys(LANGS).map((k) => `<button data-lang="${k}" class="${k === LANG ? "on" : ""}" title="${LANGS[k]}" lang="${k}" aria-pressed="${k === LANG}">${k.toUpperCase()}</button>`).join("");
    sw.querySelectorAll("button").forEach((b) => (b.onclick = () => { if (b.dataset.lang !== LANG) setLang(b.dataset.lang); }));
  }
}
Live.connect();
Importer.init();
route();
