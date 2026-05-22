#include <Wire.h>
#include <Adafruit_BNO08x_RVC.h>
#include <SparkFun_Bio_Sensor_Hub_Library.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEServer.h>
#include <math.h>

/* ---------- SIMULATION SWITCH ---------- */
bool SIMULATE = false; // true = simulate sensors

/* ---------- PINS ---------- */
#define IMU_RX 20 // SDA
#define IMU_TX 21 // SCL
#define I2C_SDA 6
#define I2C_SCL 7
#define HR_RESET 3
#define HR_MFIO 5

/* ---------- BLE UUID ---------- */
#define SERVICE_UUID "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define CHAR_UUID    "beb5483e-36e1-4688-b7f5-ea07361b26a8"

/* ---------- SENSOR OBJECTS ---------- */
Adafruit_BNO08x_RVC rvc;
BNO08x_RVC_Data imu;

SparkFun_Bio_Sensor_Hub bioHub(HR_RESET, HR_MFIO);
bioData body;

/* ---------- BLE ---------- */
BLECharacteristic *characteristic;
bool deviceConnected = false;

/* ---------- TIMERS ---------- */
unsigned long lastIMU  = 0;
unsigned long lastHR   = 0;
unsigned long lastSend = 0;

const int IMU_INTERVAL  = 5;
const int HR_INTERVAL   = 10;
const int SEND_INTERVAL = 200;

/* ---------- BLE CALLBACK ---------- */
class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer *server) {
    deviceConnected = true;
    Serial.println("BLE client connected");
  }

  void onDisconnect(BLEServer *server) {
    deviceConnected = false;
    Serial.println("BLE client disconnected");
    BLEDevice::startAdvertising();
  }
};

/* ---------- SIMULATION FUNCTIONS ---------- */
void simulateIMU() {
  float t = millis() / 1000.0;

  imu.yaw   = 30 * sin(t);
  imu.pitch = 15 * cos(t * 0.8);
  imu.roll  = 10 * sin(t * 1.2);

  imu.x_accel = 0.1 * sin(t * 2);
  imu.y_accel = 0.1 * cos(t * 1.5);
  imu.z_accel = 9.8;
}

void simulateHR() {
  float t = millis() / 1000.0;

  body.heartRate = 75 + 5 * sin(t * 0.6);
  body.oxygen    = 98;
  body.confidence = 95;
  body.status     = 3; // valid reading
}

/* ---------- SETUP ---------- */
void setup() {
  Serial.begin(115200);
  delay(1500);

  Serial.println("ESP32 BLE Sensor Node");

  if (SIMULATE) {
    Serial.println("Running in SIMULATION MODE");
  } else {
    Serial.println("Running with REAL SENSORS");

    /* ---- IMU ---- */
    Serial1.begin(115200, SERIAL_8N1, IMU_RX, IMU_TX);

    if (!rvc.begin(&Serial1)) {
      Serial.println("IMU not detected");
      while (1);
    }

    /* ---- HEART RATE ---- */
    Wire.begin(I2C_SDA, I2C_SCL);
    Wire.setClock(400000);

    if (bioHub.begin() != 0) {
      Serial.println("HR init failed");
      while (1);
    }

    if (bioHub.configBpm(MODE_ONE) != 0) {
      Serial.println("HR config failed");
      while (1);
    }

    Serial.println("HR warm-up...");
    delay(4000);
  }

  /* ---------- BLE ---------- */
  BLEDevice::init("ESP32_HealthNode");

  BLEServer *server = BLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());

  BLEService *service = server->createService(SERVICE_UUID);

  characteristic = service->createCharacteristic(
    CHAR_UUID,
    BLECharacteristic::PROPERTY_NOTIFY
  );

  service->start();

  BLEAdvertising *advertising = BLEDevice::getAdvertising();
  advertising->start();

  Serial.println("BLE advertising started");
}

/* ---------- LOOP ---------- */
void loop() {
  unsigned long now = millis();

  /* ---------- IMU ---------- */
  if (now - lastIMU >= IMU_INTERVAL) {
    lastIMU = now;

    if (SIMULATE)
      simulateIMU();
    else
      rvc.read(&imu);
  }

  /* ---------- HEART RATE ---------- */
  if (now - lastHR >= HR_INTERVAL) {
    lastHR = now;

    if (SIMULATE)
      simulateHR();
    else
      body = bioHub.readBpm();
  }

  /* ---------- SEND DATA ---------- */
  if (now - lastSend >= SEND_INTERVAL) {
    lastSend = now;

    /* ----- PACKET FOR BLE ----- */
    String packet =
      String(imu.yaw, 2) + "," +
      String(imu.pitch, 2) + "," +
      String(imu.roll, 2) + "," +
      String(imu.x_accel, 3) + "," +
      String(imu.y_accel, 3) + "," +
      String(imu.z_accel, 3) + "," +
      String(body.heartRate) + "," +
      String(body.oxygen) + "," +
      String(body.confidence) + "," +
      String(body.status);

    /* ----- SERIAL DEBUG OUTPUT ----- */
    Serial.println("================================");

    Serial.print("Yaw: ");
    Serial.print(imu.yaw, 2);
    Serial.print(" | Pitch: ");
    Serial.print(imu.pitch, 2);
    Serial.print(" | Roll: ");
    Serial.println(imu.roll, 2);

    Serial.print("Accel X: ");
    Serial.print(imu.x_accel, 3);
    Serial.print(" | Accel Y: ");
    Serial.print(imu.y_accel, 3);
    Serial.print(" | Accel Z: ");
    Serial.println(imu.z_accel, 3);

    Serial.print("Heart Rate: ");
    Serial.print(body.heartRate);
    Serial.print(" bpm | SpO2: ");
    Serial.print(body.oxygen);
    Serial.print(" | Confidence: ");
    Serial.print(body.confidence);
    Serial.print(" | Status: ");
    Serial.println(body.status);

    Serial.print("BLE Connected: ");
    Serial.println(deviceConnected);

    /* ----- BLE SEND ----- */
    if (deviceConnected) {
      characteristic->setValue(packet.c_str());
      characteristic->notify();
    }
  }
}