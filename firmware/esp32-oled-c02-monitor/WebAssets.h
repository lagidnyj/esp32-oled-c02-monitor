#pragma once

static const char WEB_INDEX_HTML[] = R"SCDHTML(<!doctype html>
<html lang="uk">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>CO₂ монітор</title>
<link rel="stylesheet" href="style.css">
</head>
<body data-l="0">
<main>
  <header>
    <h1>CO₂ монітор</h1>
    <div class="status">
      <span id="fresh" class="fresh">Очікую дані датчика</span>
      <span id="clock" class="clock" title="Час пристрою (UTC)">Час не синхр.</span>
      <span id="st" class="dot" title="Зв'язок з API"></span>
    </div>
  </header>

  <section class="card hero">
    <div id="cat">😺</div>
    <div>
      <div class="val"><span id="co2">—</span><small>ppm</small></div>
      <div id="lvl">чекаю дані</div>
    </div>
  </section>
  <div class="bar"><i id="mark"></i></div>

  <section class="row">
    <div class="card"><div class="lbl">Температура</div><div class="num"><span id="t">—</span><small>°C</small></div></div>
    <div class="card"><div class="lbl">Вологість</div><div class="num"><span id="h">—</span><small>%</small></div></div>
  </section>

  <section class="card">
    <div class="lbl">CO₂ за сеанс</div>
    <canvas id="chart"></canvas>
  </section>

  <div class="control-grid">
    <section class="card alt">
      <label class="lbl" for="alt">Висота над рівнем моря, м</label>
      <input id="alt" type="number" min="0" max="3000" step="1" inputmode="numeric">
      <button id="save">Зберегти</button>
      <div id="msg"></div>
    </section>

    <section class="card screen-card">
      <div class="lbl">Екран OLED</div>
      <label class="oled-toggle">
        <input id="oledToggle" type="checkbox" checked
               aria-label="Увімкнути або вимкнути OLED екран">
        <span class="toggle-ui" aria-hidden="true"></span>
        <span id="oledState">Увімкнено</span>
      </label>
      <div id="oledMsg" role="status" aria-live="polite"></div>
    </section>

    <section class="card alt">
      <label class="lbl" for="temperatureOffset">Температурна компенсація, °C</label>
      <input id="temperatureOffset" type="number" min="0" max="20" step="0.1" inputmode="decimal">
      <button id="saveTemperatureOffset">Зберегти</button>
      <div id="temperatureOffsetMsg"></div>
    </section>

    <section class="card copilot-card">
      <span class="copilot-icon" aria-hidden="true">✦</span>
      <div>
        <div class="lbl">Авторство</div>
        <p>Проєкт створено за допомогою</p>
        <a href="https://github.com/features/copilot">GitHub Copilot</a>
      </div>
    </section>
  </div>

  <nav class="links">
    <a href="/fs">LittleFS files</a>
    <a href="/wifi">Wi-Fi setup</a>
  </nav>
</main>

<script>
const API = '/api/data';       // GET  -> telemetry + optional alt, temperatureOffset, sampledAt
const API_ALT = '/api/altitude'; // POST <- {"alt":185}
const API_OFFSET = '/api/temperature-offset'; // POST <- {"offset":2.4}
const API_OLED = '/api/oled'; // POST <- {"enabled":true}
const EVERY = 30000;           // мс, період опитування
const MAX = 120;               // точок в історії (~1 год при 30 с)
const SAMPLE_INTERVAL = 30000;
const STALE_GRACE = 15000;

const $ = id => document.getElementById(id);
const hist = [];
let lastSampledAt = null;
let sampleAgeAtResponse = null;
let sampleResponseAt = 0;
let deviceTimeAtResponse = null;
let deviceTimeResponseAt = 0;
let oledEnabled = true;
let oledRequestPending = false;

const LEVELS = [
  [800,  0, '😺', 'Повітря чудове'],
  [1200, 1, '😐', 'Нормально'],
  [1600, 2, '😾', 'Душнувато, час провітрити'],
  [1e9,  3, '🙀', 'Погано, відкрийте вікно']
];

