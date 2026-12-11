#include <WiFi.h>
#include <WebServer.h>
#include <ESP32Servo.h>
#include <DHT.h>

// ================= WIFI =================
const char* ssid     = "YOUR_WIFI_SSID";
const char* password = "YOUR_WIFI_PASSWORD";

WebServer server(80);

// ================= SERVO =================
#define PAN_PIN  18
#define TILT_PIN 19

Servo panServo;
Servo tiltServo;

int panAngle  = 90;   // Start centered
int tiltAngle = 90;   // Start centered

#define SERVO_STEP 10   // Degrees per button press

#define PAN_MIN   0
#define PAN_MAX   180
#define TILT_MIN  30
#define TILT_MAX  150

// ================= MOTOR =================
#define REN     12
#define LEN     13
#define L_RPWM  25
#define L_LPWM  26
#define R_RPWM  27
#define R_LPWM  14

#define PWM_FREQ 20000
#define PWM_RES  8
#define SPEED    170
#define TURN_SPD 170

// ================= RELAY =================
#define RELAY_PIN 23

// ================= SENSORS =================
#define FLAME_PIN_1  32
#define FLAME_PIN_2  35
#define MQ2_PIN      15
#define TRIG_PIN     5
#define ECHO_PIN     17

#define DHTPIN   4
#define DHTTYPE  DHT22

#define TANK_HEIGHT_CM 23.0f

DHT dht(DHTPIN, DHTTYPE);

// ================= SENSOR VARIABLES =================
float g_temperature = 0;
float g_humidity    = 0;
bool  g_flame1      = false;
bool  g_flame2      = false;
int   g_gasValue    = 0;
float g_waterLevel  = 0;
float g_distanceCm  = 0;

