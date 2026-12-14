// app.js -- the game screen around the WebAssembly core.
//
// You pilot an ROV down a data cable from a cable-laying ship. The ocean
// canvas is the whole screen, drawn like a vector oscilloscope display:
// glowing line art on dark water. Every answer plays a dive, and the HUD
// scope shows your signal sinking toward the noise floor. This file draws
// all of that, plays the sound effects (synthesized with Web Audio), runs
// the air timer, keeps the one-attempt daily record, and moves between the
// HUD, the question card, the input dock and the result card. Matching,
// scoring, depth, the daily set, the exam problems and the share line all
// come from the C++ module.

(() => {
  "use strict";

  const STATS_KEY = "noisefloor.stats.v1";
  const DAILY_KEY = (date) => "noisefloor.daily.v2." + date;
  const MUTE_KEY = "noisefloor.muted";
  const EXAM_COUNT = 8;

  const LANDMARKS = [
    { m: 332, text: "Deepest scuba dive ever made" },
    { m: 2000, text: "Sperm whales hunt this deep" },
    { m: 3700, text: "The ocean's average depth" },
    { m: 3800, text: "The wreck of the Titanic" },
    { m: 8336, text: "Deepest fish ever filmed" },
    { m: 10935, text: "Challenger Deep: the bottom of the ocean" },
  ];
  const ZONES = [
    { m: 0, name: "Sunlight" }, { m: 200, name: "Twilight" }, { m: 1000, name: "Midnight" },
    { m: 4000, name: "Abyssal" }, { m: 6000, name: "Hadal" },
  ];
  const ROV_COLOURS = ["#ffb547", "#ff7a8a", "#78ffb4", "#c3a6ff", "#69e2ff", "#ffe066"];
  const PHOS = "#78ffb4", CYAN = "#69e2ff", AMBER = "#ffb547";

  // Camera: the screen shows VIEW_M metres of water top to bottom, and a
  // followed ROV sits FOCUS of the way down. Near the surface the camera
  // stops so the surface stays at SURF_* of the screen height.
  const VIEW_M = 450, FOCUS = 0.62, SURF_GAME = 0.4, SURF_HOME = 0.46;
  const SNR_SURFACE_DB = 40;

  const $ = (id) => document.getElementById(id);
  const store = {
    get(key) { try { return localStorage.getItem(key); } catch { return null; } },
    set(key, value) { try { localStorage.setItem(key, value); } catch { /* storage blocked: play on without it */ } },
  };
  // Reduced motion keeps the dive (it's the game) but drops the shake and streaks and shortens it.
  const calm = window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches;

  let NF = null, OPT = null, today = "";

  const game = {
    mode: "daily", course: null, players: [], timed: true,
    items: [], q: 0, p: 0, given: [], results: [], passed: new Set(), playing: false,
  };
  const turn = { start: 0, penalty: 0, timerId: 0, done: true, limit: 30, lastTick: 99 };

  function el(tag, attrs = {}, ...children) {
    const node = document.createElement(tag);
    for (const [k, v] of Object.entries(attrs)) {
      if (k === "class") node.className = v; else node.setAttribute(k, v);
    }
    for (const c of children) node.append(c);
    return node;
  }

  const LAYERS = ["home", "handoff", "card", "dock", "result", "final", "board"];
  function showLayers(...names) {
    for (const n of LAYERS) $(n).hidden = !names.includes(n);
  }

  const easeInOut = (k) => (k < 0.5 ? 4 * k * k * k : 1 - Math.pow(-2 * k + 2, 3) / 2);
  const easeOut = (k) => 1 - Math.pow(1 - k, 3);
  const clamp = (x, lo, hi) => Math.max(lo, Math.min(hi, x));
  const zoneAt = (m) => ZONES.filter((z) => m >= z.m).pop().name;
  const total = (r) => r.points.reduce((s, x) => s + x, 0);

  // ---- the daily record: one attempt per day ---------------------------------
  // { status: "playing" | "done", players, points: [[...] per player], pending, lines }
  // "pending" is the question on screen when the page was left; on resume
  // it counts as 0, so reloading can't buy a fresh timer or a second look.

  function loadDaily() {
    try { return JSON.parse(store.get(DAILY_KEY(today)) || "null"); } catch { return null; }
  }
  function saveDaily(rec) { store.set(DAILY_KEY(today), JSON.stringify(rec)); }

  function untilTomorrow() {
    const now = new Date(), next = new Date(now);
    next.setHours(24, 0, 0, 0);
    const mins = Math.max(1, Math.round((next - now) / 60000));
    return mins >= 60 ? `${Math.floor(mins / 60)}h ${mins % 60}m` : `${mins}m`;
  }

  // ---- sound ---------------------------------------------------------------

  const audio = {
    ctx: null, master: null, noiseBuf: null, hum: null,
    muted: store.get(MUTE_KEY) === "1",
    ensure() {
      if (!this.ctx) {
        const AC = window.AudioContext || window.webkitAudioContext;
        if (!AC) return null;
        this.ctx = new AC();
        this.master = this.ctx.createGain();
        this.master.gain.value = this.muted ? 0 : 0.7;
        this.master.connect(this.ctx.destination);
        const len = this.ctx.sampleRate * 2;
        this.noiseBuf = this.ctx.createBuffer(1, len, this.ctx.sampleRate);
        const d = this.noiseBuf.getChannelData(0);
        for (let i = 0; i < len; i++) d[i] = Math.random() * 2 - 1;
      }
      if (this.ctx.state === "suspended") this.ctx.resume();
      return this.ctx;
    },
    setMuted(m) {
      this.muted = m;
      store.set(MUTE_KEY, m ? "1" : "0");
      if (this.master) this.master.gain.setTargetAtTime(m ? 0 : 0.7, this.ctx.currentTime, 0.05);
    },
    tone({ freq, to = freq, dur = 0.15, type = "sine", gain = 0.2, delay = 0, attack = 0.005 }) {
      const ctx = this.ensure();
      if (!ctx || this.muted) return;
      const t = ctx.currentTime + delay;
      const o = ctx.createOscillator(), g = ctx.createGain();
      o.type = type;
      o.frequency.setValueAtTime(freq, t);
      o.frequency.exponentialRampToValueAtTime(Math.max(20, to), t + dur);
      g.gain.setValueAtTime(0.0001, t);
      g.gain.exponentialRampToValueAtTime(gain, t + attack);
      g.gain.exponentialRampToValueAtTime(0.0001, t + dur);
      o.connect(g).connect(this.master);
      o.start(t);
      o.stop(t + dur + 0.05);
    },
    noise({ dur = 0.3, from = 1000, to = from, gain = 0.2, delay = 0, type = "lowpass", q = 1, attack = 0.02 }) {
      const ctx = this.ensure();
      if (!ctx || this.muted) return;
      const t = ctx.currentTime + delay;
      const src = ctx.createBufferSource(), f = ctx.createBiquadFilter(), g = ctx.createGain();
      src.buffer = this.noiseBuf;
      src.loop = true;
      f.type = type;
      f.Q.value = q;
      f.frequency.setValueAtTime(from, t);
      f.frequency.exponentialRampToValueAtTime(Math.max(30, to), t + dur);
      g.gain.setValueAtTime(0.0001, t);
      g.gain.exponentialRampToValueAtTime(gain, t + attack);
      g.gain.exponentialRampToValueAtTime(0.0001, t + dur);
      src.connect(f).connect(g).connect(this.master);
      src.start(t);
      src.stop(t + dur + 0.05);
    },
    startHum() {
      const ctx = this.ensure();
      if (!ctx || this.hum) return;
      const src = ctx.createBufferSource(), f = ctx.createBiquadFilter(), g = ctx.createGain();
      src.buffer = this.noiseBuf;
      src.loop = true;
      f.type = "lowpass";
      f.frequency.value = 380;
      g.gain.value = 0.05;
      src.connect(f).connect(g).connect(this.master);
      src.start();
      this.hum = { f, g };
    },
    humDepth(m) {
      if (!this.hum) return;
      const k = clamp(m / 6000, 0, 1);
      this.hum.f.frequency.setTargetAtTime(380 - 280 * k, this.ctx.currentTime, 0.3);
    },
  };

  const sfx = {
    click: () => audio.tone({ freq: 880, to: 990, dur: 0.04, type: "square", gain: 0.04 }),
    lock: () => {
      audio.tone({ freq: 660, dur: 0.09, type: "triangle", gain: 0.18 });
      audio.tone({ freq: 990, dur: 0.16, type: "triangle", gain: 0.18, delay: 0.08 });
    },
    wrong: () => {
      audio.tone({ freq: 190, to: 110, dur: 0.24, type: "sawtooth", gain: 0.1 });
      audio.noise({ dur: 0.12, from: 600, gain: 0.08 });
    },
    warn: () => audio.tone({ freq: 440, to: 400, dur: 0.1, type: "square", gain: 0.06 }),
    tick: () => audio.tone({ freq: 1800, dur: 0.03, type: "square", gain: 0.04 }),
    splash: () => {
      audio.noise({ dur: 0.55, from: 2400, to: 300, gain: 0.4, type: "bandpass", q: 0.8 });
      audio.tone({ freq: 160, to: 60, dur: 0.4, gain: 0.25 });
    },
    whoosh: (secs) => {
      audio.noise({ dur: secs, from: 900, to: 140, gain: 0.22, attack: 0.25 });
      audio.tone({ freq: 70, to: 38, dur: secs, gain: 0.16, attack: 0.3 });
      // The winch paying out cable: a soft rising whine under the water.
      audio.tone({ freq: 220, to: 330, dur: secs, type: "triangle", gain: 0.025, attack: 0.4 });
    },
    bubble: () => {
      const f = 500 + Math.random() * 700;
      audio.tone({ freq: f, to: f * 1.9, dur: 0.06, gain: 0.05 });
    },
    points: (n) => {
      if (n <= 0) return audio.tone({ freq: 300, to: 220, dur: 0.25, type: "triangle", gain: 0.1 });
      const steps = 2 + Math.min(4, Math.floor(n / 25));
      for (let i = 0; i < steps; i++) audio.tone({ freq: 523 * Math.pow(1.26, i), dur: 0.1, type: "square", gain: 0.06, delay: i * 0.07 });
    },
    ping: () => {
      audio.tone({ freq: 1320, dur: 1.3, gain: 0.12, attack: 0.002 });
      audio.tone({ freq: 1320, dur: 0.9, gain: 0.04, delay: 0.38, attack: 0.002 });
    },
    land: () => {
      audio.tone({ freq: 95, to: 40, dur: 0.4, gain: 0.45 });
      audio.noise({ dur: 0.25, from: 400, to: 120, gain: 0.25 });
    },
    fanfare: () => [523, 659, 784, 1047].forEach((f, i) => audio.tone({ freq: f, dur: 0.22, type: "square", gain: 0.07, delay: i * 0.12 })),
  };

  function renderMute() {
    $("mute").setAttribute("aria-label", audio.muted ? "Turn sound on" : "Turn sound off");
    $("mute-waves").style.display = audio.muted ? "none" : "";
    $("mute-x").style.display = audio.muted ? "" : "none";
  }

  // ---- the ocean -----------------------------------------------------------

  const WATER = [
    [0, [20, 88, 96]], [60, [14, 70, 80]], [200, [9, 50, 60]], [1000, [5, 28, 36]],
    [4000, [3, 14, 19]], [6000, [2, 8, 11]], [10935, [1, 3, 5]],
  ];
  function waterRGB(m) {
    if (m <= 0) return WATER[0][1];
    for (let i = 1; i < WATER.length; i++) {
      if (m <= WATER[i][0]) {
        const [m0, a] = WATER[i - 1], [m1, b] = WATER[i], t = (m - m0) / (m1 - m0);
        return a.map((x, j) => Math.round(x + (b[j] - x) * t));
      }
    }
    return WATER[WATER.length - 1][1];
  }

  const ocean = {
    canvas: null, ctx: null, w: 0, h: 0, dpr: 1,
    cam: 0, rest: { from: 0, to: 0, start: 0 },
    vel: 0, last: 0, specks: [], bubbles: [], decor: [], stars: [],
    rovs: [],          // one per pilot: { name, colour, depth, x, tilt, moving }
    scene: null, drum: 0,
  };
  const ppm = () => ocean.h / VIEW_M;
  const camMin = (surf) => (FOCUS - surf) * VIEW_M;
  const yOf = (m) => ocean.h * FOCUS + (m - ocean.cam) * ppm();
  const mAt = (y) => ocean.cam + (y - ocean.h * FOCUS) / ppm();
  let surfFrac = SURF_HOME;

  function seeded(seed) {
    let s = seed >>> 0;
    return () => ((s = (s * 1664525 + 1013904223) >>> 0) / 4294967296);
  }

  function buildWorld() {
    const rnd = seeded(11);
    const d = [];
    for (let m = 30; m < 380; m += 50 + rnd() * 50) d.push({ kind: "school", m, x: rnd(), n: 3 + Math.floor(rnd() * 5), dir: rnd() < 0.5 ? -1 : 1, speed: 0.4 + rnd() });
    for (let m = 240; m < 1700; m += 110 + rnd() * 120) d.push({ kind: "jelly", m, x: 0.06 + rnd() * 0.88, s: 0.7 + rnd() * 0.7 });
    for (let m = 1150; m < 4600; m += 330 + rnd() * 300) d.push({ kind: "angler", m, x: 0.08 + rnd() * 0.84, s: 0.8 + rnd() * 0.5 });
    d.push({ kind: "whale", m: 1990, x: 0.16 });
    d.push({ kind: "titanic", m: 3800, x: 0.7 });
    for (let m = 4300; m < 6200; m += 450 + rnd() * 400) d.push({ kind: "jelly", m, x: 0.06 + rnd() * 0.88, s: 0.5 + rnd() * 0.4 });
    d.push({ kind: "snailfish", m: 8336, x: 0.3 });
    for (let m = 6600; m < 10600; m += 600 + rnd() * 500) d.push({ kind: "angler", m, x: 0.12 + rnd() * 0.76, s: 0.6 + rnd() * 0.4 });
    ocean.decor = d;
    for (let i = 0; i < 80; i++) ocean.stars.push({ x: rnd(), y: rnd() * 0.85, s: rnd() < 0.15 ? 2 : 1, tw: rnd() * 10 });
    for (let i = 0; i < 90; i++) ocean.specks.push({ x: Math.random(), y: Math.random(), r: 1 + Math.random() * 1.5, drift: 0.2 + Math.random() * 0.8, glow: Math.random() });
  }

  function setupOcean() {
    ocean.canvas = $("ocean");
    ocean.ctx = ocean.canvas.getContext("2d");
    const resize = () => {
      ocean.dpr = Math.min(window.devicePixelRatio || 1, 2);
      ocean.w = window.innerWidth;
      ocean.h = window.innerHeight;
      ocean.canvas.width = ocean.w * ocean.dpr;
      ocean.canvas.height = ocean.h * ocean.dpr;
      ocean.ctx.setTransform(ocean.dpr, 0, 0, ocean.dpr, 0, 0);
      sizeScope();
    };
    window.addEventListener("resize", resize);
    resize();
    buildWorld();
    requestAnimationFrame(frame);
  }

  function sizeScope() {
    const sc = $("scope");
    if (sc && sc.clientWidth) {
      sc.width = sc.clientWidth * ocean.dpr;
      sc.height = sc.clientHeight * ocean.dpr;
    }
  }

  function setRovs(names) {
    const n = names.length;
    ocean.rovs = names.map((name, i) => ({
      name: n > 1 ? name : "", colour: ROV_COLOURS[i % ROV_COLOURS.length], depth: 0,
      x: n === 1 ? 0.56 : 0.3 + (0.5 * i) / (n - 1), tilt: 0, moving: false,
    }));
  }

  function restTo(m, surf = surfFrac) {
    surfFrac = surf;
    ocean.rest = { from: ocean.cam, to: Math.max(m, camMin(surf)), start: performance.now() };
  }

  function frame(now) {
    const dt = Math.min(50, now - (ocean.last || now));
    ocean.last = now;
    const before = ocean.cam;
    if (ocean.scene) {
      updateScene(now);
    } else {
      for (const r of ocean.rovs) r.tilt *= 0.9;
      if (ocean.cam !== ocean.rest.to) {
        const k = Math.min(1, (now - ocean.rest.start) / 1200);
        ocean.cam = k >= 1 ? ocean.rest.to : ocean.rest.from + (ocean.rest.to - ocean.rest.from) * easeOut(k);
      }
    }
    const v = (ocean.cam - before) * 0.004;
    ocean.vel = Math.abs(v) > Math.abs(ocean.vel) ? v : ocean.vel * 0.93;
    ocean.drum += (ocean.scene && ocean.scene.moving ? 0.25 : 0.004) * dt / 16;
    draw(now, dt);
    drawScope(now);
    requestAnimationFrame(frame);
  }

  // ---- drawing: glowing line art ------------------------------------------------

  // Stroke the current path three times, wide and faint to thin and bright,
  // for the phosphor glow of a vector display.
  function glow(colour, width = 1.5, alpha = 1) {
    const { ctx } = ocean;
    ctx.save();
    ctx.strokeStyle = colour;
    ctx.lineJoin = "round";
    ctx.lineCap = "round";
    ctx.globalAlpha = 0.14 * alpha;
    ctx.lineWidth = width * 5;
    ctx.stroke();
    ctx.globalAlpha = 0.32 * alpha;
    ctx.lineWidth = width * 2.4;
    ctx.stroke();
    ctx.globalAlpha = alpha;
    ctx.lineWidth = width;
    ctx.stroke();
    ctx.restore();
  }

  function draw(now, dt) {
    const { ctx } = ocean;
    const shake = ocean.scene && ocean.scene.shake && !calm ? ocean.scene.shake : 0;
    ctx.save();
    if (shake) ctx.translate((Math.random() - 0.5) * shake, (Math.random() - 0.5) * shake);
    drawSkyAndWater(now);
    drawGraticule();
    drawTrench();
    for (const d of ocean.decor) drawDecor(d, now);
    drawSeafloor();
    drawShip(now);
    drawSnow(now);
    drawRuler();
    for (const r of ocean.rovs) drawTether(r, now);
    drawBubbles(dt);
    for (const r of ocean.rovs) drawRov(r, now);
    if (ocean.scene) { drawPopups(now); drawBanner(now); }
    ctx.restore();
  }

  function drawSkyAndWater(now) {
    const { ctx, w, h } = ocean;
    const surfaceY = yOf(0);
    if (surfaceY > 0) {
      // Dusk: deep indigo overhead to a warm band at the horizon.
      const sky = ctx.createLinearGradient(0, surfaceY - h, 0, surfaceY);
      sky.addColorStop(0, "#090726");
      sky.addColorStop(0.62, "#2c1446");
      sky.addColorStop(0.9, "#7a2f52");
      sky.addColorStop(1, "#ff8a5c");
      ctx.fillStyle = sky;
      ctx.fillRect(-20, -20, w + 40, surfaceY + 20);
      for (const s of ocean.stars) {
        const y = surfaceY - (1 - s.y) * Math.min(surfaceY, h * 0.6);
        if (y > surfaceY - 30) continue;
        ctx.globalAlpha = 0.45 + 0.45 * Math.sin(now / 900 + s.tw);
        ctx.fillStyle = "#fff6e0";
        ctx.fillRect(s.x * w, y, s.s, s.s);
      }
      ctx.globalAlpha = 1;
      // Crescent moon: a lit disc, then a disc of the sky itself over most of it.
      const mx = w * 0.84, my = surfaceY - Math.min(surfaceY, h * 0.6) * 0.72, mr = 15;
      ctx.save();
      ctx.shadowColor = "#ffe9b8";
      ctx.shadowBlur = 5;
      ctx.fillStyle = "#ffe9b8";
      ctx.beginPath();
      ctx.arc(mx, my, mr, 0, Math.PI * 2);
      ctx.fill();
      ctx.restore();
      ctx.fillStyle = sky;
      ctx.beginPath();
      ctx.arc(mx - 6, my - 4, mr + 1, 0, Math.PI * 2);
      ctx.fill();
      drawTurbines(now, surfaceY);
    }
    const top = Math.max(0, surfaceY);
    const step = 8;
    for (let y = Math.floor(top); y < h; y += step) {
      ctx.fillStyle = `rgb(${waterRGB(mAt(y + step / 2))})`;
      ctx.fillRect(-20, y, w + 40, step);
    }
    if (surfaceY > -10 && surfaceY < h + 10) {
      ctx.beginPath();
      for (let x = -10; x <= w + 10; x += 8) {
        const y = surfaceY + Math.sin(x / 34 + now / 520) * 2.5 + Math.sin(x / 13 - now / 300) * 1;
        x === -10 ? ctx.moveTo(x, y) : ctx.lineTo(x, y);
      }
      glow(CYAN, 1.4, 0.9);
      // Sunset glints on the water
      const glint = ctx.createLinearGradient(0, surfaceY, 0, surfaceY + 70);
      glint.addColorStop(0, "rgba(255, 138, 92, 0.22)");
      glint.addColorStop(1, "rgba(255, 138, 92, 0)");
      ctx.fillStyle = glint;
      ctx.fillRect(0, surfaceY, w, 70);
    }
  }

  // Offshore wind turbines on the horizon, blades turning, warning lights blinking.
  function drawTurbines(now, surfaceY) {
    const { ctx, w } = ocean;
    const spots = [[0.07, 0.75], [0.17, 1], [0.27, 0.62], [0.72, 0.8], [0.93, 1.05]];
    spots.forEach(([fx, s], i) => {
      const x = fx * w, base = surfaceY - 2, height = 70 * s, top = base - height;
      ctx.beginPath();
      ctx.moveTo(x - 1.5 * s, base); ctx.lineTo(x, top); ctx.lineTo(x + 1.5 * s, base);
      glow("#c9b7e6", 1, 0.7);
      const a = now / 1400 + i * 1.7;
      ctx.beginPath();
      for (let k = 0; k < 3; k++) {
        const ang = a + (k * Math.PI * 2) / 3;
        ctx.moveTo(x, top);
        ctx.lineTo(x + Math.cos(ang) * 26 * s, top + Math.sin(ang) * 26 * s);
      }
      glow("#e8dcff", 1, 0.75);
      if (Math.sin(now / 500 + i) > 0.2) {
        ctx.fillStyle = "#ff4d5e";
        ctx.beginPath();
        ctx.arc(x, top - 2, 2.2, 0, Math.PI * 2);
        ctx.fill();
      }
    });
  }

  function drawGraticule() {
    // The faint grid of a scope screen, over the water.
    const { ctx, w, h } = ocean;
    const top = Math.max(0, yOf(0));
    ctx.fillStyle = "rgba(120, 255, 180, 0.045)";
    for (let i = 1; i < 10; i++) ctx.fillRect(Math.round((w * i) / 10), top, 1, h - top);
  }

  function drawTrench() {
    const { ctx, w, h } = ocean;
    const startM = 5500, topY = Math.max(-20, yOf(startM));
    if (topY > h) return;
    for (const side of [0, 1]) {
      ctx.beginPath();
      const edge = side ? w + 20 : -20;
      ctx.moveTo(edge, topY);
      for (let y = topY; y <= h + 20; y += 10) {
        const m = mAt(y);
        const width = clamp((m - startM) / 5400, 0, 1) * w * 0.2 + 6 + Math.sin(m * 0.013 + side) * 10 + Math.sin(m * 0.05) * 5;
        ctx.lineTo(side ? w - width : width, y);
      }
      ctx.lineTo(edge, h + 20);
      ctx.closePath();
      ctx.fillStyle = "rgb(4, 9, 10)";
      ctx.fill();
      glow(PHOS, 1, 0.35);
    }
  }

  function drawSeafloor() {
    const { ctx, w, h } = ocean;
    const y = yOf(OPT.bottomMetres);
    if (y > h + 10) return;
    ctx.beginPath();
    ctx.moveTo(-20, h + 20);
    for (let x = -20; x <= w + 20; x += 10) ctx.lineTo(x, y + Math.sin(x / 40) * 6 + Math.sin(x / 13) * 3);
    ctx.lineTo(w + 20, h + 20);
    ctx.closePath();
    ctx.fillStyle = "rgb(10, 12, 10)";
    ctx.fill();
    glow(PHOS, 1.2, 0.6);
    // A telecom cable running along the bottom.
    ctx.beginPath();
    for (let x = -20; x <= w + 20; x += 10) {
      const yy = y + 4 + Math.sin(x / 40) * 6 + Math.sin(x / 13) * 3;
      x === -20 ? ctx.moveTo(x, yy) : ctx.lineTo(x, yy);
    }
    glow(AMBER, 1, 0.5);
  }

  // The cable ship, sitting on the surface left of centre, and the point
  // where the tether leaves its stern sheave.
  function shipGeometry() {
    const { w } = ocean;
    const s = w < 520 ? 0.75 : 1;
    const x = w * 0.5 - 30 * s, y = yOf(0);
    return { x, y, s, sheave: { x: x + 20 * s, y: y - 30 * s } };
  }

  function drawShip(now) {
    const { ctx } = ocean;
    const { x, y, s, sheave } = shipGeometry();
    if (y < -120 || y > ocean.h + 60) return;
    const rock = Math.sin(now / 900) * 1.5;
    ctx.save();
    ctx.translate(0, rock);
    // Hull: long and low, bow to the left.
    ctx.beginPath();
    ctx.moveTo(x - 190 * s, y - 16 * s);
    ctx.lineTo(x - 175 * s, y + 8 * s);
    ctx.lineTo(x + 10 * s, y + 8 * s);
    ctx.lineTo(x + 26 * s, y - 14 * s);
    ctx.lineTo(x - 190 * s, y - 16 * s);
    ctx.fillStyle = "rgba(5, 10, 18, 0.95)";
    ctx.fill();
    glow(PHOS, 1.4);
    // Bridge with lit windows, and a mast
    ctx.beginPath();
    ctx.rect(x - 160 * s, y - 44 * s, 52 * s, 28 * s);
    ctx.moveTo(x - 154 * s, y - 52 * s); ctx.lineTo(x - 114 * s, y - 52 * s); ctx.lineTo(x - 108 * s, y - 44 * s);
    ctx.moveTo(x - 140 * s, y - 52 * s); ctx.lineTo(x - 140 * s, y - 70 * s);
    ctx.fillStyle = "rgba(5, 10, 18, 0.95)";
    ctx.fill();
    glow(PHOS, 1.2);
    ctx.fillStyle = "rgba(255, 196, 110, 0.95)";
    for (let i = 0; i < 4; i++) ctx.fillRect(x - 154 * s + i * 12 * s, y - 38 * s, 7 * s, 6 * s);
    ctx.fillStyle = Math.sin(now / 600) > 0 ? "#fff3cf" : "#ffb547";
    ctx.beginPath();
    ctx.arc(x - 140 * s, y - 72 * s, 2.5 * s, 0, Math.PI * 2);
    ctx.fill();
    // Cable drum: turns while the ROV dives.
    const dx = x - 60 * s, dy = y - 28 * s, dr = 15 * s;
    ctx.beginPath();
    ctx.arc(dx, dy, dr, 0, Math.PI * 2);
    for (let k = 0; k < 6; k++) {
      const a = ocean.drum + (k * Math.PI) / 3;
      ctx.moveTo(dx, dy);
      ctx.lineTo(dx + Math.cos(a) * dr, dy + Math.sin(a) * dr);
    }
    glow(AMBER, 1.3);
    // A-frame over the stern, with the sheave the tether runs through
    ctx.beginPath();
    ctx.moveTo(x - 8 * s, y - 14 * s); ctx.lineTo(sheave.x, sheave.y); ctx.lineTo(x + 26 * s, y - 14 * s);
    ctx.moveTo(dx + dr, dy); ctx.lineTo(sheave.x, sheave.y);
    glow(PHOS, 1.2);
    ctx.restore();
  }

  function rovPoint(r) {
    return { x: r.x * ocean.w, y: yOf(r.depth) };
  }

  // The tether from the ship's sheave to the ROV, a slack curve with data
  // packets running down it (faster while diving).
  function drawTether(r, now) {
    const { ctx } = ocean;
    const a = shipGeometry().sheave, b = rovPoint(r);
    b.y -= 24;
    const sag = Math.min(120, Math.abs(b.y - a.y) * 0.25);
    const c = { x: (a.x + b.x) / 2 - sag * 0.6, y: (a.y + b.y) / 2 + sag * 0.15 };
    ctx.beginPath();
    ctx.moveTo(a.x, a.y);
    ctx.quadraticCurveTo(c.x, c.y, b.x, b.y);
    glow(r.colour, 1.2, 0.75);
    const speed = ocean.scene && ocean.scene.moving ? 450 : 1800;
    ctx.fillStyle = "#ffffff";
    for (let k = 0; k < 5; k++) {
      const t = (now / speed + k / 5) % 1;
      const x = (1 - t) * (1 - t) * a.x + 2 * (1 - t) * t * c.x + t * t * b.x;
      const y = (1 - t) * (1 - t) * a.y + 2 * (1 - t) * t * c.y + t * t * b.y;
      ctx.globalAlpha = 0.85;
      ctx.beginPath();
      ctx.arc(x, y, 2, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.globalAlpha = 1;
  }

  function drawRov(r, now) {
    const { ctx } = ocean;
    const p = rovPoint(r);
    const atSurface = r.depth < 1;
    const bob = atSurface ? Math.sin(now / 700) * 2 : Math.sin(now / 500 + r.x * 9) * (r.moving ? 0.5 : 3);
    const s = ocean.w < 520 ? 0.85 : 1;
    ctx.save();
    ctx.translate(p.x, p.y + bob);
    // Headlamps: a beam down and forward, the way the ROV is pitched.
    if (!atSurface) {
      ctx.save();
      ctx.rotate(0.5 + r.tilt * 0.6);
      ctx.globalCompositeOperation = "lighter";
      const beam = ctx.createLinearGradient(20, 0, 210, 0);
      beam.addColorStop(0, "rgba(255, 230, 170, 0.3)");
      beam.addColorStop(1, "rgba(255, 230, 170, 0)");
      ctx.fillStyle = beam;
      ctx.beginPath();
      ctx.moveTo(18 * s, -3); ctx.lineTo(210, -60); ctx.lineTo(210, 60); ctx.lineTo(18 * s, 3);
      ctx.fill();
      ctx.restore();
    }
    ctx.rotate(r.tilt);
    // Frame: a boxy cage with a float block on top
    ctx.beginPath();
    ctx.roundRect(-26 * s, -16 * s, 52 * s, 32 * s, 5 * s);
    ctx.fillStyle = "rgba(6, 14, 16, 0.92)";
    ctx.fill();
    glow(r.colour, 1.6);
    ctx.beginPath();
    ctx.roundRect(-22 * s, -24 * s, 44 * s, 9 * s, 3 * s);
    ctx.fillStyle = r.colour;
    ctx.globalAlpha = 0.85;
    ctx.fill();
    ctx.globalAlpha = 1;
    ctx.beginPath();
    ctx.moveTo(-26 * s, 2 * s); ctx.lineTo(26 * s, 2 * s);
    ctx.moveTo(-8 * s, -16 * s); ctx.lineTo(-8 * s, 16 * s);
    glow(r.colour, 1, 0.6);
    // Thrusters at the corners, spinning
    for (const tx of [-30, 30]) {
      const spin = Math.sin(now / (r.moving ? 30 : 200)) * 6 * s;
      ctx.beginPath();
      ctx.arc(tx * s, 12 * s, 5 * s, 0, Math.PI * 2);
      ctx.moveTo(tx * s, 12 * s - spin); ctx.lineTo(tx * s, 12 * s + spin);
      glow(CYAN, 1, 0.8);
    }
    // Camera eye and lamps
    ctx.fillStyle = "#cfefff";
    ctx.beginPath();
    ctx.arc(14 * s, -4 * s, 5 * s, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = "#06222a";
    ctx.beginPath();
    ctx.arc(15 * s, -4 * s, 2.2 * s, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = "#fff3cf";
    ctx.fillRect(20 * s, 6 * s, 5 * s, 4 * s);
    ctx.fillRect(-25 * s, 6 * s, 5 * s, 4 * s);
    // Manipulator arm
    const reach = Math.sin(now / 900) * 3;
    ctx.beginPath();
    ctx.moveTo(10 * s, 16 * s); ctx.lineTo(20 * s, 24 * s + reach); ctx.lineTo(30 * s, 22 * s + reach);
    ctx.moveTo(30 * s, 22 * s + reach); ctx.lineTo(34 * s, 18 * s + reach);
    ctx.moveTo(30 * s, 22 * s + reach); ctx.lineTo(35 * s, 25 * s + reach);
    glow(r.colour, 1.1, 0.8);
    ctx.restore();
    if (r.name) {
      ctx.save();
      ctx.font = "20px VT323, 'Courier New', monospace";
      ctx.textAlign = "center";
      ctx.fillStyle = r.colour;
      ctx.fillText(r.name.toUpperCase(), p.x, p.y - 34 * s);
      ctx.restore();
    }
    if (r.moving && Math.random() < 0.8) {
      ocean.bubbles.push({ x: p.x + (Math.random() - 0.5) * 50, y: p.y - 10, r: 1.5 + Math.random() * 3, vy: -0.3 - Math.random() * 0.6, vx: (Math.random() - 0.5) * 0.6, life: 1 });
      if (Math.random() < 0.08) sfx.bubble();
    }
  }

  function drawSnow(now) {
    const { ctx, w, h } = ocean;
    const surfaceY = yOf(0);
    const deep = clamp(mAt(h / 2) / 4000, 0, 1);
    for (const s of ocean.specks) {
      s.y -= 0.00005 * s.drift + ocean.vel * s.drift * 0.02;
      s.x += Math.sin(now / 4000 + s.glow * 10) * 0.00004;
      if (s.y < -0.02) { s.y = 1.02; s.x = Math.random(); }
      if (s.y > 1.02) { s.y = -0.02; s.x = Math.random(); }
      const sy = s.y * h;
      if (sy < surfaceY + 6) continue;
      const glowing = s.glow > 1 - deep * 0.35;
      ctx.fillStyle = glowing ? `rgba(120,255,180,${0.5 + 0.4 * Math.sin(now / 600 + s.glow * 20)})` : `rgba(210,240,230,${0.3 - deep * 0.12})`;
      const streak = calm ? 0 : clamp(ocean.vel * 900 * s.drift, -60, 60);
      if (Math.abs(streak) > 3) {
        ctx.fillRect(s.x * w, streak > 0 ? sy : sy + streak, s.r, Math.abs(streak));
      } else {
        ctx.beginPath();
        ctx.arc(s.x * w, sy, s.r * (glowing ? 1.3 : 1), 0, Math.PI * 2);
        ctx.fill();
      }
    }
  }

  function drawDecor(d, now) {
    const { ctx, w, h } = ocean;
    const y = yOf(d.m);
    if (y < -160 || y > h + 160) return;
    if (d.kind === "school") {
      for (let i = 0; i < d.n; i++) {
        const span = w + 120;
        const fx = (((d.x * span + d.dir * now * 0.03 * d.speed + i * 24) % span) + span) % span - 60;
        const fy = y + (i % 3) * 9 + Math.sin(now / 700 + i) * 2;
        ctx.beginPath();
        // a chevron fish
        ctx.moveTo(fx + d.dir * 7, fy); ctx.lineTo(fx - d.dir * 3, fy - 4); ctx.lineTo(fx - d.dir * 7, fy + 3);
        ctx.moveTo(fx + d.dir * 7, fy); ctx.lineTo(fx - d.dir * 3, fy + 4); ctx.lineTo(fx - d.dir * 7, fy - 3);
        glow(CYAN, 1, 0.55);
      }
    } else if (d.kind === "jelly") {
      const bob = Math.sin(now / 900 + d.m) * 6, s = 14 * d.s, x = d.x * w, yy = y + bob;
      ctx.beginPath();
      ctx.arc(x, yy, s, Math.PI, 0);
      ctx.quadraticCurveTo(x, yy + s * 0.4, x - s, yy);
      for (let i = -2; i <= 2; i++) {
        ctx.moveTo(x + i * s * 0.35, yy + 2);
        ctx.quadraticCurveTo(x + i * s * 0.35 + Math.sin(now / 400 + i) * 6, yy + s * 1.2, x + i * s * 0.3, yy + s * 2.2);
      }
      glow("#e59bff", 1, 0.7);
    } else if (d.kind === "angler") {
      const s = 13 * d.s, x = d.x * w + Math.sin(now / 2200 + d.m) * 12;
      ctx.beginPath();
      ctx.ellipse(x, y, s * 1.4, s, 0, 0, Math.PI * 2);
      ctx.moveTo(x + s * 0.5, y - s * 0.8);
      ctx.quadraticCurveTo(x + s * 1.4, y - s * 2.2, x + s * 2.1, y - s * 1.3);
      glow("#3f8f7a", 1, 0.7);
      const pulse = 0.6 + 0.4 * Math.sin(now / 350 + d.m);
      const lure = ctx.createRadialGradient(x + s * 2.1, y - s * 1.3, 0, x + s * 2.1, y - s * 1.3, s * 1.7);
      lure.addColorStop(0, `rgba(170, 255, 220, ${0.95 * pulse})`);
      lure.addColorStop(1, "rgba(170, 255, 220, 0)");
      ctx.fillStyle = lure;
      ctx.fillRect(x + s * 0.4, y - s * 3, s * 3.4, s * 3.4);
    } else if (d.kind === "whale") {
      const x = d.x * w + Math.sin(now / 3000) * 20;
      ctx.beginPath();
      ctx.moveTo(x, y - 14);
      ctx.lineTo(x + 70, y - 16);
      ctx.quadraticCurveTo(x + 120, y - 6, x + 150, y);
      ctx.lineTo(x + 176, y - 14); ctx.lineTo(x + 168, y + 2); ctx.lineTo(x + 178, y + 16); ctx.lineTo(x + 148, y + 6);
      ctx.quadraticCurveTo(x + 70, y + 20, x, y + 12);
      ctx.closePath();
      glow("#7fb7c9", 1.1, 0.7);
    } else if (d.kind === "titanic") {
      const x = d.x * w;
      ctx.beginPath();
      ctx.moveTo(x - 110, y + 18); ctx.lineTo(x + 70, y + 18); ctx.lineTo(x + 104, y - 16); ctx.lineTo(x + 40, y - 12);
      ctx.lineTo(x + 30, y - 28); ctx.lineTo(x - 30, y - 28); ctx.lineTo(x - 40, y - 10); ctx.lineTo(x - 96, y - 8);
      ctx.lineTo(x - 104, y); ctx.closePath();
      ctx.moveTo(x + 6, y - 28); ctx.lineTo(x + 14, y - 66);
      glow("#9fb7a8", 1.1, 0.6);
    } else if (d.kind === "snailfish") {
      const x = d.x * w + Math.sin(now / 1800) * 16;
      ctx.beginPath();
      ctx.ellipse(x, y, 16, 6, 0, 0, Math.PI * 2);
      ctx.moveTo(x - 16, y); ctx.quadraticCurveTo(x - 30, y + Math.sin(now / 300) * 6, x - 40, y);
      glow("#ffc4d6", 1, 0.8);
    }
  }

  function drawRuler() {
    const { ctx, w, h } = ocean;
    const top = Math.max(0, mAt(0)), bottom = mAt(h);
    const x = w - 6;
    ctx.save();
    ctx.fillStyle = "rgba(120, 255, 180, 0.35)";
    ctx.fillRect(x, Math.max(0, yOf(0)), 1.5, h);
    ctx.font = "16px VT323, 'Courier New', monospace";
    ctx.textAlign = "right";
    for (let m = Math.ceil(top / 25) * 25; m <= bottom; m += 25) {
      const y = yOf(m), major = m % 100 === 0;
      ctx.fillStyle = "rgba(120, 255, 180, 0.55)";
      ctx.fillRect(x - (major ? 14 : 6), y, major ? 14 : 6, 1.5);
      if (major && m > 0) ctx.fillText(NF.metresText(m), x - 18, y + 5);
    }
    ctx.textAlign = "left";
    for (const z of ZONES.slice(1)) {
      const y = yOf(z.m);
      if (y < 0 || y > h) continue;
      ctx.setLineDash([3, 7]);
      ctx.beginPath();
      ctx.moveTo(0, y); ctx.lineTo(w - 30, y);
      glow(CYAN, 1, 0.4);
      ctx.setLineDash([]);
      ctx.fillStyle = "rgba(105, 226, 255, 0.95)";
      ctx.fillText(`${z.name.toUpperCase()} ZONE · ${NF.metresText(z.m)}`, 10, y - 6);
    }
    for (const lm of LANDMARKS) {
      const y = yOf(lm.m);
      if (y < 0 || y > h) continue;
      ctx.setLineDash([3, 7]);
      ctx.beginPath();
      ctx.moveTo(0, y); ctx.lineTo(w - 30, y);
      glow(AMBER, 1, 0.4);
      ctx.setLineDash([]);
      ctx.fillStyle = "rgba(255, 210, 150, 0.95)";
      ctx.fillText(`${lm.text.toUpperCase()} · ${NF.metresText(lm.m)}`, 10, y - 6);
    }
    const lead = ocean.rovs.length ? ocean.rovs.reduce((a, b) => (b.depth > a.depth ? b : a)) : null;
    if (lead) {
      const y = yOf(lead.depth);
      if (y > 0 && y < h) {
        ctx.fillStyle = AMBER;
        ctx.beginPath();
        ctx.moveTo(x - 4, y); ctx.lineTo(x - 14, y - 6); ctx.lineTo(x - 14, y + 6);
        ctx.fill();
        ctx.textAlign = "right";
        ctx.fillText("ROV", x - 18, y + 5);
      }
    }
    ctx.restore();
  }

  function drawBubbles(dt) {
    const { ctx } = ocean;
    const rise = (ocean.vel / 0.004) * ppm();
    ctx.strokeStyle = "#d8fff0";
    ctx.lineWidth = 1;
    for (const b of ocean.bubbles) {
      b.x += b.vx * dt * 0.06;
      b.y += b.vy * dt * 0.06 - rise;
      b.life -= dt / 1700;
      ctx.globalAlpha = Math.max(0, b.life) * 0.8;
      ctx.beginPath();
      ctx.arc(b.x, b.y, b.r, 0, Math.PI * 2);
      ctx.stroke();
    }
    ctx.globalAlpha = 1;
    ocean.bubbles = ocean.bubbles.filter((b) => b.life > 0 && b.y > -20);
  }

  function drawPopups(now) {
    const { ctx } = ocean;
    for (const pop of ocean.scene.popups) {
      const k = (now - pop.start) / pop.dur;
      if (k < 0 || k > 1) continue;
      const p = rovPoint(pop.rov);
      const y = p.y - 52 - easeOut(k) * 40;
      ctx.save();
      ctx.globalAlpha = k < 0.12 ? k / 0.12 : 1 - Math.max(0, (k - 0.65) / 0.35);
      ctx.font = `${pop.size}px VT323, 'Courier New', monospace`;
      ctx.textAlign = "center";
      ctx.shadowColor = pop.colour;
      ctx.shadowBlur = 14;
      ctx.fillStyle = pop.colour;
      ctx.fillText(pop.text, p.x, y);
      ctx.restore();
    }
  }

  function drawBanner(now) {
    const b = ocean.scene.banner;
    if (!b) return;
    const k = (now - b.start) / 1900;
    if (k < 0 || k > 1) return;
    const { ctx, w, h } = ocean;
    const size = Math.min(64, w * 0.12), y = h * 0.32;
    ctx.save();
    ctx.globalAlpha = k < 0.15 ? k / 0.15 : 1 - Math.max(0, (k - 0.7) / 0.3);
    ctx.textAlign = "center";
    ctx.font = "20px VT323, 'Courier New', monospace";
    ctx.fillStyle = CYAN;
    ctx.fillText(`ENTERING · ${NF.metresText(b.m)} · SNR ${snrAt(b.m).toFixed(0)} dB`, w / 2, y - size * 0.8);
    ctx.font = `${size}px VT323, 'Courier New', monospace`;
    ctx.shadowColor = PHOS;
    ctx.shadowBlur = 18;
    ctx.fillStyle = "#e2fff1";
    ctx.fillText(`${b.name.toUpperCase()} ZONE`, w / 2, y);
    ctx.restore();
  }

  // ---- the HUD scope: your signal sinking into the noise ----------------------

  const snrAt = (m) => SNR_SURFACE_DB * (1 - clamp(m / OPT.bottomMetres, 0, 1));
  let scopeDepth = 0;

  function drawScope(now) {
    const c = $("scope");
    if (!c || $("hud").hidden) return;
    if (!c.width || c.width !== Math.round(c.clientWidth * ocean.dpr)) sizeScope();
    const g = c.getContext("2d");
    const W = c.width, H = c.height, mid = H / 2;
    g.clearRect(0, 0, W, H);
    g.fillStyle = "rgba(120, 255, 180, 0.08)";
    for (let i = 1; i < 8; i++) g.fillRect(Math.round((W * i) / 8), 0, 1, H);
    g.fillRect(0, Math.round(mid), W, 1);
    const snr = snrAt(scopeDepth);
    // Amplitude scales with SNR in dB, so the trace visibly shrinks toward the
    // fixed noise band as you dive.
    const amp = (H * 0.42) * (0.04 + 0.96 * (snr / SNR_SURFACE_DB));
    const noise = H * 0.07;
    g.beginPath();
    for (let x = 0; x <= W; x += 2) {
      const y = mid - amp * Math.sin((x / W) * Math.PI * 6 - now / 180) + (Math.random() - 0.5) * 2 * noise;
      x === 0 ? g.moveTo(x, y) : g.lineTo(x, y);
    }
    g.strokeStyle = PHOS;
    g.shadowColor = PHOS;
    g.shadowBlur = 6;
    g.lineWidth = 1.5 * (ocean.dpr || 1);
    g.stroke();
    g.shadowBlur = 0;
    $("snr").textContent = `${snr.toFixed(0)} dB`;
  }

  // ---- the dive ----------------------------------------------------------------

  // All pilots' ROVs drop together from their old depths to their new ones.
  // The camera rides the deepest, lagging behind it in proportion to its
  // speed so the ROV visibly plunges down the screen, then catches up.
  function playDive(divers, onDone) {
    const lead = divers.reduce((a, b) => (b.to > a.to ? b : a));
    const delta = Math.max(...divers.map((d) => d.to - d.from));
    const speedUp = calm ? 0.7 : 1;
    const travel = delta > 0 ? clamp(1200 + delta * 1.2, 1600, 3800) * speedUp : 0;
    const wind = 650 * speedUp, settle = 1000 * speedUp;
    divers.forEach((d) => Object.assign(ocean.rovs[d.index], { from: d.from, to: d.to, depth: d.from, points: d.points }));
    const rovs = divers.map((d) => ocean.rovs[d.index]);
    const leadRov = ocean.rovs[lead.index];
    const start = performance.now();
    const popups = rovs.map((rov) => ({
      rov, start: start + 150, dur: 1600, size: rov.points > 0 ? 44 : 32,
      text: `+${rov.points}`, colour: rov.points > 0 ? rov.colour : "#86b3a5",
    }));
    const scoreTo = total(game.results[lead.index]);
    ocean.scene = {
      rovs, popups, start, wind, travel, settle, onDone, lead: leadRov, camFrom: ocean.cam,
      zone: zoneAt(leadRov.from), banner: null, shake: 0, landed: false, canSkipAt: start + 300,
      scoreFrom: scoreTo - lead.points, scoreTo, moving: false,
    };
    ocean.bubbles = [];
    $("skip-hint").hidden = false;
    sfx.points(lead.points);
    if (travel > 0) {
      if (leadRov.from < 1) {
        setTimeout(sfx.splash, wind * 0.55);
        setTimeout(() => sfx.whoosh(travel / 1000), wind * 0.9);
      } else {
        setTimeout(() => sfx.whoosh(travel / 1000), wind * 0.55);
      }
    }
  }

  function updateScene(now) {
    const sc = ocean.scene;
    const t = now - sc.start;
    const k = sc.travel ? clamp((t - sc.wind) / sc.travel, 0, 1) : (t >= sc.wind ? 1 : 0);
    const eased = easeInOut(k);
    sc.moving = sc.travel > 0 && t > sc.wind * 0.5 && k < 1;
    for (const r of sc.rovs) {
      r.depth = r.from + (r.to - r.from) * eased;
      r.moving = sc.moving && r.to > r.from;
      const want = r.to > r.from
        ? (t < sc.wind ? (t / sc.wind) * 0.5 : k < 0.85 ? 0.5 : 0.5 * (1 - (k - 0.85) / 0.15))
        : Math.sin(t / 150) * 0.1;
      r.tilt += (want - r.tilt) * 0.15;
    }
    // Camera: behind the lead ROV by an amount that grows with its speed (m/ms,
    // from the derivative of the easing curve), never above the game's surface line.
    const slope = k < 0.5 ? 12 * k * k : 3 * Math.pow(2 - 2 * k, 2);
    const speed = sc.travel && k > 0 && k < 1 ? ((sc.lead.to - sc.lead.from) * slope) / sc.travel : 0;
    const lag = clamp(speed * 170, 0, VIEW_M * 0.38);
    const target = Math.max(camMin(SURF_GAME), sc.lead.depth - lag);
    ocean.cam = t < sc.wind ? sc.camFrom + (target - sc.camFrom) * easeOut(t / sc.wind) : target;
    setHud(sc.lead.depth, Math.round(sc.scoreFrom + (sc.scoreTo - sc.scoreFrom) * eased));
    audio.humDepth(sc.lead.depth);

    const zone = zoneAt(sc.lead.depth);
    if (zone !== sc.zone) {
      sc.zone = zone;
      sc.banner = { name: zone, m: ZONES.find((z) => z.name === zone).m, start: now };
      sfx.ping();
    }
    if (k >= 1 && !sc.landed) {
      sc.landed = true;
      sc.landAt = now;
      if (sc.travel) {
        sc.shake = clamp((sc.lead.to - sc.lead.from) / 120, 3, 9);
        sfx.land();
        for (const rov of sc.rovs) sc.popups.push({ rov, start: now, dur: 1200, size: 26, text: NF.metresText(rov.to), colour: "#e2fff1" });
      }
    }
    if (sc.shake) sc.shake = sc.shake * 0.86 < 0.4 ? 0 : sc.shake * 0.86;
    if (sc.landed && now - sc.landAt > sc.settle) endScene();
  }

  function endScene() {
    const sc = ocean.scene;
    if (!sc) return;
    for (const r of sc.rovs) { r.depth = r.to; r.moving = false; }
    ocean.scene = null;
    $("skip-hint").hidden = true;
    setHud(sc.lead.depth, sc.scoreTo);
    restTo(sc.lead.depth, SURF_GAME);
    sc.onDone();
  }

  function trySkip(event) {
    if (!ocean.scene || performance.now() < ocean.scene.canSkipAt) return;
    if (event.type === "keydown" && ![" ", "Enter", "Escape"].includes(event.key)) return;
    if (event.target && event.target.closest && event.target.closest("#mute, #restart")) return;
    event.preventDefault();
    endScene();
  }

  // ---- HUD -----------------------------------------------------------------

  function setHud(m, score) {
    $("hud-depth").textContent = NF.metresText(m);
    $("hud-zone").textContent = NF.zone(m);
    scopeDepth = m;
    if (score !== undefined) $("hud-score").textContent = String(score);
  }

  function renderPips() {
    const lead = game.results.reduce((a, b) => (total(b) > total(a) ? b : a), game.results[0]);
    $("pips").replaceChildren(...game.items.map((_, i) => {
      const pts = lead && lead.points[i];
      let cls = "pip";
      if (pts !== undefined) cls += pts === 0 ? " p0" : pts >= 60 ? " p3" : pts >= 30 ? " p2" : " p1";
      if (i === game.q && pts === undefined) cls += " now";
      return el("span", { class: cls });
    }));
    $("pips-label").textContent = `${game.mode === "exam" ? "Problem" : "Prompt"} ${Math.min(game.q + 1, game.items.length)}/${game.items.length}`;
  }

  // Restart: only for the untimed course and precision dives. A daily dive
  // is one attempt, and a timed dive is a run against the clock.
  let restartArmTimer = 0;
  function renderRestart() {
    const allowed = game.playing && game.mode !== "daily" && !game.timed;
    $("restart").hidden = !allowed;
    $("restart").classList.remove("arm");
    $("restart-label").textContent = "Restart";
  }
  function onRestart() {
    audio.ensure();
    const b = $("restart");
    if (!b.classList.contains("arm")) {
      // Ask twice: one stray tap shouldn't throw away a dive.
      b.classList.add("arm");
      $("restart-label").textContent = "Tap again to restart";
      sfx.warn();
      clearTimeout(restartArmTimer);
      restartArmTimer = setTimeout(renderRestart, 2500);
      return;
    }
    clearTimeout(restartArmTimer);
    clearInterval(turn.timerId);
    ocean.scene = null;
    $("skip-hint").hidden = true;
    startGame();
  }

  // ---- start screen --------------------------------------------------------

  const BLURBS = {
    daily: () => `Today's 7 prompts: the same for every pilot on ${today}, and a new set every day. One attempt. Name a correct answer; the rarer it is, the deeper you go.`,
    course: () => "Every prompt in one course. After each dive you see every accepted answer and a study note.",
    exam: () => "Exam prep: calculation problems with random values. The closer your answer, the deeper you go. Each ends with the worked solution.",
  };

  let homeTimer = 0;
  function setMode(mode) {
    game.mode = mode;
    for (const m of ["daily", "course", "exam"]) $("mode-" + m).setAttribute("aria-selected", String(m === mode));
    $("mode-blurb").textContent = BLURBS[mode]();
    $("course-field").hidden = mode === "daily";
    $("key-rarity").hidden = mode === "exam";
    $("key-exam").hidden = mode !== "exam";
    const select = $("course");
    const keep = select.value;
    const examCodes = new Set(NF.problemCourses());
    select.replaceChildren(...NF.courses()
      .filter((c) => mode !== "exam" || examCodes.has(c.code))
      .map((c) => el("option", { value: c.code }, `${c.code} · ${c.title}`)));
    if ([...select.options].some((o) => o.value === keep)) select.value = keep;

    const timed = $("timed"), start = $("start"), note = $("start-note"), players = $("players");
    timed.disabled = mode === "daily";
    players.disabled = false;
    start.disabled = false;
    start.textContent = "▼ Dive ▼";
    note.hidden = true;
    $("played").hidden = true;
    $("timed-label").textContent = mode === "exam" ? `${OPT.examTimeLimit} s air timer` : `${OPT.timeLimit} s air timer`;
    clearInterval(homeTimer);
    if (mode === "daily") {
      timed.checked = true;
      $("timed-label").textContent = `${OPT.timeLimit} s air timer (always on)`;
      const rec = loadDaily();
      if (rec && rec.status === "done") {
        start.disabled = true;
        const tick = () => { start.textContent = `Next dive in ${untilTomorrow()}`; };
        tick();
        homeTimer = setInterval(tick, 30000);
        note.hidden = false;
        note.textContent = "One dive per day. Your result is saved on this device.";
        $("played").hidden = false;
        $("played").replaceChildren(el("span", { class: "sec-label" }, "Today's result"),
          ...(rec.lines || []).map((line) => el("div", { class: "line" }, el("code", {}, line))));
      } else if (rec && rec.status === "playing") {
        start.textContent = "▼ Resume today's dive ▼";
        players.value = rec.players.join(", ");
        players.disabled = true;
        note.hidden = false;
        note.textContent = "You started today's dive. Resume it: the question you left counts as 0 points.";
      } else {
        note.hidden = false;
        note.textContent = "One attempt per day. Leaving partway still uses it.";
      }
    }
  }

  function renderHome() {
    game.playing = false;
    clearInterval(turn.timerId);
    renderRestart();
    setRovs(["You"]);
    restTo(0, SURF_HOME);
    $("hud").hidden = true;
    setMode(game.mode);
    showLayers("home");
  }

  function startGame() {
    audio.ensure();
    audio.startHum();
    sfx.click();
    clearInterval(homeTimer);
    let names = $("players").value.split(",").map((s) => s.trim()).filter(Boolean);
    if (!names.length) names = ["You"];
    game.timed = game.mode === "daily" ? true : $("timed").checked;
    game.course = $("course").value;
    const seed = Math.floor(Math.random() * 2 ** 52);
    let resume = null;
    if (game.mode === "daily") {
      const rec = loadDaily();
      if (rec && rec.status === "done") return renderHome();
      if (rec && rec.status === "playing") { resume = rec; names = rec.players; }
      game.items = NF.daily(today).map((p) => ({ type: "prompt", ...p }));
    } else if (game.mode === "course") {
      const course = NF.courses().find((c) => c.code === game.course);
      game.items = NF.practice(game.course, seed, course.promptCount).map((p) => ({ type: "prompt", ...p }));
    } else {
      game.items = NF.newProblems(game.course, seed, EXAM_COUNT).map((p) => ({ type: "problem", ...p }));
    }
    game.players = names;
    game.results = names.map((name, i) => ({ name, points: resume ? [...(resume.points[i] || [])] : [] }));
    game.q = resume ? game.results[0].points.length : 0;
    if (resume && resume.pending === game.q && game.q < game.items.length) {
      // Left in the middle of a question: it counts as a miss.
      game.results.forEach((r) => r.points.push(0));
      game.q += 1;
    }
    if (game.mode === "daily") saveDaily({ status: "playing", players: names, points: game.results.map((r) => r.points), pending: null });
    game.passed = new Set();
    game.playing = true;
    setRovs(game.players);
    game.results.forEach((r, i) => { ocean.rovs[i].depth = NF.depth(total(r)); });
    $("hud").hidden = false;
    sizeScope();
    setHud(ocean.rovs[0].depth, total(game.results[0]));
    restTo(ocean.rovs[0].depth, SURF_GAME);
    renderRestart();
    if (game.q >= game.items.length) return finishGame();
    beginItem();
  }

  // ---- turns ---------------------------------------------------------------

  const progress = () => `${game.mode === "exam" ? "Problem" : "Prompt"} ${game.q + 1} of ${game.items.length}`;

  function beginItem() {
    game.given = game.players.map(() => null);
    game.p = 0;
    renderPips();
    nextPlayer();
  }

  function nextPlayer() {
    const r = game.results[game.p];
    restTo(ocean.rovs[game.p].depth, SURF_GAME);
    $("hud-who").textContent = game.players.length > 1 ? r.name : "Score";
    setHud(ocean.rovs[game.p].depth, total(r));
    if (game.players.length > 1) {
      $("handoff-progress").textContent = progress();
      $("handoff-title").textContent = `Pass to ${r.name}`;
      $("handoff-go").textContent = `I'm ${r.name}, go`;
      showLayers("handoff");
    } else {
      startTurn();
    }
  }

  function startTurn() {
    const item = game.items[game.q];
    if (game.mode === "daily") {
      const rec = loadDaily();
      if (rec) { rec.pending = game.q; saveDaily(rec); }
    }
    $("card-progress").textContent = progress();
    $("card-course").textContent = `${item.courseCode} ${item.courseTitle}`;
    $("card-player").hidden = game.players.length < 2;
    $("card-player").textContent = game.players[game.p];
    $("card-prompt").textContent = item.text;
    $("card-hint").textContent = item.type === "problem"
      ? `answer in ${item.unitHint}${item.siPrefix ? " · prefixes like k, m, µ work" : ""}`
      : "rarer answers go deeper";
    $("answer").placeholder = item.type === "problem" ? "your number, e.g. 4.7k" : "type one answer…";
    $("answer").inputMode = item.type === "problem" ? "decimal" : "text";
    $("pass").textContent = item.type === "problem" ? "Skip" : "Pass";
    $("ring").hidden = !game.timed;
    $("air-text").textContent = "";
    setFeedback("", "");
    $("answer").value = "";
    $("answer").classList.remove("good", "bad");
    $("answer").disabled = false;
    $("dive").disabled = false;
    showLayers("card", "dock");
    $("answer").focus();

    turn.limit = item.type === "problem" ? OPT.examTimeLimit : OPT.timeLimit;
    turn.start = performance.now();
    turn.penalty = 0;
    turn.done = false;
    turn.lastTick = 99;
    clearInterval(turn.timerId);
    if (game.timed) {
      tick();
      turn.timerId = setInterval(tick, 100);
    }
  }

  const secondsLeft = () => turn.limit - (performance.now() - turn.start) / 1000 - turn.penalty;

  function tick() {
    const left = Math.max(0, secondsLeft());
    $("ring-bar").setAttribute("stroke-dashoffset", String(138.2 * (1 - left / turn.limit)));
    $("ring").classList.toggle("low", left < 10);
    $("ring-text").textContent = String(Math.ceil(left));
    $("air-text").textContent = turn.penalty ? `air · −${turn.penalty} s lost` : "air";
    const whole = Math.ceil(left);
    if (whole <= 5 && whole < turn.lastTick && whole > 0) sfx.tick();
    turn.lastTick = whole;
    if (left <= 0) { sfx.wrong(); endTurn(null, "Out of air."); }
  }

  function setFeedback(text, kind) {
    const f = $("feedback");
    f.textContent = text;
    f.className = kind || "";
  }

  function flagBad() {
    const a = $("answer");
    a.classList.remove("bad");
    void a.offsetWidth;  // restart the shake
    a.classList.add("bad");
  }

  function submitAnswer(event) {
    event.preventDefault();
    if (turn.done) return;
    audio.ensure();
    const typed = $("answer").value;
    if (!typed.trim()) {
      sfx.warn();
      setFeedback("Type an answer, or press " + $("pass").textContent + ".", "warn");
      return flagBad();
    }
    if (game.timed && secondsLeft() <= 0) return endTurn(null, "Out of air.");
    const item = game.items[game.q];
    if (item.type === "problem") {
      const r = NF.checkProblem(item.index, typed);
      if (!r.parsed) {
        sfx.warn();
        setFeedback("Type a number, like 4.7k or 0.0047.", "warn");
        return flagBad();
      }
      return accept({ points: r.points, display: r.typedText, detail: `off by ${r.errorText}` });
    }
    const m = NF.match(item.id, typed);
    if (m.kind === "exact" || m.kind === "typo") {
      return accept({ answer: m.answer, display: m.display, detail: m.kind === "typo" ? `you typed “${typed.trim()}”` : "" });
    }
    if (m.kind === "ambiguous") {
      sfx.warn();
      setFeedback(`That's close to ${m.candidates.join(" and ")}. Type it more exactly.`, "warn");
    } else {
      sfx.wrong();
      if (game.timed) {
        turn.penalty += OPT.wrongPenalty;
        setFeedback(`“${typed.trim()}” isn't on the list. −${OPT.wrongPenalty} s of air.`, "bad");
        tick();
      } else {
        setFeedback(`“${typed.trim()}” isn't on the list.`, "bad");
      }
    }
    flagBad();
    $("answer").select();
  }

  function accept(result) {
    if (turn.done) return;
    turn.done = true;
    clearInterval(turn.timerId);
    sfx.lock();
    $("answer").classList.remove("bad");
    $("answer").classList.add("good");
    $("answer").disabled = true;
    $("dive").disabled = true;
    setFeedback(`Locked in: ${result.display}`, "good");
    setTimeout(() => recordTurn(result), 420);
  }

  function endTurn(result, reason) {
    if (turn.done) return;
    turn.done = true;
    clearInterval(turn.timerId);
    recordTurn(result ? result : { miss: true, display: reason || "Passed.", points: 0 });
  }

  function recordTurn(result) {
    game.given[game.p] = result;
    game.p += 1;
    if (game.p < game.players.length) nextPlayer(); else finishItem();
  }

  // ---- the dive, then the result -------------------------------------------

  function finishItem() {
    const item = game.items[game.q];
    const before = game.results.map(total);
    if (item.type === "prompt") {
      // Everyone is counted before anyone is scored, as in the CLI.
      for (const g of game.given) if (!g.miss) NF.record(item.id, g.answer);
      for (const g of game.given) if (!g.miss) g.points = NF.points(item.id, g.answer);
      store.set(STATS_KEY, NF.saveStats());
    }
    game.given.forEach((g, i) => game.results[i].points.push(g.points));
    if (game.mode === "daily") saveDaily({ status: "playing", players: game.players, points: game.results.map((r) => r.points), pending: null });
    renderResult(item, before);
    const divers = game.results.map((r, i) => ({ index: i, points: game.given[i].points, from: NF.depth(before[i]), to: NF.depth(total(r)) }));
    const lead = divers.reduce((a, b) => (b.to > a.to ? b : a));
    for (const lm of LANDMARKS) if (lm.m > lead.from && lm.m <= lead.to) game.passed.add(lm);
    $("hud-who").textContent = game.players.length > 1 ? game.players[lead.index] : "Score";
    showLayers();  // clear the screen for the dive
    playDive(divers, () => {
      renderPips();
      showLayers("result");
      $("next").focus();
    });
  }

  function renderResult(item, before) {
    $("result-progress").textContent = progress();
    $("result-course").textContent = `${item.courseCode} ${item.courseTitle}`;
    $("result-prompt").textContent = item.text;
    $("result-rows").replaceChildren(...game.given.map((g, i) => {
      const gained = NF.depth(before[i] + g.points) - NF.depth(before[i]);
      const what = el("span", { class: "what" }, g.display);
      if (g.detail) what.append(el("small", {}, g.detail));
      return el("div", { class: "rrow" + (g.miss || g.points === 0 ? " miss" : "") },
        el("span", { class: "who" }, game.players[i]), what,
        el("span", { class: "pts" }, `+${g.points}`, el("small", {}, `↓${NF.metresText(gained)}`)));
    }));
    const isProblem = item.type === "problem";
    $("result-rarity").hidden = isProblem;
    $("result-exam").hidden = !isProblem;
    if (isProblem) {
      const a = NF.problemAnswer(item.index);
      $("exam-answer").textContent = a.answerText;
      $("exam-working").textContent = a.working;
      $("result-note").hidden = true;
    } else {
      const answers = NF.reveal(item.id);
      const picked = new Set(game.given.filter((g) => !g.miss).map((g) => g.answer));
      const showAll = game.mode === "course";
      const listed = answers.filter((a, rank) => showAll || rank < OPT.revealTop || picked.has(a.index));
      const items = listed.map((a) => el("li", { class: picked.has(a.index) ? "picked" : "" },
        el("span", {}, a.display), el("span", {}, `${a.points} pts`), el("span", {}, NF.metresText(NF.depth(a.points)))));
      const hidden = answers.length - listed.length;
      if (hidden > 0) items.push(el("li", { class: "rest" }, el("span", {}, `${hidden} deeper answer${hidden === 1 ? "" : "s"} stay hidden in the daily dive.`)));
      $("result-answers").replaceChildren(...items);
      $("result-note").hidden = !item.note;
      $("result-note").textContent = item.note;
    }
    $("next").textContent = game.q + 1 < game.items.length ? "▼ Keep diving" : "Surface with your result";
  }

  function nextItem() {
    sfx.click();
    game.q += 1;
    if (game.q < game.items.length) beginItem(); else finishGame();
  }

  // ---- final ---------------------------------------------------------------

  function finishGame() {
    const ranked = [...game.results].sort((a, b) => total(b) - total(a));
    const lines = ranked.map((r) => NF.shareLine(r.name, r.points));
    if (game.mode === "daily") saveDaily({ status: "done", players: game.players, points: game.results.map((r) => r.points), pending: null, lines });
    const label = game.mode === "daily" ? `Daily dive · ${today}` : game.mode === "course" ? `Course dive · ${game.course}` : `Precision dive · ${game.course}`;
    const best = NF.depth(total(ranked[0]));
    $("final-eyebrow").textContent = label;
    $("final-depth").textContent = NF.metresText(best);
    $("final-zone").textContent = `${NF.zone(best)} zone · SNR ${snrAt(best).toFixed(0)} dB`;
    $("final-title").textContent = ranked.length > 1 ? `${ranked[0].name} dived deepest, with ${total(ranked[0])} points.` : `You scored ${total(ranked[0])} points.`;
    $("final-lines").replaceChildren(...lines.map((line) => el("div", { class: "line" }, el("code", {}, line))));
    $("copy-status").textContent = "";
    const passed = LANDMARKS.filter((lm) => lm.m <= best);
    $("final-landmarks-wrap").hidden = passed.length === 0;
    $("final-landmarks").replaceChildren(...passed.map((lm) => el("li", {}, el("span", {}, NF.metresText(lm.m)), el("span", {}, lm.text))));
    game.shareText = [`Noise Floor · ${label}`, ...lines].join("\n");
    game.playing = false;
    renderRestart();
    game.q = game.items.length;
    renderPips();
    $("pips-label").textContent = "Dive complete";
    sfx.fanfare();
    setPostStatus(game.mode === "daily" && game.players.length > 1 ? "Pass-and-play dives aren't posted to the leaderboard: one device can't sign in as several pilots." : "");
    if (game.mode === "daily") syncDailyPost();
    showLayers("final");
  }

  function copyResults() {
    const done = () => { $("copy-status").textContent = "Copied. Paste it in the group chat."; };
    const fallback = () => {
      const range = document.createRange();
      range.selectNodeContents($("final-lines"));
      const sel = window.getSelection();
      sel.removeAllRanges();
      sel.addRange(range);
      $("copy-status").textContent = "Copying isn't allowed here. The results are selected, so copy them by hand.";
    };
    try { navigator.clipboard.writeText(game.shareText).then(done, fallback); } catch { fallback(); }
  }

  // ---- leaderboard -----------------------------------------------------------
  // Shared scores live in the page's database (on the claude.ai link only):
  // one document per pilot at boards/<their id>, which only they can write
  // and everyone can read. { nick?, daily: { "YYYY-MM-DD": { points, depth,
  // bars, at } } }. Names come from each viewer's own account (resolved at
  // render, never stored); nick is a name the pilot chose themselves.

  const board = { db: null, user: null, uid: null, docs: new Map(), ready: false, tab: "today", back: ["home"], posting: false, renderToken: 0 };

  async function setupBoard() {
    if (!window.claude || typeof window.claude.use !== "function") return renderBoard();
    try {
      const [db, user] = await Promise.all([window.claude.use("db"), window.claude.use("user")]);
      board.user = user;
      board.uid = user ? await user.id() : null;
      board.db = db;
      if (!db) return renderBoard();
      db.collection("boards").onSnapshot((snap) => {
        board.docs = new Map(snap.docs.filter((d) => d.exists).map((d) => [d.id, d.data()]));
        board.ready = true;
        syncDailyPost();
        renderBoard();
      }, () => { board.db = null; renderBoard(); });
    } catch {
      board.db = null;
    }
    renderBoard();
  }

  // Bars for a list of points, from the C++ share line (name left empty).
  const barsFor = (points) => NF.shareLine("", points).trim().split(/\s{2,}/)[0];

  function setPostStatus(text) { $("post-status").textContent = text; }

  // Post today's finished solo daily dive, once.
  async function syncDailyPost() {
    const rec = loadDaily();
    if (!rec || rec.status !== "done" || rec.players.length !== 1) return;
    if (!board.db || !board.uid || !board.ready || board.posting) return;
    const mine = board.docs.get(board.uid) || {};
    if (mine.daily && mine.daily[today]) return;
    const points = rec.points[0];
    const total = points.reduce((a, b) => a + b, 0);
    const entry = { points: total, depth: NF.depth(total), bars: barsFor(points), at: new Date().toISOString() };
    board.posting = true;
    setPostStatus("Posting to the leaderboard…");
    try {
      await board.db.doc("boards/" + board.uid).set({ ...mine, daily: { ...(mine.daily || {}), [today]: entry } });
      setPostStatus("Posted to the leaderboard.");
    } catch (e) {
      setPostStatus(e && e.code === "invalid_argument"
        ? "Your access to this page can't post scores. Ask the owner to share it with you as an Editor."
        : "Couldn't post your score just now. It will retry next time you open the game.");
    } finally {
      board.posting = false;
    }
  }

  async function renderBoard() {
    const token = ++board.renderToken;
    const list = $("board-list"), empty = $("board-empty");
    $("board-today").setAttribute("aria-selected", String(board.tab === "today"));
    $("board-all").setAttribute("aria-selected", String(board.tab === "all"));
    $("nick-row").hidden = !(board.db && board.uid);
    if (!board.db) {
      list.replaceChildren();
      empty.hidden = false;
      empty.textContent = window.claude
        ? "The leaderboard needs you signed in to Claude with access to this page."
        : "The live leaderboard runs on the game's claude.ai link. Open it there to compare scores with friends.";
      $("board-sub").textContent = "";
      return;
    }
    let rows = [];
    for (const [id, d] of board.docs) {
      const daily = d.daily && typeof d.daily === "object" ? d.daily : {};
      if (board.tab === "today") {
        const e = daily[today];
        if (e && typeof e.depth === "number") rows.push({ id, nick: d.nick, value: e.depth, at: e.at || "", line: `${e.bars || ""} · ${e.points} pts`, small: `${e.points} pts` });
      } else {
        const days = Object.values(daily).filter((e) => e && typeof e.depth === "number");
        if (!days.length) continue;
        const sum = days.reduce((a, e) => a + e.depth, 0), best = Math.max(...days.map((e) => e.depth));
        rows.push({ id, nick: d.nick, value: sum, at: "", line: `${days.length} dive${days.length === 1 ? "" : "s"} · best ${NF.metresText(best)}`, small: "total" });
      }
    }
    rows.sort((a, b) => b.value - a.value || a.at.localeCompare(b.at));
    $("board-sub").textContent = board.tab === "today"
      ? `Daily dive ${today} · ${rows.length} pilot${rows.length === 1 ? "" : "s"}`
      : "Total depth over every daily dive";
    const mine = board.docs.get(board.uid);
    if (document.activeElement !== $("nick")) $("nick").value = (mine && mine.nick) || "";
    const ps = board.user && rows.length ? await board.user.profiles(rows.map((r) => r.id)) : {};
    if (token !== board.renderToken) return;  // a newer render started meanwhile
    list.replaceChildren(...rows.map((r, i) => {
      const p = ps[r.id];
      const name = (p && p.name) || (typeof r.nick === "string" && r.nick.trim()) || "Pilot";
      const img = p && p.avatarUrl ? el("img", { alt: "" }) : el("span");
      if (p && p.avatarUrl) img.src = p.avatarUrl;
      const who = el("span", { class: "who" }, el("b", {}, r.id === board.uid ? `${name} (you)` : name), el("small", {}, r.line));
      return el("li", { class: r.id === board.uid ? "me" : "" },
        el("span", { class: "rank" }, String(i + 1)), img, who,
        el("span", { class: "depth" }, NF.metresText(r.value), el("small", {}, r.small)));
    }));
    empty.hidden = rows.length > 0;
    empty.textContent = board.tab === "today"
      ? "No one has posted today's dive yet. Finish today's daily dive solo and your score goes up here."
      : "No dives posted yet.";
  }

  function openBoard(back) {
    sfx.click();
    board.back = back;
    renderBoard();
    showLayers("board");
  }

  async function saveNick() {
    if (!board.db || !board.uid) return;
    const nick = $("nick").value.trim().slice(0, 24);
    const mine = board.docs.get(board.uid) || {};
    if ((mine.nick || "") === nick) return;
    sfx.click();
    try {
      await board.db.doc("boards/" + board.uid).set({ ...mine, nick });
    } catch (e) {
      $("board-empty").hidden = false;
      $("board-empty").textContent = e && e.code === "invalid_argument"
        ? "Your access to this page can't save a name. Ask the owner to share it with you as an Editor."
        : "Couldn't save your name just now.";
    }
  }

  // ---- boot ----------------------------------------------------------------

  function fail(message) {
    $("loading").hidden = true;
    $("engine-error").hidden = false;
    $("engine-error").textContent = "The game engine couldn't start: " + message;
  }

  for (const m of ["daily", "course", "exam"]) $("mode-" + m).addEventListener("click", () => { audio.ensure(); sfx.click(); setMode(m); });
  $("start").addEventListener("click", startGame);
  $("handoff-go").addEventListener("click", () => { sfx.click(); startTurn(); });
  $("dock").addEventListener("submit", submitAnswer);
  $("pass").addEventListener("click", () => endTurn(null, game.items[game.q].type === "problem" ? "Skipped." : "Passed."));
  $("next").addEventListener("click", nextItem);
  $("copy").addEventListener("click", copyResults);
  $("home-btn").addEventListener("click", () => { sfx.click(); renderHome(); });
  $("mute").addEventListener("click", () => { audio.ensure(); audio.setMuted(!audio.muted); renderMute(); if (!audio.muted) sfx.click(); });
  $("restart").addEventListener("click", onRestart);
  $("board-open").addEventListener("click", () => openBoard(["home"]));
  $("final-board").addEventListener("click", () => openBoard(["final"]));
  $("board-close").addEventListener("click", () => { sfx.click(); showLayers(...board.back); });
  $("board-today").addEventListener("click", () => { board.tab = "today"; renderBoard(); });
  $("board-all").addEventListener("click", () => { board.tab = "all"; renderBoard(); });
  $("nick-save").addEventListener("click", saveNick);
  document.addEventListener("pointerdown", trySkip);
  document.addEventListener("keydown", trySkip);

  createNoiseFloor().then((mod) => {
    NF = mod;
    const err = NF.init("/banks");
    if (err) return fail(err);
    OPT = NF.options();
    today = NF.today();
    const saved = store.get(STATS_KEY);
    if (saved && NF.loadStats(saved)) store.set(STATS_KEY, ""); // unreadable: start counts afresh
    setupOcean();
    renderMute();
    $("loading").hidden = true;
    renderHome();
    ocean.cam = ocean.rest.to;
    setupBoard();
  }).catch((e) => fail(e && e.message ? e.message : String(e)));
})();
