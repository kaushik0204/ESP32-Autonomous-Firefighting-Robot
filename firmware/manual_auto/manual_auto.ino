#include <WiFi.h>
#include <WebServer.h>
#include <ESP32Servo.h>
#include <DHT.h>

// ================= WIFI =================
const char* ssid     = "YOUR_WIFI_SSID";
const char* password = "YOUR_WIFI_PASSWORD";

WebServer server(80);

// ================= MODE =================
bool autoMode  = false;
bool relayState = false;

// ================= SERVO =================
#define PAN_PIN  18
#define TILT_PIN 19

Servo panServo;
Servo tiltServo;

int panAngle  = 1500;
int tiltAngle = 1500;

// ================= MOTOR =================
#define REN     12
#define LEN     13
#define L_RPWM  25
#define L_LPWM  26
#define R_RPWM  27
#define R_LPWM  14

#define PWM_FREQ  20000
#define PWM_RES   8
#define SPEED     170
#define TURN_SPD  170

// ================= RELAY =================
#define RELAY_PIN 23

// ================= SENSORS =================
#define FIRE1   34
#define FIRE2   35
#define MQ2     32
#define DHTPIN  4
#define DHTTYPE DHT11

DHT dht(DHTPIN, DHTTYPE);

int   fire1Val, fire2Val, gasValue;
float temp, hum;

// ================= AUTONOMOUS STATE =================
// Sent from Python: "left" | "right" | "forward" | "stop"
// plus servo nudges via /move, pump via /auto_cmd
String autoMoveCmd = "stop";
unsigned long lastAutoCmdTime = 0;
#define AUTO_CMD_TIMEOUT 800   // ms — stop if Python goes silent

// ================= ULTRASONIC WATER LEVEL =================
#define TRIG_PIN        5       // ← Change to your TRIG pin
#define ECHO_PIN        17      // ← Change to your ECHO pin
#define TANK_HEIGHT_CM  23      // ← SET THIS: measure your tank's inner height in cm
                                //   (distance from sensor to empty tank bottom)
#define WATER_LEVELS    5       // Number of equal level segments (Empty / L1 / L2 / L3 / Full)

// Returns distance in cm using HC-SR04
float readUltrasonicCM() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  long duration = pulseIn(ECHO_PIN, HIGH, 30000); // 30ms timeout (~5m max)
  if (duration == 0) return -1; // sensor error / out of range
  return duration * 0.0343 / 2.0;
}

// Returns water fill percentage 0–100
int getWaterPercent() {
  float dist = readUltrasonicCM();
  if (dist < 0) return -1; // error
  // dist = distance from sensor to water surface
  // water depth = TANK_HEIGHT_CM - dist
  float waterDepth = TANK_HEIGHT_CM - dist;
  waterDepth = constrain(waterDepth, 0, TANK_HEIGHT_CM);
  return (int)((waterDepth / TANK_HEIGHT_CM) * 100.0);
}

// Returns level index 0 = empty, WATER_LEVELS = full
int getWaterLevel() {
  int pct = getWaterPercent();
  if (pct < 0) return -1;
  return (int)((pct / 100.0) * WATER_LEVELS + 0.5); // round to nearest level
}

// ================= MOTOR FUNCTIONS =================
void stopMotors() {
  ledcWrite(L_RPWM, 0); ledcWrite(L_LPWM, 0);
  ledcWrite(R_RPWM, 0); ledcWrite(R_LPWM, 0);
}
void forward(int spd) {
  ledcWrite(L_RPWM, spd); ledcWrite(L_LPWM, 0);
  ledcWrite(R_RPWM, spd); ledcWrite(R_LPWM, 0);
}
void backward(int spd) {
  ledcWrite(L_RPWM, 0); ledcWrite(L_LPWM, spd);
  ledcWrite(R_RPWM, 0); ledcWrite(R_LPWM, spd);
}
void leftTurn() {
  ledcWrite(L_RPWM, 0);        ledcWrite(L_LPWM, TURN_SPD);
  ledcWrite(R_RPWM, TURN_SPD); ledcWrite(R_LPWM, 0);
}
void rightTurn() {
  ledcWrite(L_RPWM, TURN_SPD); ledcWrite(L_LPWM, 0);
  ledcWrite(R_RPWM, 0);        ledcWrite(R_LPWM, TURN_SPD);
}

