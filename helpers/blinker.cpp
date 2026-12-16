#include <Arduino.h>

int i = 0;

void setup() {
  // initialize digital pin LED_BUILTIN as an output.
  Serial.begin(115200);
  pinMode(8, OUTPUT);
  Serial.printf("Init message\n");
}

void loop() {
  digitalWrite(8, HIGH);  // turn the LED on (HIGH is the voltage level)
  delay(1000);            // wait for a second
  digitalWrite(8, LOW);   // turn the LED off by making the voltage LOW
  delay(1000);            // wait for a second
  i = i + 1;
  Serial.printf("value %d\n", i);
}