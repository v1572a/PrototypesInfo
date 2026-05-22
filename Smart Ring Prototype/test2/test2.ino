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
#define HR_MFIO  5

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
unsigned long lastIMU      = 0;
unsigned long lastHR       = 0;
unsigned long lastSend     = 0;
unsigned long lastValidHR  = 0;  // timestamp of last accepted reading

const int IMU_INTERVAL    = 5;    // IMU at 200 Hz
const int HR_INTERVAL     = 100;  // BPM hub: poll every 100 ms
const int SEND_INTERVAL   = 50;
// Only zero out bio data after this many consecutive bad samples
// (20 × 100 ms = 2 s of sustained bad signal before clearing).
const uint8_t BAD_SAMPLE_THRESHOLD = 20;
uint8_t badSampleCount = 0;
// Hard stale-data timeout: if no valid reading arrives within this window
// (even if bad-sample count hasn't reached threshold), zero out bio data.
const unsigned long HR_STALE_MS = 7000;  // raised from 3 s — re-convergence takes 4-8 s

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
  body.heartRate  = 75 + 5 * sin(t * 0.6);
  body.oxygen     = 98;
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
    // FIX 2: Wire.begin() MUST be called before bioHub.begin().
    //         The library stores the Wire pointer at begin() time;
    //         if Wire isn't started yet, all I2C writes silently fail.
    Wire.begin(I2C_SDA, I2C_SCL);
    Wire.setClock(400000);  // 400 kHz fast-mode — supported by MAX32664

    // FIX 3: bioHub.begin() drives RESET/MFIO itself, but it relies on the
    //         pins being configured as OUTPUT in the constructor.  Make sure
    //         Pin objects are not shared / re-used by other peripherals.
    int result = bioHub.begin();
    if (result != 0) {
      Serial.print("HR sensor begin() failed, code: ");
      Serial.println(result);
      while (1);
    }
    Serial.println("HR sensor started.");

    // FIX 4: configBpm() already contains a 1-second internal delay after
    //         enabling the algorithm.  Add our own extra warm-up AFTER that
    //         so the AGC loop has time to converge before the first readBpm().
    //         Without this, the FIFO is full of 0-confidence samples.
    Serial.println("Configuring BPM mode 1...");
    int error = bioHub.configBpm(MODE_ONE);
    if (error != 0) {
      Serial.print("HR config failed, code: ");
      Serial.println(error);
      while (1);
    }
    Serial.println("BPM configured.");

    // FIX 5: Total warm-up.  configBpm() has a 1 s delay internally.
    //         Add 3 more seconds (4 s total matches SparkFun example).
    //         The MAX32664 algorithm needs ~4 s of good signal before it
    //         reports non-zero confidence & SpO2.
    Serial.println("Waiting for sensor warm-up (4 s)...");
    delay(3000);
    Serial.println("Warm-up complete.");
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

    if (SIMULATE) {
      simulateHR();
      lastValidHR = now;
    } else {
      bioData sample = bioHub.readBpm();

      if (sample.status == 3 && sample.confidence > 0) {
        // Valid reading — accept it, reset bad-sample streak, refresh timestamp.
        body           = sample;
        lastValidHR    = now;
        badSampleCount = 0;
      } else {
        // Bad sample: increment consecutive-failure counter.
        // Only zero out HR after BAD_SAMPLE_THRESHOLD straight bad samples
        // so a single glitch from a light movement does NOT instantly clear data.
        badSampleCount++;
      }

      // Zero out bio values only after a sustained run of bad samples
      // OR after the hard stale-data timeout — whichever comes first.
      if (badSampleCount >= BAD_SAMPLE_THRESHOLD || (now - lastValidHR) > HR_STALE_MS) {
        body.heartRate  = 0;
        body.oxygen     = 0;
        body.confidence = 0;
        body.status     = sample.status; // keep real status (1/2) so receiver
                                         // can show "no finger" vs "searching"
        badSampleCount  = 0;             // reset so we don't keep re-clearing
      }
    }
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
    Serial.print(" % | Confidence: ");
    Serial.print(body.confidence);
    Serial.print(" % | Status: ");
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