function show(d) {
  const [, l, face, text] = LEVELS.find(x => d.co2 < x[0]);
  document.body.dataset.l = l;
  $('cat').textContent = face;
  $('lvl').textContent = text;
  $('co2').textContent = Math.round(d.co2);
  $('t').textContent = d.t.toFixed(1);
  $('h').textContent = Math.round(d.h);
  $('mark').style.left = Math.min(100, Math.max(0, (d.co2 - 400) / 16)) + '%';
  if (document.activeElement !== $('alt') && d.alt != null) $('alt').value = d.alt;
  if (document.activeElement !== $('temperatureOffset') && d.temperatureOffset != null) {
    $('temperatureOffset').value = Number(d.temperatureOffset).toFixed(1);
  }
}

function setOledState(enabled) {
  oledEnabled = enabled;
  $('oledToggle').checked = enabled;
  $('oledState').textContent = enabled ? 'Увімкнено' : 'Вимкнено';
}

async function poll() {
  let r;
  try {
    r = await fetch(API, { cache: 'no-store' });
  } catch {
    $('st').className = 'dot';
    $('fresh').textContent = 'API недоступний';
    return;
  }

  $('st').className = 'dot ok';
  let d;
  try {
    d = await r.json();
  } catch {
    $('fresh').textContent = 'Некоректна відповідь API';
    return;
  }

  if (d.clockSynchronized && Number.isFinite(d.deviceTime)) {
    deviceTimeAtResponse = d.deviceTime * 1000;
    deviceTimeResponseAt = performance.now();
  } else {
    deviceTimeAtResponse = null;
  }

  if (typeof d.oledEnabled === 'boolean' && !oledRequestPending &&
      document.activeElement !== $('oledToggle')) {
    setOledState(d.oledEnabled);
  }

  if (!r.ok || d.sensorAvailable === false || d.co2 == null) {
    updateStatus();
    if (sampleAgeAtResponse === null) {
      $('fresh').textContent = d.error || 'Очікую перше вимірювання';
    }
    return;
  }

  show(d);
  if (Number.isFinite(d.sampledAt) && Number.isFinite(d.deviceUptime)) {
    const now = performance.now();
    sampleAgeAtResponse = (d.deviceUptime - d.sampledAt) >>> 0;
    sampleResponseAt = now;
    if (d.sampledAt !== lastSampledAt) {
      hist.push(d.co2);
      if (hist.length > MAX) hist.shift();
      lastSampledAt = d.sampledAt;
      draw();
    }
  }
  updateStatus();
}

function updateStatus() {
  const now = performance.now();
  if (deviceTimeAtResponse === null) {
    $('clock').textContent = 'Час не синхр.';
  } else {
    const currentTime = deviceTimeAtResponse + now - deviceTimeResponseAt;
    $('clock').textContent = new Date(currentTime).toLocaleTimeString([], {
      hour: '2-digit',
      minute: '2-digit',
      second: '2-digit',
      timeZone: 'UTC'
    }) + ' UTC';
  }

  if (sampleAgeAtResponse === null) return;
  const age = sampleAgeAtResponse + now - sampleResponseAt;
  const fresh = $('fresh');
  if (age > SAMPLE_INTERVAL + STALE_GRACE) {
    fresh.className = 'fresh stale';
    fresh.textContent = `Дані застаріли · ${Math.floor(age / 1000)} с`;
  } else if (age > SAMPLE_INTERVAL) {
    fresh.className = 'fresh';
    fresh.textContent =
      `Затримка · stale через ${Math.ceil((SAMPLE_INTERVAL + STALE_GRACE - age) / 1000)} с`;
  } else {
    fresh.className = 'fresh ok';
    fresh.textContent = `Нове вимірювання ~${Math.ceil((SAMPLE_INTERVAL - age) / 1000)} с`;
  }
}

function draw() {
  const cv = $('chart'), k = devicePixelRatio || 1;
  const w = cv.clientWidth, h = cv.clientHeight;
  cv.width = w * k; cv.height = h * k;
  const g = cv.getContext('2d');
  g.scale(k, k);
  if (hist.length < 2) return;

  const lo = Math.min(400, ...hist), hi = Math.max(1000, ...hist);
  const x = i => i / (hist.length - 1) * w;
  const y = v => h - 4 - (v - lo) / (hi - lo) * (h - 8);
  const col = getComputedStyle(document.body).getPropertyValue('--c');

  g.strokeStyle = '#262c36';
  g.fillStyle = '#8a93a1';
  g.font = '11px system-ui';
  [800, 1200].forEach(v => {
    if (v > hi) return;
    g.beginPath(); g.moveTo(0, y(v)); g.lineTo(w, y(v)); g.stroke();
    g.fillText(v, 2, y(v) - 3);
  });

  g.beginPath();
  hist.forEach((v, i) => i ? g.lineTo(x(i), y(v)) : g.moveTo(0, y(v)));
  g.strokeStyle = col; g.lineWidth = 2; g.stroke();
  g.lineTo(w, h); g.lineTo(0, h); g.closePath();
  g.globalAlpha = .12; g.fillStyle = col; g.fill();
}

