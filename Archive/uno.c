#include <Wire.h>
#include <MPU6500_WE.h>
#include <Adafruit_MLX90614.h>

#include <ArduinoBLE.h>  // For BLE communication

// Function declarations for BLE handlers
void blePeripheralConnectHandler(BLEDevice central) {
  Serial.print("✅ Connected to central: ");
  Serial.println(central.address());
  delay(100);  // Give some time for the connection to stabilize
}

void blePeripheralDisconnectHandler(BLEDevice central) {
  Serial.print("⚠️ Disconnected from central: ");
  Serial.println(central.address());
}

// BLE service and characteristic UUIDs
BLEService healthService("1101");  // Custom service
// Using a smaller buffer size for better reliability
BLEStringCharacteristic dataChar("2101", BLERead | BLENotify, 256);  // Custom characteristic

#define MPU6500_ADDR 0x68
MPU6500_WE mpu = MPU6500_WE(MPU6500_ADDR);
Adafruit_MLX90614 mlx = Adafruit_MLX90614();

// --- ECG (AD8232) Setup ---
#define ECG_PIN A0          // Analog output of AD8232 connected to A0
#define LO_PLUS 10          // Leads off detection + (optional)
#define LO_MINUS 11         // Leads off detection - (optional)

// --- Constants ---
const float G_TO_MS2 = 9.80665;
const float DEG2RAD = 0.0174533;

