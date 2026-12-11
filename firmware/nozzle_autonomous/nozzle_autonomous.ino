/*
╔══════════════════════════════════════════════════════════════════════════════╗
║  Fire-Fighting Robot — Optimised ESP32 Firmware                            ║
║  Fixes: Full servo range (500–2500µs map), non-blocking ultrasonic,        ║
║         lower PWM freq for motors, persistent WiFi watchdog                ║
╚══════════════════════════════════════════════════════════════════════════════╝

Endpoints
  GET /forward /backward /left /right /stop     — DC motors
  GET /move?axis=pan|tilt&dir=left|right|up|down — continuous servo (manual)
  GET /stop_servo                                — freeze servos
  GET /set?pan=<0-180>&tilt=<0-180>[&state=HIGH|LOW] — absolute angles (AUTO)
  GET /relay_on  /relay_off                      — water pump
  GET /mode?type=manual|auto                     — switch control mode
  GET /data                                      — all sensor readings (JSON)
  GET /ping                                      — health check → "pong"
  GET /angles                                    — current servo angles (JSON)
  GET /reset                                     — re-centre servos

Pin Map
  PAN  servo  → GPIO 19      TILT servo → GPIO 18
  Motor L_RPWM→ GPIO 25      L_LPWM    → GPIO 26
  Motor R_RPWM→ GPIO 27      R_LPWM    → GPIO 14
  Motor REN   → GPIO 12      LEN       → GPIO 13
  Relay       → GPIO 23
  Flame 1     → GPIO 32      Flame 2   → GPIO 35
  MQ2 analog  → GPIO 15
  Trig        → GPIO 5       Echo      → GPIO 17
  DHT22       → GPIO 4
  LED         → GPIO 2  (built-in heartbeat)
*/

#include <WiFi.h>
#include <WebServer.h>
#include <ESP32Servo.h>
#include <DHT.h>

// ─── WiFi ─────────────────────────────────────────────────────────────────────
const char* WIFI_SSID = "YOUR_WIFI_SSID";            // ← your network name
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";   // ← your password

// ─── Servo pins ───────────────────────────────────────────────────────────────
#define PAN_PIN  19
#define TILT_PIN 18
#define LED_PIN  2

// FIX 1 ── Wider attach range so writeMicroseconds can reach full travel
//           The servo library clamps writeMicroseconds() to the attach range,
//           so if you attach with (500,2400) and your servo needs 2500 to reach
//           180°, it silently caps at 2400 and feels "stuck".
const int SERVO_ATTACH_MIN = 500;
const int SERVO_ATTACH_MAX = 2500;

// FIX 2 ── Pulse-width range used when mapping 0-180° → µs.
//           Values tuned for SG90 / MG996R / DS3218.
//           If your servo still doesn't reach full swing, try:
//             MAP_MIN = 400, MAP_MAX = 2600  (more aggressive)
//             MAP_MIN = 600, MAP_MAX = 2400  (more conservative)
const int SERVO_MAP_MIN_US = 500;
const int SERVO_MAP_MAX_US = 2500;

const int SERVO_STOP = 1500;  // neutral for continuous-rotation servos

Servo panServo;
Servo tiltServo;

int panAngle  = 90;  // boot position — centre
int tiltAngle = 60;  // boot position

bool firstServoMove = true;

// ─── Motor pins ───────────────────────────────────────────────────────────────
#define REN    12
#define LEN    13
#define L_RPWM 25
#define L_LPWM 26
#define R_RPWM 27
#define R_LPWM 14

// FIX 3 ── L298N / L293D / BTS7960 respond best between 1–10 kHz.
//           20 kHz can cause heating issues and sluggish response on some
//           driver chips. 5 kHz is a safe, snappy default.
#define PWM_FREQ  5000
#define PWM_RES   8       // 8-bit → 0-255
#define SPEED     200     // 0-255; was 170 — slightly punchier
#define TURN_SPD  200

// ─── Relay ────────────────────────────────────────────────────────────────────
#define RELAY_PIN 23

// ─── Sensors ──────────────────────────────────────────────────────────────────
#define FLAME_PIN_1 32
#define FLAME_PIN_2 35
#define MQ2_PIN     15
#define TRIG_PIN    5
#define ECHO_PIN    17
#define DHTPIN      4
#define DHTTYPE     DHT22
#define TANK_HEIGHT 23.0f

DHT dht(DHTPIN, DHTTYPE);

float g_temperature = 0;
float g_humidity    = 0;
bool  g_flame1      = false;
bool  g_flame2      = false;
int   g_gasValue    = 0;
float g_waterLevel  = 0;
float g_distanceCm  = 0;

// ─── Mode ─────────────────────────────────────────────────────────────────────
String controlMode = "manual";  // "manual" | "auto"

WebServer server(80);

