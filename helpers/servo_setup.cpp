// Servo setup tool for esp32_fireplace_control.
//
// Starts an open Wi-Fi hotspot with a captive portal: after connecting, the phone or
// laptop shows the setup page on its own (or open http://192.168.4.1). The page sets
// servoClosedAngle / servoOpenAngle and moves the servo in 1 % steps using the same
// formula as the main sketch. Copy the final angles into the main sketch.

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Wire.h>
#include <ESP32Servo.h>
#include <DIYables_LCD_I2C.h>

// Pins (same as the main sketch)
static const int servoPin = 20;  // level shifter LV2/HV2
static const int lcdSCL = 7;     // level shifter LV3/HV3
static const int lcdSDA = 10;    // level shifter LV4/HV4

static const char *apName = "Fireplace-Servo-Setup";
static const IPAddress apIP(192, 168, 4, 1);

// Starting values, same as the main sketch
int servoClosedAngle = 0;
int servoOpenAngle = 90;
int servoPercent = 0;  // 0 = closed, 100 = open

Servo servo1;
WebServer server(80);
DNSServer dnsServer;
DIYables_LCD_I2C *lcd = nullptr;

bool displayDirty = true;
unsigned long lastDisplayUpdate = 0;

static const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Servo setup</title>
<style>
  body { font-family: -apple-system, system-ui, sans-serif; max-width: 420px; margin: 0 auto; padding: 16px; }
  h1 { font-size: 1.3em; }
  label { display: block; margin: 16px 0 4px; font-weight: 600; }
  .row { display: flex; gap: 8px; align-items: center; }
  input[type=number] { width: 90px; font-size: 1.2em; padding: 6px; }
  button { font-size: 1.2em; width: 44px; height: 40px; }
  input[type=range] { width: 100%; height: 40px; }
  .val { font-size: 1.4em; font-weight: 600; }
  .info { margin-top: 8px; color: #555; }
  .presets button { width: auto; padding: 0 12px; font-size: 1em; }
  pre { background: #f2f2f2; padding: 10px; font-size: 0.9em; }
  #status { color: #b00; min-height: 1.2em; }
</style>
</head><body>
<h1>Fireplace servo setup</h1>

<label for="closed">Closed angle (0-180)</label>
<div class="row">
  <button onclick="step('closed',-1)">&minus;</button>
  <input type="number" id="closed" min="0" max="180" step="1" value="%CLOSED%">
  <button onclick="step('closed',1)">+</button>
</div>

<label for="open">Open angle (0-180)</label>
<div class="row">
  <button onclick="step('open',-1)">&minus;</button>
  <input type="number" id="open" min="0" max="180" step="1" value="%OPEN%">
  <button onclick="step('open',1)">+</button>
</div>

<label for="pct">Position: <span class="val" id="pctVal">%PCT%</span> % open</label>
<input type="range" id="pct" min="0" max="100" step="1" value="%PCT%">
<div class="row presets">
  <button onclick="setPct(0)">Closed</button>
  <button onclick="setPct(50)">50 %</button>
  <button onclick="setPct(100)">Open</button>
</div>
<div class="info">Servo angle: <span id="angle">-</span>&deg;</div>
<div id="status"></div>

<p>For the main sketch:</p>
<pre id="code"></pre>

<script>
const $ = id => document.getElementById(id);
let busy = false, pending = false;

function clampField(id) {
  let v = parseInt($(id).value);
  if (isNaN(v)) return null;
  v = Math.max(0, Math.min(180, v));
  $(id).value = v;
  return v;
}

function send() {
  const c = clampField('closed'), o = clampField('open');
  const p = parseInt($('pct').value);
  $('pctVal').textContent = p;
  if (c === null || o === null) return;
  $('code').textContent =
    'static const int servoClosedAngle = ' + c + ';\n' +
    'static const int servoOpenAngle = ' + o + ';';
  // Only one request in flight; the latest values go out when it finishes
  if (busy) { pending = true; return; }
  busy = true;
  fetch('/set?closed=' + c + '&open=' + o + '&pct=' + p)
    .then(r => r.json())
    .then(d => { $('angle').textContent = d.angle; $('status').textContent = ''; })
    .catch(() => { $('status').textContent = 'No connection to the controller'; })
    .finally(() => { busy = false; if (pending) { pending = false; send(); } });
}

function step(id, d) { $(id).value = (parseInt($(id).value) || 0) + d; send(); }
function setPct(p) { $('pct').value = p; send(); }

$('pct').addEventListener('input', send);
$('closed').addEventListener('input', send);
$('open').addEventListener('input', send);
send();
</script>
</body></html>
)HTML";

// Same formula as updateOutputs() in the main sketch
int currentAngle() {
  return servoClosedAngle + (servoOpenAngle - servoClosedAngle) * servoPercent / 100;
}

void applyServo() {
  int angle = currentAngle();
  servo1.write(angle);
  displayDirty = true;
  Serial.printf("closed %d, open %d, servo %d %% -> %d deg\n",
                servoClosedAngle, servoOpenAngle, servoPercent, angle);
}

void printLine(int row, const String &text) {
  lcd->setCursor(0, row);
  lcd->print(text);
  for (int i = text.length(); i < 20; i++) lcd->print(' ');
}

// 20x4 display: closed, open and current angle, and % open
void updateDisplay() {
  if (lcd == nullptr) return;
  printLine(0, "Closed angle " + String(servoClosedAngle) + "\xDF");
  printLine(1, "Open angle   " + String(servoOpenAngle) + "\xDF");
  printLine(2, "Servo angle  " + String(currentAngle()) + "\xDF");
  printLine(3, "Position     " + String(servoPercent) + " %");
}

// The I2C adapter is at 0x27 or 0x3F depending on the manufacturer
void setupDisplay() {
  Wire.setPins(lcdSDA, lcdSCL);
  Wire.begin();
  for (uint8_t addr : {0x27, 0x3F}) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf("LCD found at 0x%02X\n", addr);
      lcd = new DIYables_LCD_I2C(addr, 20, 4);
      lcd->init();
      lcd->backlight();
      return;
    }
  }
  Serial.println("LCD not found, running without display");
}