void setup() {
  Serial.begin(115200);
  
  // Wait for serial to be ready
  while (!Serial) {
    delay(10);
  }
  
  Serial.println("Starting initialization...");
  
  // Initialize I2C with proper settings
  Wire.begin();
  Wire.setClock(400000);  // Set to standard 400kHz I2C speed
  
  // --- MPU6500 Setup ---
  delay(100);  // Give MPU time to power up
  
  // Try to initialize MPU multiple times
  bool mpuInitialized = false;
  for (int attempt = 0; attempt < 5; attempt++) {
    Serial.print("MPU6500 init attempt ");
    Serial.print(attempt + 1);
    Serial.print("/5... ");
    
    if (mpu.init()) {
      mpuInitialized = true;
      Serial.println("Success!");
      break;
    }
    
    Serial.println("Failed.");
    // Reset I2C bus
    Wire.end();
    delay(100);
    Wire.begin();
    delay(100);
  }
  
  if (!mpuInitialized) {
    Serial.println("❌ MPU6500 not responding after multiple attempts!");
    Serial.println("Please check:");
    Serial.println("1. Power connections (VCC and GND)");
    Serial.println("2. I2C connections (SDA and SCL)");
    Serial.println("3. Correct I2C address (0x68)");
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

  // --- MLX90614 Setup ---
  if (!mlx.begin()) {
    Serial.println("❌ MLX90614 not found! Check wiring.");
    while (1);
  }
  Serial.println("✅ MLX90614 initialized");

  // --- ECG Setup ---
  pinMode(ECG_PIN, INPUT);
  pinMode(LO_PLUS, INPUT);
  pinMode(LO_MINUS, INPUT);
  Serial.println("✅ AD8232 ECG sensor initialized");

// --- BLE Setup ---
if (!BLE.begin()) {
  Serial.println("❌ Starting BLE failed!");
  while (1);
}

BLE.setLocalName("HealthMonitorUNO");
BLE.setAdvertisedService(healthService);

// Add the characteristic to the service
healthService.addCharacteristic(dataChar);
BLE.addService(healthService);

// Set connection parameters for better stability
BLE.setConnectionInterval(0x0020, 0x0040);  // 40ms min, 80ms max - more stable interval
BLE.setAdvertisingInterval(0x0020);         // 20ms advertising interval - faster discovery
BLE.setEventHandler(BLEConnected, blePeripheralConnectHandler);
BLE.setEventHandler(BLEDisconnected, blePeripheralDisconnectHandler);

BLE.advertise();
Serial.println("🟢 BLE ready and advertising as 'HealthMonitorUNO'");

  // --- CSV Header ---
  Serial.println("timestamp,accX,accY,accZ,gyroX,gyroY,gyroZ,resultantA,roomTempC,heartRateBPM,bodyTempF,activity,heartCondition,healthStatus");
}

void loop() {
  static unsigned long lastScan = 0;
  unsigned long now = millis();
  
  // Only check for central every 100ms when not connected
  if (now - lastScan < 100) {
    BLE.poll();
    return;
  }
  lastScan = now;
  
  BLEDevice central = BLE.central();  // Check if a BLE central is connected

  if (central) {
    Serial.print("Connected to central: ");
    Serial.println(central.address());

    while (central.connected()) {
      static unsigned long lastLog = 0;
      static int lastECGVal = 0;
      static unsigned long lastBeat = 0;
      static int bpm = 0;
      unsigned long now = millis();

      // --- Sample every 1000 ms (1 Hz) ---
      if (now - lastLog < 1000) {
        BLE.poll();  // keep BLE alive during wait
        continue;
      }
      lastLog = now;

      // --- IMU readings ---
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

      // --- Activity labeling ---
      String activity;
      if (resultantA < 3.0 && gyroMag < 0.5) activity = "lying";
      else if (resultantA >= 8.5 && resultantA <= 11.5 && gyroMag < 0.5) activity = "standing";
      else if (gyroMag >= 0.5 && gyroMag < 3.0 && resultantA > 9.0 && resultantA < 12.0) activity = "walking";
      else if (resultantA > 18.0) activity = "fall";
      else if (gyroMag < 0.3 && resultantA > 11.5) activity = "sitting";
      else activity = "moving";

      // --- Temperature from MLX90614 ---
      float bodyTempC = mlx.readObjectTempC();
      float bodyTempF = bodyTempC * 9.0 / 5.0 + 32.0;

      String healthStatus;
      if (bodyTempF < 97.0) healthStatus = "cold";
      else if (bodyTempF >= 97.0 && bodyTempF <= 99.5) healthStatus = "normal";
      else healthStatus = "fever";

      // --- ECG / Heart rate detection ---
      // Check if leads are properly connected
      if (digitalRead(LO_PLUS) || digitalRead(LO_MINUS)) {
        // Leads are not properly connected
        bpm = 0;  // Reset BPM when leads are off
      } else {
        int ecgVal = analogRead(ECG_PIN);
        if (ecgVal > 600 && lastECGVal <= 600) {  // rising edge detected
          unsigned long beatInterval = now - lastBeat;
          if (beatInterval > 300 && beatInterval < 2000) {
            bpm = 60000 / beatInterval;
          }
          lastBeat = now;
        }
        lastECGVal = ecgVal;
      }

      // --- Heart rate condition ---
      String heartCondition;
      if (bpm == 0) heartCondition = "no-signal";
      else if (bpm < 60) heartCondition = "slow";
      else if (bpm >= 60 && bpm <= 100) heartCondition = "normal";
      else heartCondition = "fast";

      // --- CSV Output ---
      Serial.print(now); Serial.print(",");
      Serial.print(accX, 3); Serial.print(",");
      Serial.print(accY, 3); Serial.print(",");
      Serial.print(accZ, 3); Serial.print(",");
      Serial.print(gyroX, 3); Serial.print(",");
      Serial.print(gyroY, 3); Serial.print(",");
      Serial.print(gyroZ, 3); Serial.print(",");
      Serial.print(resultantA, 3); Serial.print(",");
      Serial.print(roomTempC, 2); Serial.print(",");
      Serial.print(bpm); Serial.print(",");
      Serial.print(bodyTempF, 2); Serial.print(",");
      Serial.print(activity); Serial.print(",");
      Serial.print(heartCondition); Serial.print(",");
      Serial.println(healthStatus);

      // --- Send CSV data over BLE ---
      String csvData = String(now) + "," +
                       String(accX, 3) + "," +
                       String(accY, 3) + "," +
                       String(accZ, 3) + "," +
                       String(gyroX, 3) + "," +
                       String(gyroY, 3) + "," +
                       String(gyroZ, 3) + "," +
                       String(resultantA, 3) + "," +
                       String(roomTempC, 2) + "," +
                       String(bpm) + "," +
                       String(bodyTempF, 2) + "," +
                       activity + "," +
                       heartCondition + "," +
                       healthStatus;

      // Check data length and try to write the CSV data with retries
      if (csvData.length() > 256) {
        Serial.println("❌ Data too long for BLE transmission");
      } else {
        bool sent = false;
        for (int retry = 0; retry < 3 && !sent; retry++) {
          if (retry > 0) {
            delay(50);  // Wait between retries
            BLE.poll();
          }
          if (dataChar.writeValue(csvData)) {
            sent = true;
          }
        }
        if (!sent) {
          Serial.println("❌ Failed to send BLE data after retries");
        }
      }

      BLE.poll();  // keep BLE stack responsive
      delay(20);   // Give some time for the BLE stack
    }

    Serial.println("Disconnected from central");
  }

  BLE.poll();  // keep advertising when idle
}