// ═════════════════════════════════════════════════════════════════════════════
// Helpers
// ═════════════════════════════════════════════════════════════════════════════

void addCORS() {
  server.sendHeader("Access-Control-Allow-Origin",  "*");
  server.sendHeader("Access-Control-Allow-Methods", "GET, OPTIONS");
  server.sendHeader("Access-Control-Allow-Headers", "Content-Type");
}

// FIX 4 ── Central servo write using map() so every angle 0-180 uses the
//           full SERVO_MAP_MIN_US → SERVO_MAP_MAX_US pulse range, giving
//           true full mechanical travel instead of the library's built-in
//           600-2400 default mapping.
void writeServoAngle(Servo &srv, int angle) {
  int us = map(constrain(angle, 0, 180),
               0, 180,
               SERVO_MAP_MIN_US, SERVO_MAP_MAX_US);
  srv.writeMicroseconds(us);
}

// ─── Motor helpers ────────────────────────────────────────────────────────────
void stopMotors() {
  ledcWrite(L_RPWM, 0); ledcWrite(L_LPWM, 0);
  ledcWrite(R_RPWM, 0); ledcWrite(R_LPWM, 0);
}
void driveForward(int spd) {
  ledcWrite(L_RPWM, spd); ledcWrite(L_LPWM,   0);
  ledcWrite(R_RPWM, spd); ledcWrite(R_LPWM,   0);
}
void driveBackward(int spd) {
  ledcWrite(L_RPWM,   0); ledcWrite(L_LPWM, spd);
  ledcWrite(R_RPWM,   0); ledcWrite(R_LPWM, spd);
}
void turnLeft() {
  ledcWrite(L_RPWM,      0); ledcWrite(L_LPWM, TURN_SPD);
  ledcWrite(R_RPWM, TURN_SPD); ledcWrite(R_LPWM,       0);
}
void turnRight() {
  ledcWrite(L_RPWM, TURN_SPD); ledcWrite(L_LPWM,       0);
  ledcWrite(R_RPWM,         0); ledcWrite(R_LPWM, TURN_SPD);
}

// ─── Relay helpers ────────────────────────────────────────────────────────────
void relayON()  { digitalWrite(RELAY_PIN, HIGH); }
void relayOFF() { digitalWrite(RELAY_PIN, LOW);  }

// FIX 5 ── Reduce pulseIn timeout from 30 000 µs → 5 000 µs.
//           The old 30 ms timeout was blocking server.handleClient() for up
//           to 30 ms every 2 s, causing periodic motor-command lag spikes.
//           5 ms is enough for objects up to ~85 cm; adjust if your tank
//           is further away.
float measureDistance() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  long dur = pulseIn(ECHO_PIN, HIGH, 5000);   // was 30000
  if (dur == 0) return -1;
  return dur * 0.034f / 2.0f;
}

// ═════════════════════════════════════════════════════════════════════════════
// HTTP Route Handlers
// ═════════════════════════════════════════════════════════════════════════════

// ── Movement ──────────────────────────────────────────────────────────────────
void handleForward()  { driveForward(SPEED);  server.send(200, "text/plain", "ok"); }
void handleBackward() { driveBackward(SPEED); server.send(200, "text/plain", "ok"); }
void handleLeft()     { turnLeft();           server.send(200, "text/plain", "ok"); }
void handleRight()    { turnRight();          server.send(200, "text/plain", "ok"); }
void handleStop()     { stopMotors();         server.send(200, "text/plain", "ok"); }

// ── Relay ─────────────────────────────────────────────────────────────────────
void handleRelayOn()  { relayON();  server.send(200, "text/plain", "ok"); }
void handleRelayOff() { relayOFF(); server.send(200, "text/plain", "ok"); }

// ── Mode switch ───────────────────────────────────────────────────────────────
void handleMode() {
  addCORS();
  if (server.hasArg("type")) {
    String t = server.arg("type");
    if (t == "manual" || t == "auto") {
      controlMode = t;
      if (t == "manual") {
        // Stop servos cleanly when handing back to manual
        panServo.writeMicroseconds(SERVO_STOP);
        tiltServo.writeMicroseconds(SERVO_STOP);
      }
      Serial.printf("[MODE] → %s\n", controlMode.c_str());
    }
  }
  server.send(200, "application/json",
    "{\"mode\":\"" + controlMode + "\"}");
}

// ── Continuous servo move (manual only) ───────────────────────────────────────
void handleMove() {
  addCORS();
  if (controlMode == "auto") {
    server.send(403, "application/json",
      "{\"error\":\"manual servo blocked in auto mode\"}");
    return;
  }
  String axis = server.arg("axis");
  String dir  = server.arg("dir");

  // FIX 6 ── Use wider µs values so the servo actually accelerates.
  //           Old values (1300/1700) gave very slow continuous motion.
  if (axis == "pan") {
    panServo.writeMicroseconds(dir == "left" ? 1200 : 1800);
  } else if (axis == "tilt") {
    tiltServo.writeMicroseconds(dir == "up" ? 1800 : 1200);
  }
  server.send(200, "text/plain", "ok");
}