$('save').onclick = async () => {
  const alt = parseInt($('alt').value, 10);
  if (isNaN(alt) || alt < 0 || alt > 3000) { $('msg').textContent = 'Введіть висоту від 0 до 3000 м'; return; }
  try {
    const r = await fetch(API_ALT, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ alt })
    });
    if (!r.ok) throw 0;
    $('msg').textContent = 'Збережено';
  } catch {
    $('msg').textContent = 'Не вдалося зберегти';
  }
};

$('saveTemperatureOffset').onclick = async () => {
  const offset = Number($('temperatureOffset').value);
  if (!Number.isFinite(offset) || offset < 0 || offset > 20 ||
      Math.abs(offset * 10 - Math.round(offset * 10)) > 0.001) {
    $('temperatureOffsetMsg').textContent = 'Введіть значення від 0 до 20 °C з кроком 0.1 °C';
    return;
  }
  try {
    const r = await fetch(API_OFFSET, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ offset })
    });
    if (!r.ok) throw 0;
    $('temperatureOffsetMsg').textContent = 'Збережено';
  } catch {
    $('temperatureOffsetMsg').textContent = 'Не вдалося зберегти';
  }
};

$('oledToggle').addEventListener('change', async () => {
  const previous = oledEnabled;
  const enabled = $('oledToggle').checked;
  oledRequestPending = true;
  $('oledMsg').textContent = 'Застосовую...';
  try {
    const r = await fetch(API_OLED, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ enabled })
    });
    const d = await r.json();
    if (!r.ok || typeof d.enabled !== 'boolean') throw 0;
    setOledState(d.enabled);
    $('oledMsg').textContent = d.enabled ? 'Екран увімкнено' : 'Екран вимкнено';
  } catch {
    setOledState(previous);
    $('oledMsg').textContent = 'Не вдалося змінити стан екрана';
  } finally {
    oledRequestPending = false;
  }
});

addEventListener('resize', draw);
poll();
setInterval(poll, EVERY);
setInterval(updateStatus, 1000);
</script>
</body>
</html>
)SCDHTML";

