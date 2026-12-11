#include <WiFi.h>
#include <WebServer.h>
#include <ESP32Servo.h>
#include <DHT.h>
#include "esp_wpa2.h"   // ← WPA2-Enterprise (EAP) support

// ─── WiFi (WPA2-Enterprise) ───────────────────────────────────────────────────
#define WIFI_SSID     "YOUR_WIFI_SSID"
#define EAP_USERNAME  "YOUR_EAP_USERNAME"
#define EAP_PASSWORD  "YOUR_WIFI_PASSWORD"

// ─── Servo pins ───────────────────────────────────────────────────────────────
#define PAN_PIN  19
#define TILT_PIN 18
#define LED_PIN  2

const int SERVO_ATTACH_MIN = 500;
const int SERVO_ATTACH_MAX = 2500;
const int SERVO_MAP_MIN_US = 500;
const int SERVO_MAP_MAX_US = 2500;
const int SERVO_STOP = 1500;

Servo panServo;
Servo tiltServo;

int panAngle  = 28;
int tiltAngle = 60;
bool firstServoMove = true;

// ─── Motor pins ───────────────────────────────────────────────────────────────
#define REN    12
#define LEN    13
#define L_RPWM 25
#define L_LPWM 26
#define R_RPWM 27
#define R_LPWM 14

#define PWM_FREQ  5000
#define PWM_RES   8
#define SPEED     200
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
String controlMode = "manual";

WebServer server(80);

// ═════════════════════════════════════════════════════════════════════════════
// Helpers
// ═════════════════════════════════════════════════════════════════════════════

void addCORS() {
  server.sendHeader("Access-Control-Allow-Origin",  "*");
  server.sendHeader("Access-Control-Allow-Methods", "GET, OPTIONS");
  server.sendHeader("Access-Control-Allow-Headers", "Content-Type");
}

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

float measureDistance() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  long dur = pulseIn(ECHO_PIN, HIGH, 5000);
  if (dur == 0) return -1;
  return dur * 0.034f / 2.0f;
}

// ═════════════════════════════════════════════════════════════════════════════
// HTTP Route Handlers
// ═════════════════════════════════════════════════════════════════════════════

void handleForward()  { driveForward(SPEED);  server.send(200, "text/plain", "ok"); }
void handleBackward() { driveBackward(SPEED); server.send(200, "text/plain", "ok"); }
void handleLeft()     { turnLeft();           server.send(200, "text/plain", "ok"); }
void handleRight()    { turnRight();          server.send(200, "text/plain", "ok"); }
void handleStop()     { stopMotors();         server.send(200, "text/plain", "ok"); }

void handleRelayOn()  { relayON();  server.send(200, "text/plain", "ok"); }
void handleRelayOff() { relayOFF(); server.send(200, "text/plain", "ok"); }

void handleMode() {
  addCORS();
  if (server.hasArg("type")) {
    String t = server.arg("type");
    if (t == "manual" || t == "auto") {
      controlMode = t;
      if (t == "manual") {
        panServo.writeMicroseconds(SERVO_STOP);
        tiltServo.writeMicroseconds(SERVO_STOP);
      }
      Serial.printf("[MODE] → %s\n", controlMode.c_str());
    }
  }
  server.send(200, "application/json",
    "{\"mode\":\"" + controlMode + "\"}");
}

