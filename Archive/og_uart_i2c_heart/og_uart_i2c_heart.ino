#include <Wire.h>
#include <Adafruit_BNO08x_RVC.h>
#include <SparkFun_Bio_Sensor_Hub_Library.h>

/* ---------- PINS ---------- */
#define IMU_RX 7
#define IMU_TX 6

#define I2C_SDA 8
#define I2C_SCL 9
#define HR_RESET 4
#define HR_MFIO  5

/* ---------- OBJECTS ---------- */
Adafruit_BNO08x_RVC rvc;
BNO08x_RVC_Data imu;

SparkFun_Bio_Sensor_Hub bioHub(HR_RESET, HR_MFIO);
bioData body;

/* ---------- TIMERS ---------- */
unsigned long lastPrint = 0;
unsigned long lastIMU   = 0;
unsigned long lastHR    = 0;

const unsigned long IMU_INTERVAL_MS = 5;    // ~200 Hz feed
const unsigned long HR_INTERVAL_MS  = 10;   // ~100 Hz feed
const unsigned long PRINT_MS        = 200;  // 5 Hz output

void setup() {
  Serial.begin(115200);
  delay(1500);

  Serial.println("ESP32-C3 IMU + Heart Rate (STABLE)");

  /* UART IMU */
  Serial1.begin(115200, SERIAL_8N1, IMU_RX, IMU_TX);
  if (!rvc.begin(&Serial1)) {
    Serial.println("❌ IMU not detected");
    while (1);
  }
  Serial.println("✅ IMU ready");

  /* Heart-rate I2C */
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(400000);

  if (bioHub.begin() != 0) {
    Serial.println("❌ HR init failed");
    while (1);
  }

  if (bioHub.configBpm(MODE_ONE) != 0) {
    Serial.println("❌ HR config failed");
    while (1);
  }

  Serial.println("⏳ HR warm-up...");
  delay(4000);   // ONE TIME ONLY
}

void loop() {
  unsigned long now = millis();

  /* -------- IMU FEED -------- */
  if (now - lastIMU >= IMU_INTERVAL_MS) {
    lastIMU = now;
    rvc.read(&imu);   // non-blocking
  }

  /* -------- HEART RATE FEED -------- */
  if (now - lastHR >= HR_INTERVAL_MS) {
    lastHR = now;
    body = bioHub.readBpm();  // continuous feed
  }

  /* -------- PRINT (SLOW) -------- */
  if (now - lastPrint >= PRINT_MS) {
    lastPrint = now;

    Serial.println("================================");

    Serial.print("Yaw: "); Serial.print(imu.yaw, 2);
    Serial.print(" | Pitch: "); Serial.print(imu.pitch, 2);
    Serial.print(" | Roll: "); Serial.println(imu.roll, 2);

    Serial.print("Accel X: "); Serial.print(imu.x_accel, 3);
    Serial.print(" | Y: "); Serial.print(imu.y_accel, 3);
    Serial.print(" | Z: "); Serial.println(imu.z_accel, 3);

    Serial.print("HR: "); Serial.print(body.heartRate);
    Serial.print(" bpm | SpO2: "); Serial.print(body.oxygen);
    Serial.print(" | Conf: "); Serial.print(body.confidence);
    Serial.print(" | Status: "); Serial.println(body.status);
  }
}
