#include <OneWire.h>
#include <DallasTemperature.h>
#include <EEPROM.h>

#define ONE_WIRE_BUS   2   // DS18B20 сензор
#define PIN_RESET_BTN  4   // Физически бутон RESET (към GND)
#define PIN_RELAY      7   // Реле (Hard-Kill / Backup)
#define PIN_BUZZER     8   // Зумер
#define PIN_POWER_220V 11  // Детектор за 220V (HIGH = има ток, LOW = спрял ток)

// За демо в стая сложете 28.0 (задейства се с пръсти). В реална среда е 4.0.
const float TEMP_LIMIT = 28.0;

// Адреси в EEPROM
const int ADDR_MAGIC = 0;
const int ADDR_LOCK  = 1;
const int ADDR_MAXT  = 2; // float заема 4 байта (адреси 2..5)

OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature sensors(&oneWire);

bool lockdown = false;
float maxTempRecorded = -50.0;

void saveToEEPROM(bool lockState, float maxT) {
  EEPROM.update(ADDR_MAGIC, 0x42);
  EEPROM.update(ADDR_LOCK, lockState ? 1 : 0);
  EEPROM.put(ADDR_MAXT, maxT);
}

void setup() {
  Serial.begin(115200);
  sensors.begin();

  pinMode(PIN_POWER_220V, INPUT_PULLUP);
  pinMode(PIN_RESET_BTN, INPUT_PULLUP);
  pinMode(PIN_RELAY, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);

  // Възстановяване на състоянието след спиране на тока
  if (EEPROM.read(ADDR_MAGIC) == 0x42) {
    lockdown = (EEPROM.read(ADDR_LOCK) == 1);
    EEPROM.get(ADDR_MAXT, maxTempRecorded);
  } else {
    saveToEEPROM(false, -50.0);
  }
}

void loop() {
  // 1. Проверка на физическия RESET бутон
  if (digitalRead(PIN_RESET_BTN) == LOW) {
    lockdown = false;
    maxTempRecorded = -50.0;
    saveToEEPROM(false, maxTempRecorded);
    digitalWrite(PIN_RELAY, LOW);
    digitalWrite(PIN_BUZZER, LOW);
    Serial.println("EVENT:MANUAL_RESET");
    delay(500);
  }

  // 2. Четене на Whitelist команди от Host / LLM (само '1', '2', '3')
  while (Serial.available() > 0) {
    char cmd = Serial.read();
    switch (cmd) {
      case '1': // BACKUP_POWER
        digitalWrite(PIN_RELAY, HIGH);
        Serial.println("EVENT:CMD_BACKUP_POWER");
        break;
      case '2': // BOOST_COOLING
        Serial.println("EVENT:CMD_BOOST_COOLING");
        break;
      case '3': // LOCKDOWN
        lockdown = true;
        saveToEEPROM(true, maxTempRecorded);
        Serial.println("EVENT:CMD_LOCKDOWN");
        break;
      default:
        // Всички непознати или опасни команди се игнорират хардуерно
        break;
    }
  }

  // 3. Четене на сензорите
  sensors.requestTemperatures();
  float tempC = sensors.getTempCByIndex(0);
  bool sensorOk = (tempC > -100.0 && tempC < 125.0); // -127°C = срязан кабел
  bool powerOk = (digitalRead(PIN_POWER_220V) == HIGH);

  // 4. Автономна локална защита (работи и без компютър)
  bool needSave = false;
  if (!sensorOk || !powerOk || tempC > TEMP_LIMIT) {
    if (!lockdown) {
      lockdown = true;
      needSave = true;
    }
  }

  if (sensorOk && tempC > maxTempRecorded) {
    if (tempC - maxTempRecorded >= 0.5) {
      maxTempRecorded = tempC;
      needSave = true;
    }
  }

  if (needSave) {
    saveToEEPROM(lockdown, maxTempRecorded);
  }

  // Изпълнителни изходи
  digitalWrite(PIN_RELAY, lockdown ? HIGH : LOW);
  digitalWrite(PIN_BUZZER, lockdown ? HIGH : LOW);

  // 5. Изпращане на един чист ред към Python
  Serial.print("TEMP:"); Serial.print(sensorOk ? tempC : -127.0, 2);
  Serial.print(",PWR:"); Serial.print(powerOk ? 1 : 0);
  Serial.print(",LOCK:"); Serial.print(lockdown ? 1 : 0);
  Serial.print(",MAXT:"); Serial.print(maxTempRecorded, 2);
  Serial.print(",SENS:"); Serial.println(sensorOk ? 1 : 0);

  delay(1000);
}