void handleMove() {
  addCORS();
  if (controlMode == "auto") {
    server.send(403, "application/json",
      "{\"error\":\"manual servo blocked in auto mode\"}");
    return;
  }
  String axis = server.arg("axis");
  String dir  = server.arg("dir");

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

void handleSet() {
  addCORS();
  bool moved = false;

  if (server.hasArg("pan")) {
    int v = constrain(server.arg("pan").toInt(), 0, 180);
    if (v != panAngle || firstServoMove) {
      panAngle = v;
      writeServoAngle(panServo, panAngle);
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

void handleAngles() {
  addCORS();
  server.send(200, "application/json",
    "{\"pan\":"   + String(panAngle)  +
    ",\"tilt\":"  + String(tiltAngle) +
    ",\"mode\":\"" + controlMode + "\"}");
}

void handlePing() {
  addCORS();
  server.send(200, "text/plain", "pong");
}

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
  Serial.println("\n=== Fire-Fighting Robot ESP32 (WPA2-Enterprise) ===");

  // LED
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  // ── Servos ──────────────────────────────────────────────────────────────────
  panServo.attach(PAN_PIN,  SERVO_ATTACH_MIN, SERVO_ATTACH_MAX);
  tiltServo.attach(TILT_PIN, SERVO_ATTACH_MIN, SERVO_ATTACH_MAX);
  writeServoAngle(panServo,  panAngle);
  writeServoAngle(tiltServo, tiltAngle);
  Serial.printf("Servos init: pan=%d° tilt=%d°\n", panAngle, tiltAngle);

  // ── Motors ──────────────────────────────────────────────────────────────────
  pinMode(REN, OUTPUT); digitalWrite(REN, HIGH);
  pinMode(LEN, OUTPUT); digitalWrite(LEN, HIGH);
  ledcAttach(L_RPWM, PWM_FREQ, PWM_RES);
  ledcAttach(L_LPWM, PWM_FREQ, PWM_RES);
  ledcAttach(R_RPWM, PWM_FREQ, PWM_RES);
  ledcAttach(R_LPWM, PWM_FREQ, PWM_RES);
  stopMotors();

  // ── Relay ───────────────────────────────────────────────────────────────────
  pinMode(RELAY_PIN, OUTPUT);
  relayOFF();

  // ── Sensors ─────────────────────────────────────────────────────────────────
  pinMode(FLAME_PIN_1, INPUT);
  pinMode(FLAME_PIN_2, INPUT);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  dht.begin();

  // ── WiFi – WPA2-Enterprise (PEAP / MSCHAPv2) ────────────────────────────────
  // This is the standard method used by most college/university networks.
  // If your college uses a different EAP type (TTLS, TLS), contact IT and
  // swap esp_wifi_sta_wpa2_ent_set_* calls accordingly.
  WiFi.disconnect(true);           // clear any saved credentials
  WiFi.mode(WIFI_STA);

  esp_wifi_sta_wpa2_ent_set_identity((uint8_t *)EAP_USERNAME, strlen(EAP_USERNAME));
  esp_wifi_sta_wpa2_ent_set_username((uint8_t *)EAP_USERNAME, strlen(EAP_USERNAME));
  esp_wifi_sta_wpa2_ent_set_password((uint8_t *)EAP_PASSWORD, strlen(EAP_PASSWORD));
  esp_wifi_sta_wpa2_ent_enable();  // enable EAP negotiation

  WiFi.begin(WIFI_SSID);           // ← no password arg here; EAP handles it

  Serial.print("Connecting to WPA2-Enterprise WiFi");
  int retries = 0;
  while (WiFi.status() != WL_CONNECTED && retries < 60) {  // up to 30 s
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

  // ── Routes ──────────────────────────────────────────────────────────────────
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
  server.on("/servo",      HTTP_GET,     handleSet);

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
  server.handleClient();

  // ── Sensor read every 2 s ───────────────────────────────────────────────────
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

    float d = measureDistance();
    if (d > 0) {
      g_distanceCm = d;
      g_waterLevel = constrain(TANK_HEIGHT - d, 0.0f, TANK_HEIGHT);
    }

    Serial.printf("[SENSOR] T=%.1f°C H=%.1f%% Gas=%d Flame=%d/%d Water=%.1fcm\n",
                  g_temperature, g_humidity, g_gasValue,
                  g_flame1, g_flame2, g_waterLevel);
  }

  // ── Heartbeat LED @ 1 Hz ────────────────────────────────────────────────────
  static unsigned long lastBlink = 0;
  if (millis() - lastBlink > 1000) {
    lastBlink = millis();
    if (WiFi.status() == WL_CONNECTED)
      digitalWrite(LED_PIN, !digitalRead(LED_PIN));
  }

  // ── WiFi watchdog @ 10 s ────────────────────────────────────────────────────
  static unsigned long lastWifi = 0;
  if (millis() - lastWifi > 10000) {
    lastWifi = millis();
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("[WiFi] Lost — reconnecting...");
      WiFi.disconnect();
      esp_wifi_sta_wpa2_ent_enable();   // re-arm EAP before reconnect
      WiFi.begin(WIFI_SSID);
    }
  }
}
