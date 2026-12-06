#include <Arduino.h>
#include <Wire.h>
#include <max6675.h>
#include <ESP32Servo.h>
#include <DIYables_LCD_I2C.h>

// Pins
static const int thermoSO = 1;
static const int thermoCS = 3;
static const int thermoSCK = 4;
static const int beeperPin = 21;       // level shifter LV1/HV1, beeps when LOW
static const int servoPin = 20;        // level shifter LV2/HV2
static const int lcdSCL = 10;          // level shifter LV3/HV3
static const int lcdSDA = 7;           // level shifter LV4/HV4
static const int switchClosePin = 5;   // ModeSwitch pin 3, LOW when the switch is in "close"
static const int switchOpenPin = 6;    // ModeSwitch pin 1, LOW when the switch is in "open"

// Servo angles for fully closed and fully open
static const int servoClosedAngle = 0;
static const int servoOpenAngle = 90;

// Auto mode: servo fully open below 100 C, fully closed above 400 C
static const float servoOpenTemp = 100;
static const float servoCloseTemp = 400;

enum Mode { MODE_CLOSE, MODE_AUTO, MODE_OPEN };
static const char *MODE_NAMES[] = {"CLOSE", "AUTO", "OPEN"};

MAX6675 thermocouple(thermoSCK, thermoCS, thermoSO);
Servo servo1;
DIYables_LCD_I2C *lcd = nullptr;

float temperature = NAN;
Mode mode = MODE_AUTO;
int servoPercent = 100;  // 0 = closed, 100 = open

unsigned long lastTempRead = 0;
unsigned long lastDisplayUpdate = 0;

Mode pendingMode = MODE_AUTO;
unsigned long pendingModeSince = 0;

// Where t sits between t0 and t1, as 0.0-1.0
float ramp(float t, float t0, float t1) {
  return constrain((t - t0) / (t1 - t0), 0.0f, 1.0f);
}

Mode readSwitch() {
  if (digitalRead(switchClosePin) == LOW) return MODE_CLOSE;
  if (digitalRead(switchOpenPin) == LOW) return MODE_OPEN;
  return MODE_AUTO;
}

// Recalculates the servo from the mode and temperature; keeps the last value on a sensor error
void updateOutputs() {
  if (mode == MODE_CLOSE) {
    servoPercent = 0;
  } else if (mode == MODE_OPEN) {
    servoPercent = 100;
  } else if (!isnan(temperature)) {
    servoPercent = lroundf(100 * (1 - ramp(temperature, servoOpenTemp, servoCloseTemp)));
  }
  servo1.write(servoClosedAngle + (servoOpenAngle - servoClosedAngle) * servoPercent / 100);
}

// Beeps 0.5 s on / 0.5 s off while the sensor reports an error
void updateBeeper() {
  bool on = isnan(temperature) && (millis() / 500) % 2 == 0;
  digitalWrite(beeperPin, on ? LOW : HIGH);
}

void printLine(int row, const String &text) {
  lcd->setCursor(0, row);
  lcd->print(text);
  for (int i = text.length(); i < 20; i++) lcd->print(' ');
}

// 20x4 display: temperature, servo and mode on separate rows
void updateDisplay() {
  if (lcd == nullptr) return;
  printLine(0, isnan(temperature) ? String("Temp   Sensor error") : "Temp   " + String(temperature, 1) + " \xDF" "C");
  printLine(1, "Servo  " + String(servoPercent) + " % open");
  printLine(2, String("Mode   ") + MODE_NAMES[mode]);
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

void setup() {
  Serial.begin(115200);
  Serial.println("Fireplace regulator starts");

  // Set HIGH before enabling the output so the beeper doesn't click on boot
  digitalWrite(beeperPin, HIGH);
  pinMode(beeperPin, OUTPUT);

  pinMode(switchClosePin, INPUT_PULLUP);
  pinMode(switchOpenPin, INPUT_PULLUP);
  mode = pendingMode = readSwitch();

  servo1.attach(servoPin);

  setupDisplay();

  // Give the MAX6675 time to stabilize before the first read
  delay(500);
}

void loop() {
  // Debounce the switch: accept a new position once it is stable for 50 ms
  Mode current = readSwitch();
  if (current != pendingMode) {
    pendingMode = current;
    pendingModeSince = millis();
  } else if (current != mode && millis() - pendingModeSince >= 50) {
    mode = current;
    Serial.printf("Mode: %s\n", MODE_NAMES[mode]);
    updateOutputs();
  }

  // The MAX6675 needs at least 250 ms between reads
  if (lastTempRead == 0 || millis() - lastTempRead >= 1000) {
    lastTempRead = millis();
    temperature = thermocouple.readCelsius();
    updateOutputs();
    Serial.printf("temperature %.2f C, mode %s, servo %d %%\n",
                  temperature, MODE_NAMES[mode], servoPercent);
  }

  if (millis() - lastDisplayUpdate >= 500) {
    lastDisplayUpdate = millis();
    updateDisplay();
  }

  updateBeeper();
}
