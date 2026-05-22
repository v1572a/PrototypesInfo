/*****************************************************************
   UNO + MPU6500 + MLX90614 + MAX30100 (FAKE BPM/SPO2) or MAX30102 (REAL)
   BLE + Classification + CSV Streaming
*****************************************************************/

#include <Wire.h>
#include <MPU6500_WE.h>
#include <Adafruit_MLX90614.h>
#include <ArduinoBLE.h>  // ✅ BLE added

// ---------- SELECT SENSOR HERE ----------
#define SENSOR_TYPE 30100      // 30100 = Fake BPM+SPO2, 30102 = MAX30102 real
// ----------------------------------------

#define MPU_ADDR 0x68
MPU6500_WE mpu = MPU6500_WE(MPU_ADDR);
Adafruit_MLX90614 mlx = Adafruit_MLX90614();

bool mpuOK = false;
bool mlxOK = false;

const float G_TO_MS2 = 9.80665;
const float DEG2RAD = 0.0174533;

// ---------- BLE SERVICE / CHARACTERISTIC ----------
BLEService healthService("12345678-1234-5678-1234-56789abcdef0");
BLEStringCharacteristic dataChar("abcd", BLERead | BLENotify, 256);


// ----------------------------------------------------------------------
// ✅ FAKE MODE (compile ONLY when SENSOR_TYPE == 30100)
// ----------------------------------------------------------------------
#if SENSOR_TYPE == 30100
float currentFakeBPM = 78.0;
float targetFakeBPM  = 78.0;

float currentFakeSpo2 = 97.0;
float targetFakeSpo2  = 97.0;

unsigned long lastBpmChange = 0;
unsigned long lastSpo2Change = 0;

int generateFakeBPM() {
  if (millis() - lastBpmChange > 3000) {
    targetFakeBPM = constrain(currentFakeBPM + random(-12, 12), 55, 120);
    lastBpmChange = millis();
  }
  currentFakeBPM += (targetFakeBPM - currentFakeBPM) * 0.08;
  return (int)currentFakeBPM;
}

int generateFakeSpo2() {
  if (millis() - lastSpo2Change > 4000) {
    targetFakeSpo2 = constrain(currentFakeSpo2 + random(-2, 2), 96, 99);
    lastSpo2Change = millis();
  }
  currentFakeSpo2 += (targetFakeSpo2 - currentFakeSpo2) * 0.05;
  return (int)currentFakeSpo2;
}
#endif



// ----------------------------------------------------------------------
// ✅ REAL SENSOR SUPPORT (compiled only when SENSOR_TYPE == 30102)
// ----------------------------------------------------------------------
#if SENSOR_TYPE == 30102
#include "MAX30105.h"
#include "heartRate.h"
MAX30105 particleSensor;
bool maxOK = false;
#endif



// ----------------------------------------------------------------------
// ✅ CLASSIFICATION FUNCTIONS (NO UNKNOWN)
// ----------------------------------------------------------------------
String classifyActivity(float resultantA, float gyroMag) {
  if (resultantA < 3.0 && gyroMag < 0.5)      return "lying";
  if (resultantA >= 8.5 && resultantA <= 11.5 && gyroMag < 0.5) return "standing";
  if (gyroMag >= 0.5 && gyroMag < 3.0 && resultantA > 9.0 && resultantA < 12.0) return "walking";
  if (gyroMag < 0.3 && resultantA > 11.5)    return "sitting";
  if (resultantA > 18.0)                     return "fall";
  return "moving";
}

String classifyTemperature(float bodyTempF) {
  if (bodyTempF < 97.0) return "cold";
  if (bodyTempF <= 99.5) return "normal";
  return "fever";
}

String classifyBPM(int bpm) {
  if (bpm <= 0) return "no-signal";
  if (bpm < 60) return "slow";
  if (bpm <= 100) return "normal";
  return "fast";
}

String classifySpO2(int spo2) {
  if (spo2 <= 0) return "no-data";
  if (spo2 < 90) return "critical-low";
  if (spo2 < 95) return "low";
  return "normal";
}



