#include <Wire.h>
#include <LiquidCrystal_I2C.h>

#define SDA_PIN D2
#define SCL_PIN D7

LiquidCrystal_I2C lcd(0x27, 16, 2);   // try 0x3F if the scan shows that

unsigned long seconds = 0;

void setup() {
  Serial.begin(115200);
  Wire.begin(SDA_PIN, SCL_PIN);

  // Scan the bus and print any I2C address found
  Serial.println();
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      Serial.print("I2C device found at 0x");
      Serial.println(a, HEX);
    }
  }

  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("I2C LCD TEST OK");
  lcd.setCursor(0, 1);
  lcd.print("Count: 0");
}

void loop() {
  delay(1000);
  seconds++;
  lcd.setCursor(7, 1);
  lcd.print(seconds);
  lcd.print("    ");
}