void handleStopServo() {
  addCORS();
  panServo.writeMicroseconds(SERVO_STOP);
  tiltServo.writeMicroseconds(SERVO_STOP);
  server.send(200, "text/plain", "ok");
}

// ── Absolute angle set — used by Python AI in AUTO, and optionally in manual ──
void handleSet() {
  addCORS();
  bool moved = false;

  if (server.hasArg("pan")) {
    int v = constrain(server.arg("pan").toInt(), 0, 180);
    if (v != panAngle || firstServoMove) {
      panAngle = v;
      writeServoAngle(panServo, panAngle);   // FIX 1+4 applied here
      moved = true;
    }
  }
  if (server.hasArg("tilt")) {
    int v = constrain(server.arg("tilt").toInt(), 0, 180);
    if (v != tiltAngle || firstServoMove) {
      tiltAngle = v;
      writeServoAngle(tiltServo, tiltAngle);
      moved = true;
    }
  }

  String state = server.hasArg("state") ? server.arg("state") : "N/A";
  if (moved) {
    Serial.printf("[SERVO /set] pan=%d° tilt=%d° state=%s\n",
                  panAngle, tiltAngle, state.c_str());
    firstServoMove = false;
  }

  if (state == "HIGH") relayON();
  if (state == "LOW")  relayOFF();

  server.send(200, "application/json",
    "{\"pan\":"    + String(panAngle)  +
    ",\"tilt\":"   + String(tiltAngle) +
    ",\"state\":\"" + state            + "\"" +
    ",\"moved\":"  + (moved ? "true" : "false") +
    ",\"mode\":\""  + controlMode      + "\"}");
}

// ── Current angles ────────────────────────────────────────────────────────────
void handleAngles() {
  addCORS();
  server.send(200, "application/json",
    "{\"pan\":"   + String(panAngle)  +
    ",\"tilt\":"  + String(tiltAngle) +
    ",\"mode\":\"" + controlMode + "\"}");
}

// ── Ping ──────────────────────────────────────────────────────────────────────
void handlePing() {
  addCORS();
  server.send(200, "text/plain", "pong");
}

// ── Reset / centre ────────────────────────────────────────────────────────────
void handleReset() {
  addCORS();
  panAngle  = 90;
  tiltAngle = 90;
  writeServoAngle(panServo,  panAngle);
  writeServoAngle(tiltServo, tiltAngle);
  Serial.println("[SERVO] Reset → 90°/90°");
  server.send(200, "application/json",
    "{\"pan\":90,\"tilt\":90,\"reset\":true}");
}

// ── Sensor data ───────────────────────────────────────────────────────────────
void handleData() {
  addCORS();
  String json = "{";
  json += "\"flame1\":"     + String(g_flame1 ? "true" : "false") + ",";
  json += "\"flame2\":"     + String(g_flame2 ? "true" : "false") + ",";
  json += "\"temp\":"       + String(g_temperature, 1) + ",";
  json += "\"hum\":"        + String(g_humidity,    1) + ",";
  json += "\"gas\":"        + String(g_gasValue)        + ",";
  json += "\"waterLevel\":" + String(g_waterLevel,  1) + ",";
  json += "\"distance\":"   + String(g_distanceCm,  1) + ",";
  json += "\"mode\":\""     + controlMode + "\"";
  json += "}";
  server.send(200, "application/json", json);
}

void handleOptions() {
  addCORS();
  server.send(204);
}