// ================= RELAY =================
void relayON()  { digitalWrite(RELAY_PIN, HIGH); relayState = true;  }
void relayOFF() { digitalWrite(RELAY_PIN, LOW);  relayState = false; }
void relayToggle() { relayState ? relayOFF() : relayON(); }

// ================= SERVO MOVE =================
void moveServo(String axis, String dir, int step = 20) {
  if (axis == "pan") {
    if (dir == "left")  panAngle -= step;
    if (dir == "right") panAngle += step;
    panAngle = constrain(panAngle, 1100, 1900);
    panServo.writeMicroseconds(panAngle);
  }
  if (axis == "tilt") {
    if (dir == "up")   tiltAngle += step;
    if (dir == "down") tiltAngle -= step;
    tiltAngle = constrain(tiltAngle, 1100, 1900);
    tiltServo.writeMicroseconds(tiltAngle);
  }
}

// ================= WEBPAGE =================
String webpage() {
  return R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32 Robot</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:sans-serif;background:#f5f5f3;color:#1a1a18;padding:16px;min-height:100vh;user-select:none}
h1{font-size:18px;font-weight:500;margin-bottom:4px}
.sub{font-size:13px;color:#888}
.header{display:flex;align-items:center;justify-content:space-between;margin-bottom:20px}
.badge{font-size:11px;padding:3px 10px;border-radius:20px;font-weight:500;background:#dcfce7;color:#166534;border:0.5px solid #86efac}
.badge.off{background:#fee2e2;color:#991b1b;border-color:#fca5a5}
.grid2{display:grid;grid-template-columns:1fr 1fr;gap:12px;margin-bottom:12px}
.grid4{display:grid;grid-template-columns:repeat(4,1fr);gap:8px;margin-bottom:12px}
.card{background:#fff;border:0.5px solid #ddd;border-radius:12px;padding:14px 16px}
.card-title{font-size:11px;font-weight:500;color:#888;text-transform:uppercase;letter-spacing:0.05em;margin-bottom:10px}
.metric{background:#f5f5f3;border-radius:8px;padding:12px;text-align:center}
.metric .label{font-size:11px;color:#888;margin-bottom:4px}
.metric .val{font-size:20px;font-weight:500}
.metric .unit{font-size:12px;color:#888;margin-left:2px}
.fire-ok{color:#16a34a}.fire-warn{color:#dc2626}
.dpad{display:grid;grid-template-columns:repeat(3,52px);grid-template-rows:repeat(3,52px);gap:6px;margin:0 auto;width:fit-content}
.btn{background:#fff;border:0.5px solid #ccc;border-radius:8px;cursor:pointer;font-size:13px;font-weight:500;color:#1a1a18;
     display:flex;align-items:center;justify-content:center;width:100%;height:100%;transition:background .1s,transform .05s;
     -webkit-tap-highlight-color:transparent;touch-action:none}
.btn:active,.btn.pressed{transform:scale(0.93);background:#e8e8e6;border-color:#aaa}
.btn.danger{background:#fee2e2;color:#991b1b;border-color:#fca5a5}
.btn.danger.pressed{background:#fecaca}
.btn.success{background:#dcfce7;color:#166534;border-color:#86efac}
.btn.success.pressed{background:#bbf7d0}
.btn.relay-on{background:#dcfce7;color:#166534;border-color:#86efac;font-size:11px}
.btn.relay-off{background:#f3f4f6;color:#6b7280;border-color:#d1d5db;font-size:11px}
.btn-row{display:flex;gap:8px}
.btn-row .btn{height:40px;flex:1}
.mode-row{display:flex;gap:8px;margin-bottom:12px}
.mode-btn{flex:1;height:38px;border-radius:8px;border:0.5px solid #ccc;background:#fff;cursor:pointer;font-size:13px;font-weight:500;color:#888}
.mode-btn.active-manual{background:#eff6ff;color:#1d4ed8;border-color:#93c5fd}
.mode-btn.active-auto{background:#fffbeb;color:#92400e;border-color:#fcd34d}
.servo-grid{display:grid;grid-template-columns:1fr 1fr;gap:8px}
.servo-btn{height:44px}
.separator{width:100%;height:0.5px;background:#eee;margin:8px 0}
.gas-bar-wrap{background:#f0f0ee;border-radius:4px;height:8px;overflow:hidden;margin-top:6px}
.gas-bar{height:100%;border-radius:4px;background:#f59e0b;transition:width .5s}
.refresh-btn{background:none;border:0.5px solid #ddd;border-radius:8px;padding:6px 12px;font-size:12px;color:#888;cursor:pointer}
.key-hint{font-size:10px;color:#aaa;margin-top:6px;text-align:center;line-height:1.6}
.key-hint b{color:#888}
.auto-status{font-size:12px;color:#92400e;background:#fffbeb;border:0.5px solid #fcd34d;border-radius:8px;
             padding:6px 10px;margin-bottom:10px;display:none}
.auto-status.show{display:block}

/* ── Water Level Card ─────────────────────────────────── */
.water-card{background:#fff;border:0.5px solid #ddd;border-radius:12px;padding:14px 16px;margin-bottom:12px}
.water-header{display:flex;align-items:center;justify-content:space-between;margin-bottom:12px}
.water-title{font-size:11px;font-weight:500;color:#888;text-transform:uppercase;letter-spacing:0.05em}
.water-pct{font-size:22px;font-weight:600;color:#0ea5e9}
.water-pct .unit{font-size:13px;color:#888;font-weight:400;margin-left:2px}
.water-pct.warn{color:#f59e0b}
.water-pct.crit{color:#dc2626}
.water-segments{display:flex;gap:5px;align-items:flex-end;height:56px;margin-bottom:8px}
.water-seg{flex:1;border-radius:4px 4px 0 0;transition:height .5s ease,background .5s ease;background:#e0f2fe;min-height:6px}
.water-seg.filled{background:#0ea5e9}
.water-seg.warn{background:#f59e0b}
.water-seg.crit{background:#ef4444}
.water-labels{display:flex;justify-content:space-between;font-size:10px;color:#aaa;margin-top:4px}
.water-status{font-size:12px;font-weight:500;margin-top:8px;padding:5px 10px;border-radius:6px;text-align:center;background:#f0f9ff;color:#0369a1;border:0.5px solid #bae6fd}
.water-status.warn{background:#fffbeb;color:#92400e;border-color:#fcd34d}
.water-status.crit{background:#fef2f2;color:#991b1b;border-color:#fecaca}
.water-status.err{background:#f3f4f6;color:#6b7280;border-color:#d1d5db}
</style>
</head>
<body>

<div class="header">
  <div><h1>ESP32 Robot</h1><span class="sub">Fire &amp; Gas Response Bot</span></div>
  <span class="badge" id="wb">Connected</span>
</div>

<div class="mode-row">
  <button class="mode-btn active-manual" id="bm" onclick="setMode('manual')">Manual</button>
  <button class="mode-btn" id="ba" onclick="setMode('auto')">Auto</button>
</div>

<div class="auto-status" id="autoStatus">🔥 Auto mode active — Python is controlling movement &amp; servo</div>

<div class="grid4">
  <div class="metric card"><div class="label">Temp</div><div class="val" id="temp">—<span class="unit">°C</span></div></div>
  <div class="metric card"><div class="label">Humidity</div><div class="val" id="hum">—<span class="unit">%</span></div></div>
  <div class="metric card"><div class="label">Fire 1</div><div class="val fire-ok" id="fire1">—</div></div>
  <div class="metric card"><div class="label">Fire 2</div><div class="val fire-ok" id="fire2">—</div></div>
</div>

<div class="card" style="margin-bottom:12px">
  <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:6px">
    <span class="card-title" style="margin:0">Gas level (MQ-2)</span>
    <span style="font-size:13px;font-weight:500" id="gv">—</span>
  </div>
  <div class="gas-bar-wrap"><div class="gas-bar" id="gb" style="width:0%"></div></div>
  <div style="display:flex;justify-content:space-between;margin-top:4px">
    <span style="font-size:10px;color:#888">0</span>
    <span style="font-size:10px;color:#888">4095</span>
  </div>
</div>

<!-- ── WATER LEVEL CARD ─────────────────────────────────────────────── -->
<div class="water-card">
  <div class="water-header">
    <span class="water-title">💧 Water Tank Level</span>
    <span class="water-pct" id="wpct">—<span class="unit">%</span></span>
  </div>
  <!-- 5 segment bars, filled from left based on level -->
  <div class="water-segments" id="wsegs">
    <div class="water-seg" id="ws0" style="height:20%"></div>
    <div class="water-seg" id="ws1" style="height:40%"></div>
    <div class="water-seg" id="ws2" style="height:60%"></div>
    <div class="water-seg" id="ws3" style="height:80%"></div>
    <div class="water-seg" id="ws4" style="height:100%"></div>
  </div>
  <div class="water-labels">
    <span>Empty</span><span>25%</span><span>50%</span><span>75%</span><span>Full</span>
  </div>
  <div class="water-status err" id="wstatus">Reading sensor…</div>
</div>

<div class="grid2">

  <!-- MOVEMENT -->
  <div class="card">
    <div class="card-title">Movement <span style="font-weight:400;color:#aaa">(W A S D)</span></div>
    <div class="dpad">
      <div></div>
      <button class="btn" id="btn-w"
        onmousedown="startCmd('/forward','btn-w')" onmouseup="stopCmd('btn-w')"
        ontouchstart="startCmd('/forward','btn-w')" ontouchend="stopCmd('btn-w')">W ▲</button>
      <div></div>

      <button class="btn" id="btn-a"
        onmousedown="startCmd('/left','btn-a')" onmouseup="stopCmd('btn-a')"
        ontouchstart="startCmd('/left','btn-a')" ontouchend="stopCmd('btn-a')">A ◀️</button>
      <button class="btn danger" id="btn-stop" onclick="fetch('/stop')">■</button>
      <button class="btn" id="btn-d"
        onmousedown="startCmd('/right','btn-d')" onmouseup="stopCmd('btn-d')"
        ontouchstart="startCmd('/right','btn-d')" ontouchend="stopCmd('btn-d')">D ▶️</button>

      <div></div>
      <button class="btn" id="btn-s"
        onmousedown="startCmd('/backward','btn-s')" onmouseup="stopCmd('btn-s')"
        ontouchstart="startCmd('/backward','btn-s')" ontouchend="stopCmd('btn-s')">S ▼</button>
      <div></div>
    </div>
    <div class="key-hint">Hold key/button to move · Release to stop<br>
      <b>W</b> fwd &nbsp;<b>A</b> left &nbsp;<b>S</b> back &nbsp;<b>D</b> right<br>
      <b>Enter</b> toggles pump
    </div>
  </div>

  <!-- SERVO + PUMP -->
  <div class="card">
    <div class="card-title">Camera Servo <span style="font-weight:400;color:#aaa">(Arrow keys)</span></div>
    <div class="servo-grid">
      <button class="btn servo-btn" id="btn-ArrowLeft"
        onmousedown="startServo('pan','left','btn-ArrowLeft')" onmouseup="stopServo('btn-ArrowLeft')"
        ontouchstart="startServo('pan','left','btn-ArrowLeft')" ontouchend="stopServo('btn-ArrowLeft')">◀️ Pan</button>
      <button class="btn servo-btn" id="btn-ArrowRight"
        onmousedown="startServo('pan','right','btn-ArrowRight')" onmouseup="stopServo('btn-ArrowRight')"
        ontouchstart="startServo('pan','right','btn-ArrowRight')" ontouchend="stopServo('btn-ArrowRight')">Pan ▶️</button>
      <button class="btn servo-btn" id="btn-ArrowUp"
        onmousedown="startServo('tilt','up','btn-ArrowUp')" onmouseup="stopServo('btn-ArrowUp')"
        ontouchstart="startServo('tilt','up','btn-ArrowUp')" ontouchend="stopServo('btn-ArrowUp')">▲ Tilt</button>
      <button class="btn servo-btn" id="btn-ArrowDown"
        onmousedown="startServo('tilt','down','btn-ArrowDown')" onmouseup="stopServo('btn-ArrowDown')"
        ontouchstart="startServo('tilt','down','btn-ArrowDown')" ontouchend="stopServo('btn-ArrowDown')">▼ Tilt</button>
    </div>
    <div class="key-hint">Hold arrow key/button · Release to stop</div>

    <div class="separator"></div>

    <div class="card-title">Water Pump <span style="font-weight:400;color:#aaa">(Enter)</span></div>
    <button class="btn relay-off" id="btn-relay" onclick="toggleRelay()" style="height:40px;width:100%">
      💧 Pump OFF
    </button>
  </div>
</div>

<div style="display:flex;align-items:center;justify-content:space-between;margin-top:8px">
  <span class="sub" id="lu">Sensors not loaded</span>
  <button class="refresh-btn" onclick="loadS()">Refresh</button>
</div>

<script>
// ── Mode ──────────────────────────────────────────────────────────────────
function setMode(m) {
  document.getElementById('bm').className = 'mode-btn' + (m==='manual' ? ' active-manual' : '');
  document.getElementById('ba').className = 'mode-btn' + (m==='auto'   ? ' active-auto'   : '');
  document.getElementById('autoStatus').className = 'auto-status' + (m==='auto' ? ' show' : '');
  fetch(m==='manual' ? '/mode_manual' : '/mode_auto');
}

// ── Relay toggle ─────────────────────────────────────────────────────────
let relayOn = false;
function toggleRelay() {
  relayOn = !relayOn;
  const btn = document.getElementById('btn-relay');
  btn.textContent = relayOn ? '💧 Pump ON' : '💧 Pump OFF';
  btn.className   = relayOn ? 'btn relay-on' : 'btn relay-off';
  fetch('/relay_toggle');
}

// ── Movement (press & release) ───────────────────────────────────────────
let moveInterval = null;

function startCmd(path, btnId) {
  if (document.getElementById('bm').className.indexOf('active-manual') === -1) return;
  document.getElementById(btnId).classList.add('pressed');
  fetch(path);
  clearInterval(moveInterval);
  moveInterval = setInterval(() => fetch(path), 120);
}
function stopCmd(btnId) {
  document.getElementById(btnId).classList.remove('pressed');
  clearInterval(moveInterval);
  moveInterval = null;
  fetch('/stop');
}

// ── Servo (press & release) ──────────────────────────────────────────────
let servoInterval = null;

function startServo(axis, dir, btnId) {
  document.getElementById(btnId).classList.add('pressed');
  fetch('/move?axis=' + axis + '&dir=' + dir);
  clearInterval(servoInterval);
  servoInterval = setInterval(() => fetch('/move?axis=' + axis + '&dir=' + dir), 120);
}
function stopServo(btnId) {
  document.getElementById(btnId).classList.remove('pressed');
  clearInterval(servoInterval);
  servoInterval = null;
}

// ── Keyboard (WASD = move, Arrows = servo, Enter = relay) ────────────────
const keyMoveMap = {
  'w': { path: '/forward',  btn: 'btn-w' },
  'a': { path: '/left',     btn: 'btn-a' },
  's': { path: '/backward', btn: 'btn-s' },
  'd': { path: '/right',    btn: 'btn-d' },
};
const keyServoMap = {
  'ArrowLeft':  { axis: 'pan',  dir: 'left',  btn: 'btn-ArrowLeft'  },
  'ArrowRight': { axis: 'pan',  dir: 'right', btn: 'btn-ArrowRight' },
  'ArrowUp':    { axis: 'tilt', dir: 'up',    btn: 'btn-ArrowUp'    },
  'ArrowDown':  { axis: 'tilt', dir: 'down',  btn: 'btn-ArrowDown'  },
};
const heldKeys = new Set();

document.addEventListener('keydown', e => {
  if (heldKeys.has(e.key)) return;
  heldKeys.add(e.key);

  if (e.key in keyMoveMap) {
    e.preventDefault();
    const m = keyMoveMap[e.key];
    startCmd(m.path, m.btn);
  } else if (e.key in keyServoMap) {
    e.preventDefault();
    const s = keyServoMap[e.key];
    startServo(s.axis, s.dir, s.btn);
  } else if (e.key === 'Enter') {
    e.preventDefault();
    toggleRelay();
  }
});

document.addEventListener('keyup', e => {
  heldKeys.delete(e.key);
  if (e.key in keyMoveMap) {
    stopCmd(keyMoveMap[e.key].btn);
  } else if (e.key in keyServoMap) {
    stopServo(keyServoMap[e.key].btn);
  }
});

// ── Water level display ────────────────────────────────────────────────
// Segments: 5 bars. Each bar height is proportional to its position.
// Color: blue = ok (>40%), amber = warn (20-40%), red = crit (<20%)
function updateWater(pct, level) {
  const N = 5; // must match WATER_LEVELS in firmware
  const pctEl    = document.getElementById('wpct');
  const statusEl = document.getElementById('wstatus');

  if (pct < 0) {
    pctEl.innerHTML = '—<span class="unit">%</span>';
    pctEl.className = 'water-pct';
    statusEl.textContent = '⚠️ Sensor error — check wiring';
    statusEl.className = 'water-status err';
    for (let i = 0; i < N; i++) {
      document.getElementById('ws' + i).className = 'water-seg';
    }
    return;
  }

  // Color class based on fill level
  let colorClass = '';
  let statusText = '';
  let statusClass = 'water-status';
  if (pct <= 20) {
    colorClass  = 'crit';
    statusText  = '🚨 CRITICAL — Tank almost empty!';
    statusClass += ' crit';
  } else if (pct <= 40) {
    colorClass  = 'warn';
    statusText  = '⚠️ LOW — Refill tank soon';
    statusClass += ' warn';
  } else if (pct >= 95) {
    statusText  = '✅ FULL';
  } else {
    statusText  = '✅ Normal';
  }

  pctEl.innerHTML = pct + '<span class="unit">%</span>';
  pctEl.className = 'water-pct' + (colorClass ? ' ' + colorClass : '');
  statusEl.textContent = statusText;
  statusEl.className   = statusClass;

  // Fill segments: level 0–5 means how many bars are "filled"
  // Each bar i is filled if i < level (0-indexed)
  for (let i = 0; i < N; i++) {
    const seg = document.getElementById('ws' + i);
    if (i < level) {
      seg.className = 'water-seg filled' + (colorClass ? ' ' + colorClass : '');
    } else {
      seg.className = 'water-seg'; // unfilled (light blue ghost)
    }
  }
}

// ── Sensor polling ────────────────────────────────────────────────────────
function loadS() {
  fetch('/data').then(r => r.json()).then(d => {
    document.getElementById('temp').innerHTML =
      (isNaN(d.temp) ? '&mdash;' : d.temp.toFixed(1)) + '<span class="unit">&deg;C</span>';
    document.getElementById('hum').innerHTML  =
      (isNaN(d.hum)  ? '&mdash;' : d.hum.toFixed(1))  + '<span class="unit">%</span>';

    var f1 = document.getElementById('fire1');
    var f2 = document.getElementById('fire2');
    f1.textContent = d.fire1 === 1 ? 'Clear' : 'FIRE!';
    f1.className   = 'val ' + (d.fire1 === 1 ? 'fire-ok' : 'fire-warn');
    f2.textContent = d.fire2 === 1 ? 'Clear' : 'FIRE!';
    f2.className   = 'val ' + (d.fire2 === 1 ? 'fire-ok' : 'fire-warn');

    document.getElementById('gv').textContent = d.gas;
    document.getElementById('gb').style.width =
      Math.min(100, (d.gas / 4095) * 100).toFixed(1) + '%';

    // sync relay button with ESP state
    if (d.relay !== relayOn) {
      relayOn = d.relay;
      const btn = document.getElementById('btn-relay');
      btn.textContent = relayOn ? '💧 Pump ON' : '💧 Pump OFF';
      btn.className   = relayOn ? 'btn relay-on' : 'btn relay-off';
    }

    // Water level (new fields from /data)
    if (typeof d.water_pct !== 'undefined') {
      updateWater(d.water_pct, d.water_level);
    }

    document.getElementById('lu').textContent = 'Updated ' + new Date().toLocaleTimeString();
  }).catch(() => {
    document.getElementById('lu').textContent = 'Sensor read failed';
    document.getElementById('wb').className = 'badge off';
  });
}
loadS();
setInterval(loadS, 3000);
</script>
</body>
</html>
)rawliteral";
}

// ================= SENSOR API =================
void handleData() {
  fire1Val = digitalRead(FIRE1);
  fire2Val = digitalRead(FIRE2);
  gasValue = analogRead(MQ2);
  temp     = dht.readTemperature();
  hum      = dht.readHumidity();

  // Read water level
  int waterPct   = getWaterPercent();
  int waterLevel = getWaterLevel();

  String json = "{";
  json += "\"fire1\":"       + String(fire1Val)             + ",";
  json += "\"fire2\":"       + String(fire2Val)             + ",";
  json += "\"temp\":"        + String(temp)                 + ",";
  json += "\"hum\":"         + String(hum)                  + ",";
  json += "\"gas\":"         + String(gasValue)             + ",";
  json += "\"relay\":"       + String(relayState ? "true" : "false") + ",";
  json += "\"water_pct\":"   + String(waterPct)             + ",";
  json += "\"water_level\":" + String(waterLevel);
  json += "}";

  server.send(200, "application/json", json);
}

// ================= SERVO HANDLER =================
void handleMove() {
  String axis = server.arg("axis");
  String dir  = server.arg("dir");
  int step    = server.hasArg("step") ? constrain(server.arg("step").toInt(), 5, 80) : 20;
  moveServo(axis, dir, step);
  server.send(200, "text/plain", "OK");
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);

  WiFi.begin(ssid, password);
  Serial.print("Connecting");
  while (WiFi.status() != WL_CONNECTED) { delay(500); Serial.print("."); }
  Serial.println("\nConnected!");
  Serial.print("ESP32 IP: ");
  Serial.println(WiFi.localIP());

  // Servo
  panServo.attach(PAN_PIN);
  tiltServo.attach(TILT_PIN);
  panServo.writeMicroseconds(panAngle);
  tiltServo.writeMicroseconds(tiltAngle);

  // Motors
  pinMode(REN, OUTPUT); digitalWrite(REN, HIGH);
  pinMode(LEN, OUTPUT); digitalWrite(LEN, HIGH);
  ledcAttach(L_RPWM, PWM_FREQ, PWM_RES);
  ledcAttach(L_LPWM, PWM_FREQ, PWM_RES);
  ledcAttach(R_RPWM, PWM_FREQ, PWM_RES);
  ledcAttach(R_LPWM, PWM_FREQ, PWM_RES);
  stopMotors();

  // Relay
  pinMode(RELAY_PIN, OUTPUT);
  relayOFF();

  // Sensors
  pinMode(FIRE1, INPUT);
  pinMode(FIRE2, INPUT);
  pinMode(MQ2,   INPUT);
  dht.begin();

  // Ultrasonic
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);

  // ── Routes ────────────────────────────────────────────────────────────────

  server.on("/", []() { server.send(200, "text/html", webpage()); });

  // Manual drive — only in manual mode
  server.on("/forward",  []() { if (!autoMode) forward(SPEED);  server.send(200, ""); });
  server.on("/backward", []() { if (!autoMode) backward(SPEED); server.send(200, ""); });
  server.on("/left",     []() { if (!autoMode) leftTurn();      server.send(200, ""); });
  server.on("/right",    []() { if (!autoMode) rightTurn();     server.send(200, ""); });
  server.on("/stop",     []() { if (!autoMode) stopMotors();    server.send(200, ""); });

  // Relay toggle (Enter key / button / auto pump)
  server.on("/relay_toggle", []() { relayToggle(); server.send(200, ""); });
  server.on("/relay_on",     []() { relayON();     server.send(200, ""); });
  server.on("/relay_off",    []() { relayOFF();    server.send(200, ""); });

  // Servo — always available
  server.on("/move", handleMove);

  // Mode switch
  server.on("/mode_manual", []() {
    autoMode = false;
    stopMotors();
    autoMoveCmd = "stop";
    server.send(200, "text/plain", "MANUAL");
  });
  server.on("/mode_auto", []() {
    autoMode = true;
    stopMotors();
    server.send(200, "text/plain", "AUTO");
  });

  // Autonomous drive command from Python
  server.on("/auto_cmd", []() {
    if (!autoMode) { server.send(200, "text/plain", "IGNORED"); return; }

    String c = server.arg("cmd");
    autoMoveCmd      = c;
    lastAutoCmdTime  = millis();

    if      (c == "forward")  forward(SPEED);
    else if (c == "left")     leftTurn();
    else if (c == "right")    rightTurn();
    else if (c == "stop")     stopMotors();
    else if (c == "pump_on")  relayON();
    else if (c == "pump_off") relayOFF();

    server.send(200, "text/plain", "OK");
  });

  server.on("/data", handleData);

  server.begin();
  Serial.println("HTTP server started");
}

// ================= LOOP =================
void loop() {
  server.handleClient();

  // Safety: if in auto mode and Python stops sending commands, halt the robot
  if (autoMode && autoMoveCmd != "stop") {
    if (millis() - lastAutoCmdTime > AUTO_CMD_TIMEOUT) {
      stopMotors();
      autoMoveCmd = "stop";
      Serial.println("[AUTO] Command timeout — motors stopped");
    }
  }
}