static const char WEB_STYLE_CSS[] = R"SCDCSS(:root {
  --bg: #0e1116;
  --card: #171b22;
  --line: #262c36;
  --text: #e6e9ee;
  --dim: #8a93a1;
  --c: #4ade80;
}
body[data-l="1"] { --c: #facc15; }
body[data-l="2"] { --c: #fb923c; }
body[data-l="3"] { --c: #f87171; }

* { box-sizing: border-box; }

body {
  margin: 0;
  background: var(--bg);
  color: var(--text);
  font: 16px/1.4 system-ui, -apple-system, "Segoe UI", Roboto, sans-serif;
}

main {
  max-width: 560px;
  margin: 0 auto;
  padding: 20px 16px 40px;
  display: grid;
  gap: 14px;
}

header {
  display: flex;
  align-items: center;
  justify-content: space-between;
}

h1 { margin: 0; font-size: 1.1rem; font-weight: 600; }

.status {
  display: flex;
  align-items: center;
  gap: 8px;
}
.fresh,
.clock { color: var(--dim); font-size: .72rem; }
.fresh { max-width: 140px; text-align: right; }
.clock { white-space: nowrap; }
.fresh.ok { color: #4ade80; }
.fresh.stale { color: #f87171; }

.dot {
  width: 10px;
  height: 10px;
  border-radius: 50%;
  background: #f87171;
}
.dot.ok { background: #4ade80; }

.card {
  background: var(--card);
  border: 1px solid var(--line);
  border-radius: 14px;
  padding: 16px;
}

.hero {
  display: flex;
  align-items: center;
  gap: 18px;
  border-color: var(--c);
  transition: border-color .4s;
}

#cat {
  font-size: 4.5rem;
  line-height: 1;
  user-select: none;
}

.val { font-size: 3.6rem; font-weight: 700; line-height: 1; color: var(--c); transition: color .4s; }
.val small { font-size: 1rem; font-weight: 400; color: var(--dim); margin-left: 6px; }
#lvl { margin-top: 6px; color: var(--dim); }

.bar {
  position: relative;
  height: 6px;
  margin: 18px 0 2px;
  border-radius: 3px;
  background: linear-gradient(90deg, #4ade80 0%, #facc15 35%, #fb923c 60%, #f87171 100%);
}
.bar i {
  position: absolute;
  top: -4px;
  left: 0;
  width: 4px;
  height: 14px;
  margin-left: -2px;
  border-radius: 2px;
  background: #fff;
  transition: left .5s;
}

.row { display: grid; grid-template-columns: 1fr 1fr; gap: 14px; }

.lbl { color: var(--dim); font-size: .85rem; }
.num { font-size: 1.9rem; font-weight: 600; }
.num small { font-size: .9rem; color: var(--dim); margin-left: 3px; }

canvas { display: block; width: 100%; height: 180px; margin-top: 8px; }

.control-grid {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 14px;
}

.screen-card {
  display: grid;
  align-content: start;
  gap: 10px;
}
.oled-toggle {
  display: flex;
  align-items: center;
  gap: 10px;
  cursor: pointer;
}
.oled-toggle input {
  position: absolute;
  width: 1px;
  height: 1px;
  opacity: 0;
}
.toggle-ui {
  position: relative;
  width: 44px;
  height: 24px;
  flex: 0 0 auto;
  border-radius: 12px;
  background: #4b5563;
  transition: background .2s;
}
.toggle-ui::after {
  position: absolute;
  top: 3px;
  left: 3px;
  width: 18px;
  height: 18px;
  border-radius: 50%;
  background: #fff;
  content: "";
  transition: transform .2s;
}
.oled-toggle input:checked + .toggle-ui { background: #4ade80; }
.oled-toggle input:checked + .toggle-ui::after { transform: translateX(20px); }
.oled-toggle input:focus-visible + .toggle-ui {
  outline: 2px solid var(--text);
  outline-offset: 3px;
}
#oledMsg {
  min-height: 1.2em;
  color: var(--dim);
  font-size: .85rem;
}

.copilot-card {
  display: flex;
  align-items: center;
  gap: 14px;
}
.copilot-icon {
  display: grid;
  width: 38px;
  height: 38px;
  flex: 0 0 auto;
  place-items: center;
  border-radius: 50%;
  background: #272d38;
  color: #e6e9ee;
  font-size: 1.4rem;
}
.copilot-card p { margin: 4px 0; color: var(--dim); font-size: .9rem; }
.copilot-card a { color: var(--text); }

.links {
  display: flex;
  justify-content: center;
  gap: 18px;
  padding: 2px 0;
  font-size: .9rem;
}
.links a { color: var(--dim); }

.alt { display: flex; gap: 10px; align-items: center; flex-wrap: wrap; }
.alt label { flex: 1 1 100%; }
.alt input {
  flex: 1;
  min-width: 0;
  padding: 10px 12px;
  border-radius: 10px;
  border: 1px solid var(--line);
  background: var(--bg);
  color: var(--text);
  font: inherit;
}
.alt button {
  padding: 10px 18px;
  border: 0;
  border-radius: 10px;
  background: var(--c);
  color: #0e1116;
  font: inherit;
  font-weight: 600;
  cursor: pointer;
}
.alt input:focus-visible,
.alt button:focus-visible { outline: 2px solid var(--text); outline-offset: 2px; }
#msg { flex: 1 1 100%; min-height: 1.2em; font-size: .85rem; color: var(--dim); }

@media (max-width: 420px) {
  #cat { font-size: 3.4rem; }
  .val { font-size: 2.8rem; }
  .control-grid { grid-template-columns: 1fr; }
  .status { gap: 5px; flex-wrap: wrap; justify-content: flex-end; max-width: 160px; }
  .fresh { flex-basis: 100%; }
  .fresh,
  .clock { font-size: .65rem; }
}
)SCDCSS";