void handleRoot() {
  String page = FPSTR(PAGE);
  page.replace("%CLOSED%", String(servoClosedAngle));
  page.replace("%OPEN%", String(servoOpenAngle));
  page.replace("%PCT%", String(servoPercent));
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html", page);
}

void handleSet() {
  if (server.hasArg("closed")) servoClosedAngle = constrain(server.arg("closed").toInt(), 0, 180);
  if (server.hasArg("open")) servoOpenAngle = constrain(server.arg("open").toInt(), 0, 180);
  if (server.hasArg("pct")) servoPercent = constrain(server.arg("pct").toInt(), 0, 100);
  applyServo();
  server.send(200, "application/json", "{\"angle\":" + String(currentAngle()) + "}");
}

// Any other URL (including the OS connectivity checks) is redirected to the setup page,
// which makes phones and laptops open it as a captive portal right after connecting
void handleNotFound() {
  server.sendHeader("Location", "http://" + apIP.toString() + "/", true);
  server.send(302, "text/plain", "");
}

void setup() {
  Serial.begin(115200);
  Serial.println("Servo setup tool starts");

  setupDisplay();

  servo1.attach(servoPin);
  applyServo();

  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
  bool apOk = WiFi.softAP(apName, nullptr, 1);  // open network on channel 1
  // The C3 Super Mini antenna is poorly matched: at full power the signal is distorted
  // and the network often doesn't show up at all. 8.5 dBm is plenty for a nearby laptop.
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  if (apOk) {
    Serial.printf("Hotspot \"%s\" started, page at http://%s\n", apName, WiFi.softAPIP().toString().c_str());
  } else {
    Serial.println("Failed to start the hotspot");
  }

  // Answer every DNS query with our own address
  dnsServer.start(53, "*", apIP);

  server.on("/", handleRoot);
  server.on("/set", handleSet);
  server.onNotFound(handleNotFound);
  server.begin();
}

void loop() {
  dnsServer.processNextRequest();
  server.handleClient();

  // Redraw after a change, at most 5 times a second so dragging the slider
  // doesn't slow down the web server
  if (displayDirty && millis() - lastDisplayUpdate >= 200) {
    lastDisplayUpdate = millis();
    displayDirty = false;
    updateDisplay();
  }
}