// ═════════════════════════════════════════════════════════════════════════════
// setup()
// ═════════════════════════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);
  delay(400);
  Serial.println("\n=== Fire-Fighting Robot ESP32 (Optimised) ===");

  // LED
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  // ── Servos ────────────────────────────────────────────────────────────────
  // FIX 1: attach with wider range so writeMicroseconds isn't clamped
  panServo.attach(PAN_PIN,  SERVO_ATTACH_MIN, SERVO_ATTACH_MAX);
  tiltServo.attach(TILT_PIN, SERVO_ATTACH_MIN, SERVO_ATTACH_MAX);
  writeServoAngle(panServo,  panAngle);
  writeServoAngle(tiltServo, tiltAngle);
  Serial.printf("Servos init: pan=%d° tilt=%d°\n", panAngle, tiltAngle);

  // ── Motors ────────────────────────────────────────────────────────────────
  pinMode(REN, OUTPUT); digitalWrite(REN, HIGH);
  pinMode(LEN, OUTPUT); digitalWrite(LEN, HIGH);
  // FIX 3: 5 kHz PWM frequency
  ledcAttach(L_RPWM, PWM_FREQ, PWM_RES);
  ledcAttach(L_LPWM, PWM_FREQ, PWM_RES);
  ledcAttach(R_RPWM, PWM_FREQ, PWM_RES);
  ledcAttach(R_LPWM, PWM_FREQ, PWM_RES);
  stopMotors();

  // ── Relay ─────────────────────────────────────────────────────────────────
  pinMode(RELAY_PIN, OUTPUT);
  relayOFF();

  // ── Sensors ───────────────────────────────────────────────────────────────
  pinMode(FLAME_PIN_1, INPUT);
  pinMode(FLAME_PIN_2, INPUT);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  dht.begin();

  // ── WiFi ──────────────────────────────────────────────────────────────────
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Connecting to WiFi");
  int retries = 0;
  while (WiFi.status() != WL_CONNECTED && retries < 40) {
    delay(500); Serial.print(".");
    retries++;
    digitalWrite(LED_PIN, retries % 2);
  }
  if (WiFi.status() == WL_CONNECTED) {
    digitalWrite(LED_PIN, HIGH);
    Serial.println("\nConnected! IP: " + WiFi.localIP().toString());
    Serial.println(">>> Set this IP as ESP32_URL in the Python script <<<");
  } else {
    Serial.println("\nWiFi FAILED — restarting in 5s");
    delay(5000);
    ESP.restart();
  }

  // ── Routes ────────────────────────────────────────────────────────────────
  server.on("/forward",    HTTP_GET,     handleForward);
  server.on("/backward",   HTTP_GET,     handleBackward);
  server.on("/left",       HTTP_GET,     handleLeft);
  server.on("/right",      HTTP_GET,     handleRight);
  server.on("/stop",       HTTP_GET,     handleStop);

  server.on("/relay_on",   HTTP_GET,     handleRelayOn);
  server.on("/relay_off",  HTTP_GET,     handleRelayOff);

  server.on("/mode",       HTTP_GET,     handleMode);
  server.on("/mode",       HTTP_OPTIONS, handleOptions);

  server.on("/move",       HTTP_GET,     handleMove);
  server.on("/move",       HTTP_OPTIONS, handleOptions);
  server.on("/stop_servo", HTTP_GET,     handleStopServo);

  server.on("/set",        HTTP_GET,     handleSet);
  server.on("/set",        HTTP_OPTIONS, handleOptions);
  server.on("/servo",      HTTP_GET,     handleSet);   // alias

  server.on("/angles",     HTTP_GET,     handleAngles);
  server.on("/ping",       HTTP_GET,     handlePing);
  server.on("/reset",      HTTP_GET,     handleReset);
  server.on("/data",       HTTP_GET,     handleData);

  server.begin();
  Serial.println("HTTP server started — Ready!\n");
}

// ═════════════════════════════════════════════════════════════════════════════
// loop()
// ═════════════════════════════════════════════════════════════════════════════
void loop() {
  // FIX 7 ── handleClient() must run as often as possible.
  //           Any delay() here directly adds motor-command latency.
  server.handleClient();

  // ── Sensor read every 2 s ─────────────────────────────────────────────────
  static unsigned long lastSensor = 0;
  if (millis() - lastSensor > 2000) {
    lastSensor = millis();

    float h = dht.readHumidity();
    float t = dht.readTemperature();
    if (!isnan(h)) g_humidity    = h;
    if (!isnan(t)) g_temperature = t;

    g_flame1   = (digitalRead(FLAME_PIN_1) == LOW);
    g_flame2   = (digitalRead(FLAME_PIN_2) == LOW);
    g_gasValue = analogRead(MQ2_PIN);

    // FIX 5: 5 ms timeout instead of 30 ms
    float d = measureDistance();
    if (d > 0) {
      g_distanceCm = d;
      g_waterLevel = constrain(TANK_HEIGHT - d, 0.0f, TANK_HEIGHT);
    }

    Serial.printf("[SENSOR] T=%.1f°C H=%.1f%% Gas=%d Flame=%d/%d Water=%.1fcm\n",
                  g_temperature, g_humidity, g_gasValue,
                  g_flame1, g_flame2, g_waterLevel);
  }

  // ── Heartbeat LED @ 1 Hz ──────────────────────────────────────────────────
  static unsigned long lastBlink = 0;
  if (millis() - lastBlink > 1000) {
    lastBlink = millis();
    if (WiFi.status() == WL_CONNECTED)
      digitalWrite(LED_PIN, !digitalRead(LED_PIN));
  }

  // ── WiFi watchdog @ 10 s ──────────────────────────────────────────────────
  static unsigned long lastWifi = 0;
  if (millis() - lastWifi > 10000) {
    lastWifi = millis();
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("[WiFi] Lost — reconnecting...");
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
  }
}