// ================= ULTRASONIC =================
float measureDistance() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  long duration = pulseIn(ECHO_PIN, HIGH, 30000);
  if (duration == 0) return -1;
  return duration * 0.034 / 2;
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
void relayON()  { digitalWrite(RELAY_PIN, HIGH); }
void relayOFF() { digitalWrite(RELAY_PIN, LOW);  }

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
body{background:#0f1117;color:#e8eaf0;font-family:system-ui,sans-serif;display:flex;flex-direction:column;align-items:center;padding:16px;gap:14px;min-height:100vh}
.card{background:#1a1d27;border:1px solid #2a2d3a;border-radius:14px;padding:14px 16px;width:100%;max-width:440px}
.card-title{font-size:11px;font-weight:600;color:#666;letter-spacing:.1em;text-transform:uppercase;margin-bottom:12px}
.header{display:flex;align-items:center;gap:10px}
.dot{width:8px;height:8px;border-radius:50%;background:#22c55e}
.htitle{font-size:17px;font-weight:600}
.ip{font-size:12px;color:#666;margin-left:auto}
.dpad{display:grid;grid-template-columns:repeat(3,1fr);gap:6px;width:164px;margin:0 auto}
.db{background:#252836;border:1px solid #2e3145;border-radius:10px;height:48px;display:flex;align-items:center;justify-content:center;cursor:pointer;font-size:20px;user-select:none;-webkit-user-select:none;transition:background .1s,border-color .1s}
.db:active,.db.on{background:#1e3a5f;border-color:#2e6fbe}
.dc{background:#181a24;border-color:#1e2030;cursor:default;font-size:13px;color:#444}
.hint{font-size:11px;color:#555;text-align:center;margin-top:8px}
.relay-row{display:flex;gap:10px}
.rb{flex:1;height:46px;border-radius:10px;border:1px solid #2e3145;background:#252836;cursor:pointer;font-size:13px;font-weight:600;display:flex;align-items:center;justify-content:center;gap:7px;transition:background .12s,border-color .12s}
.ron{border-color:#1a5c3a;color:#4ade80}
.ron.lit{background:#0f3824}
.roff{border-color:#5c1a1a;color:#f87171}
.roff.lit{background:#3b0e0e}

/* Servo angle display */
.servo-angles{display:flex;gap:8px;margin-top:10px}
.angle-box{flex:1;background:#13151e;border-radius:10px;padding:8px 12px;text-align:center}
.angle-label{font-size:11px;color:#666;margin-bottom:4px}
.angle-val{font-size:20px;font-weight:700;color:#38bdf8}
.angle-unit{font-size:11px;color:#666}

/* Sensor grid */
.sensors{display:grid;grid-template-columns:1fr 1fr;gap:8px}
.metric{background:#13151e;border-radius:10px;padding:10px 12px}
.mlabel{font-size:11px;color:#666;margin-bottom:4px}
.mval{font-size:22px;font-weight:600}
.munit{font-size:12px;color:#666;font-weight:400;margin-left:2px}
.fire-ok{color:#4ade80}
.fire-bad{color:#f87171}

/* Water tank */
.tank-outer{background:#13151e;border-radius:10px;padding:12px 14px}
.tank-label-row{display:flex;justify-content:space-between;align-items:baseline;margin-bottom:10px}
.tank-title{font-size:11px;color:#666;font-weight:600;letter-spacing:.08em;text-transform:uppercase}
.tank-pct{font-size:20px;font-weight:700;color:#38bdf8}
.tank-bar-bg{background:#0d1117;border-radius:8px;height:18px;overflow:hidden;border:1px solid #1e2332}
.tank-bar-fill{height:100%;border-radius:8px;transition:width .6s ease;background:linear-gradient(90deg,#1d4ed8,#38bdf8)}
.tank-bar-fill.warn{background:linear-gradient(90deg,#b45309,#fbbf24)}
.tank-bar-fill.crit{background:linear-gradient(90deg,#991b1b,#f87171)}
.tank-meta{display:flex;justify-content:space-between;margin-top:6px;font-size:11px;color:#555}
</style>
</head>
<body>

<div class="card">
  <div class="header">
    <div class="dot"></div>
    <span class="htitle">ESP32 Smart Robot</span>
    <span class="ip">192.168.4.1</span>
  </div>
</div>

<div class="card">
  <div class="card-title">Movement &mdash; W A S D</div>
  <div class="dpad">
    <div></div>
    <div class="db" id="bf">&#9650;</div>
    <div></div>
    <div class="db" id="bl">&#9664;</div>
    <div class="db dc">&#9632;</div>
    <div class="db" id="br">&#9654;</div>
    <div></div>
    <div class="db" id="bb">&#9660;</div>
    <div></div>
  </div>
  <div class="hint">Hold W A S D &nbsp;|&nbsp; tap or hold buttons</div>
</div>

<div class="card">
  <div class="card-title">Camera Pan / Tilt &mdash; Arrow Keys</div>
  <div class="dpad">
    <div></div>
    <div class="db" id="stu">&#9650;</div>
    <div></div>
    <div class="db" id="spl">&#9664;</div>
    <div class="db dc" id="scenter" style="cursor:pointer;color:#aaa;font-size:12px;" title="Center">CTR</div>
    <div class="db" id="spr">&#9654;</div>
    <div></div>
    <div class="db" id="std">&#9660;</div>
    <div></div>
  </div>
  <div class="hint">Tap to step &nbsp;|&nbsp; Each press = 10&deg;</div>
  <div class="servo-angles">
    <div class="angle-box">
      <div class="angle-label">Pan</div>
      <div class="angle-val" id="pan-deg">90<span class="angle-unit">&deg;</span></div>
    </div>
    <div class="angle-box">
      <div class="angle-label">Tilt</div>
      <div class="angle-val" id="tilt-deg">90<span class="angle-unit">&deg;</span></div>
    </div>
  </div>
</div>

<div class="card">
  <div class="card-title">Water Pump</div>
  <div class="relay-row">
    <div class="rb ron" id="ron">&#9679; Pump ON</div>
    <div class="rb roff lit" id="roff">&#9632; Pump OFF</div>
  </div>
</div>

<div class="card">
  <div class="card-title">Sensors &mdash; Live</div>
  <div class="sensors">
    <div class="metric">
      <div class="mlabel">Temperature</div>
      <div class="mval" id="st">--<span class="munit">°C</span></div>
    </div>
    <div class="metric">
      <div class="mlabel">Humidity</div>
      <div class="mval" id="sh">--<span class="munit">%</span></div>
    </div>
    <div class="metric">
      <div class="mlabel">Gas (MQ2)</div>
      <div class="mval" id="sg">--</div>
    </div>
    <div class="metric">
      <div class="mlabel">Fire Sensors</div>
      <div class="mval fire-ok" id="sf">OK</div>
    </div>
  </div>
</div>

<div class="card">
  <div class="card-title">Water Tank Level</div>
  <div class="tank-outer">
    <div class="tank-label-row">
      <span class="tank-title">Tank Capacity</span>
      <span class="tank-pct" id="tank-pct">--%</span>
    </div>
    <div class="tank-bar-bg">
      <div class="tank-bar-fill" id="tank-bar" style="width:0%"></div>
    </div>
    <div class="tank-meta">
      <span id="tank-cm">-- cm filled</span>
      <span id="tank-dist">-- cm to sensor</span>
    </div>
  </div>
</div>

<script>
const TANK_HEIGHT = 23.0;

function cmd(p){ fetch(p).catch(()=>{}); }

// ---- Motor buttons (hold = keep moving) ----
const moveMap = {bf:'forward', bl:'left', br:'right', bb:'backward'};
Object.entries(moveMap).forEach(([id, path]) => {
  const el = document.getElementById(id);
  const start = e => { e.preventDefault(); el.classList.add('on'); cmd('/'+path); };
  const stop  = e => { e.preventDefault(); el.classList.remove('on'); cmd('/stop'); };
  el.addEventListener('mousedown',  start);
  el.addEventListener('touchstart', start, {passive:false});
  el.addEventListener('mouseup',    stop);
  el.addEventListener('mouseleave', stop);
  el.addEventListener('touchend',   stop);
});

// ---- Servo buttons (tap = step to new angle) ----
// MG90S is positional — one tap moves it one step, it holds there
let panDeg  = 90;
let tiltDeg = 90;

function updateAngleDisplay() {
  document.getElementById('pan-deg').innerHTML  = panDeg  + '<span class="angle-unit">°</span>';
  document.getElementById('tilt-deg').innerHTML = tiltDeg + '<span class="angle-unit">°</span>';
}

function servoTap(axis, dir) {
  if (axis === 'pan') {
    if (dir === 'left')  panDeg  = Math.max(0,   panDeg  - 10);
    if (dir === 'right') panDeg  = Math.min(180,  panDeg  + 10);
    cmd('/move?axis=pan&dir='+dir);
  }
  if (axis === 'tilt') {
    if (dir === 'up')   tiltDeg = Math.max(30,  tiltDeg - 10);
    if (dir === 'down') tiltDeg = Math.min(150, tiltDeg + 10);
    cmd('/move?axis=tilt&dir='+dir);
  }
  updateAngleDisplay();
}

document.getElementById('spl').addEventListener('click', () => servoTap('pan',  'left'));
document.getElementById('spr').addEventListener('click', () => servoTap('pan',  'right'));
document.getElementById('stu').addEventListener('click', () => servoTap('tilt', 'up'));
document.getElementById('std').addEventListener('click', () => servoTap('tilt', 'down'));

// Center button
document.getElementById('scenter').addEventListener('click', () => {
  panDeg = 90; tiltDeg = 90;
  cmd('/center_servo');
  updateAngleDisplay();
});

// ---- Relay ----
document.getElementById('ron').addEventListener('click', () => {
  document.getElementById('ron').classList.add('lit');
  document.getElementById('roff').classList.remove('lit');
  cmd('/relay_on');
});
document.getElementById('roff').addEventListener('click', () => {
  document.getElementById('roff').classList.add('lit');
  document.getElementById('ron').classList.remove('lit');
  cmd('/relay_off');
});

// ---- Keyboard ----
const keyDown = {};
document.addEventListener('keydown', e => {
  if (keyDown[e.key]) return;
  keyDown[e.key] = true;
  if (e.key==='w'||e.key==='W') { document.getElementById('bf').classList.add('on'); cmd('/forward'); }
  if (e.key==='s'||e.key==='S') { document.getElementById('bb').classList.add('on'); cmd('/backward'); }
  if (e.key==='a'||e.key==='A') { document.getElementById('bl').classList.add('on'); cmd('/left'); }
  if (e.key==='d'||e.key==='D') { document.getElementById('br').classList.add('on'); cmd('/right'); }
  if (e.key==='ArrowUp')    { e.preventDefault(); servoTap('tilt','up'); }
  if (e.key==='ArrowDown')  { e.preventDefault(); servoTap('tilt','down'); }
  if (e.key==='ArrowLeft')  { e.preventDefault(); servoTap('pan','left'); }
  if (e.key==='ArrowRight') { e.preventDefault(); servoTap('pan','right'); }
});
document.addEventListener('keyup', e => {
  delete keyDown[e.key];
  if (['w','W','s','S','a','A','d','D'].includes(e.key)) {
    ['bf','bb','bl','br'].forEach(id => document.getElementById(id).classList.remove('on'));
    cmd('/stop');
  }
});

// ---- Sensor polling ----
function update() {
  fetch('/data')
  .then(r => r.json())
  .then(d => {
    document.getElementById('st').innerHTML = d.temp + '<span class="munit">°C</span>';
    document.getElementById('sh').innerHTML = d.hum  + '<span class="munit">%</span>';
    document.getElementById('sg').textContent = d.gas;

    const f = document.getElementById('sf');
    if (d.flame1 || d.flame2) { f.textContent='ALERT'; f.className='mval fire-bad'; }
    else                       { f.textContent='OK';    f.className='mval fire-ok';  }

    const pct = Math.min(100, Math.max(0, (d.waterLevel / TANK_HEIGHT) * 100));
    const bar  = document.getElementById('tank-bar');
    bar.style.width = pct.toFixed(1) + '%';
    bar.className   = 'tank-bar-fill' + (pct < 20 ? ' crit' : pct < 40 ? ' warn' : '');
    document.getElementById('tank-pct').textContent  = pct.toFixed(0) + '%';
    document.getElementById('tank-cm').textContent   = d.waterLevel.toFixed(1) + ' cm filled';
    document.getElementById('tank-dist').textContent = d.distance.toFixed(1) + ' cm to sensor';
  }).catch(() => {});
}
setInterval(update, 1000);
update();
updateAngleDisplay();
</script>
</body>
</html>
)rawliteral";
}

// ================= SENSOR API =================
void handleData() {
  String json = "{";
  json += "\"flame1\":"    + String(g_flame1 ? "true" : "false") + ",";
  json += "\"flame2\":"    + String(g_flame2 ? "true" : "false") + ",";
  json += "\"temp\":"      + String(g_temperature, 1) + ",";
  json += "\"hum\":"       + String(g_humidity, 1) + ",";
  json += "\"gas\":"       + String(g_gasValue) + ",";
  json += "\"waterLevel\":" + String(g_waterLevel, 1) + ",";
  json += "\"distance\":"  + String(g_distanceCm, 1);
  json += "}";
  server.send(200, "application/json", json);
}

// ================= SERVO HANDLERS =================
// MG90S is a positional servo — we track angle in globals
// and call servo.write(angle) each time the user taps a direction.

void handleMove() {
  String axis = server.arg("axis");
  String dir  = server.arg("dir");

  if (axis == "pan") {
    if (dir == "left")  panAngle = constrain(panAngle - SERVO_STEP, PAN_MIN,  PAN_MAX);
    if (dir == "right") panAngle = constrain(panAngle + SERVO_STEP, PAN_MIN,  PAN_MAX);
    panServo.write(panAngle);
  }
  if (axis == "tilt") {
    if (dir == "up")   tiltAngle = constrain(tiltAngle - SERVO_STEP, TILT_MIN, TILT_MAX);
    if (dir == "down") tiltAngle = constrain(tiltAngle + SERVO_STEP, TILT_MIN, TILT_MAX);
    tiltServo.write(tiltAngle);
  }
  server.send(200, "text/plain", "OK");
}

void handleCenterServo() {
  panAngle  = 90;
  tiltAngle = 90;
  panServo.write(panAngle);
  tiltServo.write(tiltAngle);
  server.send(200, "text/plain", "OK");
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);

  // ---- Servo (MG90S positional) ----
  panServo.attach(PAN_PIN);
  tiltServo.attach(TILT_PIN);
  panServo.write(panAngle);    // Center on boot
  tiltServo.write(tiltAngle);  // Center on boot

  // ---- Motor ----
  pinMode(REN, OUTPUT); digitalWrite(REN, HIGH);
  pinMode(LEN, OUTPUT); digitalWrite(LEN, HIGH);

  ledcAttach(L_RPWM, PWM_FREQ, PWM_RES);
  ledcAttach(L_LPWM, PWM_FREQ, PWM_RES);
  ledcAttach(R_RPWM, PWM_FREQ, PWM_RES);
  ledcAttach(R_LPWM, PWM_FREQ, PWM_RES);
  stopMotors();

  // ---- Relay ----
  pinMode(RELAY_PIN, OUTPUT);
  relayOFF();

  // ---- Sensors ----
  pinMode(FLAME_PIN_1, INPUT);
  pinMode(FLAME_PIN_2, INPUT);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  dht.begin();

  // ---- WiFi AP ----
  WiFi.softAP(ssid, password);
  Serial.print("AP IP: ");
  Serial.println(WiFi.softAPIP());

  // ---- Routes ----
  server.on("/",          []() { server.send(200, "text/html", webpage()); });

  server.on("/forward",   []() { forward(SPEED);  server.send(200, "text/plain", ""); });
  server.on("/backward",  []() { backward(SPEED); server.send(200, "text/plain", ""); });
  server.on("/left",      []() { leftTurn();      server.send(200, "text/plain", ""); });
  server.on("/right",     []() { rightTurn();     server.send(200, "text/plain", ""); });
  server.on("/stop",      []() { stopMotors();    server.send(200, "text/plain", ""); });

  server.on("/relay_on",  []() { relayON();  server.send(200, "text/plain", ""); });
  server.on("/relay_off", []() { relayOFF(); server.send(200, "text/plain", ""); });

  server.on("/move",         handleMove);
  server.on("/center_servo", handleCenterServo);

  server.on("/data", handleData);

  server.begin();
  Serial.println("HTTP server started");
}

// ================= LOOP =================
void loop() {
  server.handleClient();

  static unsigned long last = 0;
  if (millis() - last > 2000) {
    last = millis();

    g_humidity    = dht.readHumidity();
    g_temperature = dht.readTemperature();

    g_flame1   = digitalRead(FLAME_PIN_1) == LOW;
    g_flame2   = digitalRead(FLAME_PIN_2) == LOW;
    g_gasValue = analogRead(MQ2_PIN);

    float dist = measureDistance();
    if (dist > 0) {
      g_distanceCm = dist;
      g_waterLevel = constrain(TANK_HEIGHT_CM - dist, 0, TANK_HEIGHT_CM);
    }
  }
}
