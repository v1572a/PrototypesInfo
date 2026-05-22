#include <Wire.h>
#include <MPU6500_WE.h>
#include <Adafruit_MLX90614.h>
#include <ArduinoBLE.h>
#include "MAX30100_PulseOximeter.h"  // ✅ MAX30100 Library

// BLE Service + Characteristic UUIDs
BLEService healthService("12345678-1234-5678-1234-56789abcdef1");
BLEStringCharacteristic dataChar("12345678-1234-5678-1234-56789abcdef2", BLERead | BLENotify, 256);

// IMU (MPU6500)
#define MPU6500_ADDR 0x68
MPU6500_WE mpu = MPU6500_WE(MPU6500_ADDR);

// Temperature sensor (MLX90614)
Adafruit_MLX90614 mlx = Adafruit_MLX90614();

// Heart Rate + SpO2 MAX30100
PulseOximeter pox;
#define MAX30100_UPDATE_INTERVAL 50   // ms

// Variables
unsigned long lastPOX = 0;
unsigned long lastLog = 0;
float spo2 = 0;
int bpm = 0;

// Constants
const float G_TO_MS2 = 9.80665;
const float DEG2RAD = 0.0174533;

// MAX30100 heartbeat callback
void onBeatDetected() {
  Serial.println("💓 Beat detected!");
}

void setup() {
  Serial.begin(115200);
  Wire.begin();

  // ---- MPU6500 Setup ----
  if (!mpu.init()) {
    Serial.println("❌ MPU6500 not responding!");
    while (1);
  }
  Serial.println("✅ MPU6500 connected");

  Serial.println("Calibrating... Keep sensor still...");
  delay(1500);
  mpu.autoOffsets();
  Serial.println("✅ Calibration done");

  mpu.enableGyrDLPF();
  mpu.setGyrDLPF(MPU6500_DLPF_6);
  mpu.setSampleRateDivider(4);
  mpu.setGyrRange(MPU6500_GYRO_RANGE_250);
  mpu.setAccRange(MPU6500_ACC_RANGE_2G);
  mpu.enableAccDLPF(true);
  mpu.setAccDLPF(MPU6500_DLPF_6);

  delay(300);

  // ---- MLX90614 Setup ----
  if (!mlx.begin()) {
    Serial.println("❌ MLX90614 not found!");
    while (1);
  }
  Serial.println("✅ MLX90614 initialized");

  // ---- MAX30100 Setup ----
  if (!pox.begin()) {
    Serial.println("❌ MAX30100 initialization failed!");
    while (1);
  }
  pox.setOnBeatDetectedCallback(onBeatDetected);
  Serial.println("✅ MAX30100 Initialized (BPM + SpO₂)");

  // ---- BLE Setup ----
  if (!BLE.begin()) {
    Serial.println("❌ BLE start failed!");
    while (1);
  }

  BLE.setLocalName("HealthMonitorUNO");
  BLE.setAdvertisedService(healthService);
  healthService.addCharacteristic(dataChar);
  BLE.addService(healthService);
  BLE.advertise();

  Serial.println("🟢 BLE ready and advertising as 'HealthMonitorUNO'");

  Serial.println("timestamp,accX,accY,accZ,gyroX,gyroY,gyroZ,resultantA,roomTempC,bodyTempF,activity,healthStatus,heartRateBPM,SpO2,heartCondition");
}

void loop() {
  BLEDevice central = BLE.central();

  BLE.poll();   // ✅ critical — prevents freeze

  if (central) {
    while (central.connected()) {
      unsigned long now = millis();

      // ---- Update MAX30100 frequently (non-blocking) ----
      if (now - lastPOX >= MAX30100_UPDATE_INTERVAL) {
        pox.update();        // reads IR + RED signals
        bpm = pox.getHeartRate();
        spo2 = pox.getSpO2();
        lastPOX = now;
        BLE.poll();          // ✅ while pulse update → keep BLE alive
      }

      // ---- Log every 500 ms ----
      if (now - lastLog >= 500) {
        lastLog = now;

        // === IMU readings ===
        xyzFloat acc_g = mpu.getGValues();
        xyzFloat gyr_dps = mpu.getGyrValues();
        float roomTempC = mpu.getTemperature();

        float accX = acc_g.x * G_TO_MS2;
        float accY = acc_g.y * G_TO_MS2;
        float accZ = acc_g.z * G_TO_MS2;

        float gyroX = gyr_dps.x * DEG2RAD;
        float gyroY = gyr_dps.y * DEG2RAD;
        float gyroZ = gyr_dps.z * DEG2RAD;

        float resultantA = sqrt(accX * accX + accY * accY + accZ * accZ);
        float gyroMag = sqrt(gyroX * gyroX + gyroY * gyroY + gyroZ * gyroZ);

        // === Activity labeling ===
        String activity;
        if (resultantA < 3.0 && gyroMag < 0.5) activity = "lying";
        else if (resultantA >= 8.5 && resultantA <= 11.5 && gyroMag < 0.5) activity = "standing";
        else if (gyroMag >= 0.5 && gyroMag < 3.0 && resultantA > 9.0 && resultantA < 12.0) activity = "walking";
        else if (resultantA > 18.0) activity = "fall";
        else if (gyroMag < 0.3 && resultantA > 11.5) activity = "sitting";
        else activity = "moving";

        // === Temperature ===
        float bodyTempC = mlx.readObjectTempC();
        float bodyTempF = bodyTempC * 1.8 + 32.0;

        String healthStatus;
        if (bodyTempF < 97.0) healthStatus = "cold";
        else if (bodyTempF <= 99.5) healthStatus = "normal";
        else healthStatus = "fever";

        // === Heart rate condition ===
        String heartCondition;
        if (bpm < 5) heartCondition = "no-signal";
        else if (bpm < 60) heartCondition = "slow";
        else if (bpm <= 100) heartCondition = "normal";
        else heartCondition = "fast";

        // === Format CSV ===
        String csvData =
          String(now) + "," +
          String(accX, 3) + "," +
          String(accY, 3) + "," +
          String(accZ, 3) + "," +
          String(gyroX, 3) + "," +
          String(gyroY, 3) + "," +
          String(gyroZ, 3) + "," +
          String(resultantA, 3) + "," +
          String(roomTempC, 2) + "," +
          String(bodyTempF, 2) + "," +
          activity + "," +
          healthStatus + "," +
          String(bpm) + "," +
          String(spo2, 1) + "," +
          heartCondition;

        Serial.println(csvData);

        // === Send over BLE (only if subscribed) ===
        if (dataChar.subscribed()) {
          dataChar.writeValue(csvData);
        }

        BLE.poll();  // ✅ ensures BLE doesn’t freeze
      }
    }

    Serial.println("🔌 Disconnected from central");
  }
}
