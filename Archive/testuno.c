#include <Wire.h>
#include <MPU6500_WE.h>
#include <Adafruit_MLX90614.h>
#include "MAX30100_PulseOximeter.h"

// ------------------------ Sensor Objects ------------------------
#define MPU6500_ADDR 0x68
MPU6500_WE mpu = MPU6500_WE(MPU6500_ADDR);
Adafruit_MLX90614 mlx = Adafruit_MLX90614();
PulseOximeter pox;

// Heartbeat callback
void onBeatDetected() {
  Serial.println("❤️ Beat detected");
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n=== I2C SENSOR STABILITY TEST ===");

  // Init I2C with slow clock (important for MAX30100)
  Wire.begin();  
  Wire.setClock(100000);

  // ------------------ SENSOR INITIALIZATION ------------------
  Serial.println("Initializing sensors...");

  if (!mpu.init()) {
    Serial.println("❌ MPU6500 NOT detected!");
  } else {
    Serial.println("✅ MPU6500 OK");
    mpu.enableGyrDLPF();
    mpu.setGyrRange(MPU6500_GYRO_RANGE_250);
    mpu.setAccRange(MPU6500_ACC_RANGE_2G);
  }

  if (!mlx.begin()) {
    Serial.println("❌ MLX90614 NOT detected!");
  } else {
    Serial.println("✅ MLX90614 OK");
  }

  if (!pox.begin()) {
    Serial.println("❌ MAX30100 NOT detected!");
  } else {
    Serial.println("✅ MAX30100 OK");
    pox.setIRLedCurrent(MAX30100_LED_CURR_50MA);
    pox.setOnBeatDetectedCallback(onBeatDetected);
  }

  Serial.println("\nStarting data streaming...\n");
}

void loop() {
  // MAX30100 update (critical)
  pox.update();

  // ------------------- READ MPU6500 --------------------
  xyzFloat acc = mpu.getGValues();
  xyzFloat gyr = mpu.getGyrValues();
  float imuTemp = mpu.getTemperature();

  Serial.print("[MPU6500] A(x,y,z)= ");
  Serial.print(acc.x); Serial.print(", ");
  Serial.print(acc.y); Serial.print(", ");
  Serial.print(acc.z); Serial.print("   |   G(x,y,z)= ");
  Serial.print(gyr.x); Serial.print(", ");
  Serial.print(gyr.y); Serial.print(", ");
  Serial.print(gyr.z);
  Serial.print("   | Temp: ");
  Serial.println(imuTemp);

  // ------------------- READ MLX90614 --------------------
  float tObj = mlx.readObjectTempC();
  float tAmb = mlx.readAmbientTempC();

  if (isnan(tObj)) {
    Serial.println("[MLX90614] ❌ ERROR: NAN (check wiring/VCC=3.3V)");
  } else {
    Serial.print("[MLX90614] ObjTemp: ");
    Serial.print(tObj);
    Serial.print(" °C  | AmbTemp: ");
    Serial.print(tAmb);
    Serial.println(" °C");
  }

  // ------------------- READ MAX30100 --------------------
  float bpm = pox.getHeartRate();
  float spo2 = pox.getSpO2();

  if (bpm <= 0 || spo2 <= 0) {
    Serial.println("[MAX30100] ⚠ No signal detected");
  } else {
    Serial.print("[MAX30100] BPM: ");
    Serial.print(bpm);
    Serial.print(" | SpO2: ");
    Serial.println(spo2);
  }

  // ------------------- SENSOR HEALTH CHECK -------------------
  Serial.println("Checking sensors status...");

  // Check I2C connections dynamically
  Wire.beginTransmission(MPU6500_ADDR);
  if (Wire.endTransmission() != 0) Serial.println("⚠ MPU6500 LOST!");

  Wire.beginTransmission(0x5A); // MLX90614 address
  if (Wire.endTransmission() != 0) Serial.println("⚠ MLX90614 LOST!");

  Wire.beginTransmission(0x57); // MAX30100 address
  if (Wire.endTransmission() != 0) Serial.println("⚠ MAX30100 LOST!");

  Serial.println("----------------------------------------------------");
  delay(500);
}