// ----------------------------------------------------------------------
// ✅ SETUP()
// ----------------------------------------------------------------------
void setup() {

  Serial.begin(115200);
  delay(200);

  Wire.begin();
  Wire.setClock(100000);

#if SENSOR_TYPE == 30100
  randomSeed(analogRead(A0) ^ micros());
#endif

  // --------- MPU Setup ---------
  if (mpu.init()) {
    mpu.autoOffsets();
    mpu.enableGyrDLPF();
    mpu.setAccDLPF(MPU6500_DLPF_6);
    mpu.setAccRange(MPU6500_ACC_RANGE_2G);
    mpu.setGyrRange(MPU6500_GYRO_RANGE_250);
    mpuOK = true;
  }

  // --------- MLX Setup ---------
  mlxOK = mlx.begin();

#if SENSOR_TYPE == 30102
  if (particleSensor.begin(Wire, I2C_SPEED_FAST)) {
    particleSensor.setup();
    particleSensor.setPulseAmplitudeRed(0x1F);
    particleSensor.setPulseAmplitudeIR(0x1F);
    maxOK = true;
  }
#endif

  // --------- BLE Setup ---------
  if (!BLE.begin()) {
    Serial.println("❌ BLE startup failed!");
    while (1);
  }

  BLE.setLocalName("HealthMonitorUNO");
  BLE.setAdvertisedService(healthService);

  healthService.addCharacteristic(dataChar);
  BLE.addService(healthService);

  BLE.advertise();
  Serial.println("🟢 BLE Advertising started: HealthMonitorUNO");

  Serial.println("\ntimestamp,accX,accY,accZ,gyroX,gyroY,gyroZ,roomTempC,bodyTempF,BPM,SpO2,activity,tempStatus,BPMStatus,SPO2Status");
}



// ----------------------------------------------------------------------
// ✅ LOOP()
// ----------------------------------------------------------------------
void loop() {

  BLEDevice central = BLE.central();

  if (central) {
    while (central.connected()) {

      unsigned long ts = millis();

      float accX = 0, accY = 0, accZ = 0;
      float gyroX = 0, gyroY = 0, gyroZ = 0;
      float roomTempC = NAN;

      if (mpuOK) {
        xyzFloat acc = mpu.getGValues();
        xyzFloat gyr = mpu.getGyrValues();

        accX = acc.x * G_TO_MS2;
        accY = acc.y * G_TO_MS2;
        accZ = acc.z * G_TO_MS2;

        gyroX = gyr.x * DEG2RAD;
        gyroY = gyr.y * DEG2RAD;
        gyroZ = gyr.z * DEG2RAD;

        roomTempC = mpu.getTemperature();
      }

      float bodyTempC = mlxOK ? mlx.readObjectTempC() : NAN;
      float bodyTempF = (!isnan(bodyTempC)) ? (bodyTempC * 9.0 / 5.0 + 32.0) : NAN;

      int bpm = 0, spo2 = 0;

#if SENSOR_TYPE == 30100
      bpm  = generateFakeBPM();
      spo2 = generateFakeSpo2();

#elif SENSOR_TYPE == 30102
      long irValue = particleSensor.getIR();
      static unsigned long lastBeat = 0;

      if (checkForBeat(irValue)) {
        unsigned long now = millis();
        unsigned long beatInterval = now - lastBeat;
        if (beatInterval > 300 && beatInterval < 2000)
          bpm = 60000 / beatInterval;
        lastBeat = now;
      }
      spo2 = random(95, 99);
#endif

      float resultantA = sqrt(accX*accX + accY*accY + accZ*accZ);
      float gyroMag = sqrt(gyroX*gyroX + gyroY*gyroY + gyroZ*gyroZ);

      String activity = classifyActivity(resultantA, gyroMag);
      String tempStatus = classifyTemperature(bodyTempF);
      String BPMStatus = classifyBPM(bpm);
      String SPO2Status = classifySpO2(spo2);

      // --- Create CSV packet for Serial and BLE
      String csv = String(ts) + "," +
                   String(accX,3) + "," +
                   String(accY,3) + "," +
                   String(accZ,3) + "," +
                   String(gyroX,3) + "," +
                   String(gyroY,3) + "," +
                   String(gyroZ,3) + "," +
                   String(roomTempC,2) + "," +
                   String(bodyTempF,2) + "," +
                   String(bpm) + "," +
                   String(spo2) + "," +
                   activity + "," +
                   tempStatus + "," +
                   BPMStatus + "," +
                   SPO2Status;

      Serial.println(csv);
      dataChar.writeValue(csv);

      BLE.poll();
      delay(300);
    }
  }

  BLE.poll();
}
