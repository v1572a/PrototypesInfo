from bleak import BleakClient, BleakScanner, BleakError
from datetime import datetime, timedelta
import asyncio
import os
from dotenv import load_dotenv
import smtplib
from email.mime.text import MIMEText

# =========================================================================================
# CONFIGURATION
# =========================================================================================
LOG_DIR = "sensor_logs"
os.makedirs(LOG_DIR, exist_ok=True)

DEVICE_NAME = "HealthMonitorUNO"
CHAR_UUID = "abcd" 

load_dotenv()
EMAIL_USER = os.getenv("EMAIL_USER")
EMAIL_PASS = os.getenv("EMAIL_PASS")
EMAIL_TO = os.getenv("EMAIL_TO")
LOG_ROTATE_MINUTES = int(os.getenv("LOG_ROTATE_MINUTES", 1))

mail_enabled = EMAIL_USER and EMAIL_PASS and EMAIL_TO
if not mail_enabled:
    print("📭 Email disabled (check .env settings)")
else:
    print(f"📧 Email enabled — rotation interval: {LOG_ROTATE_MINUTES} min")


# =========================================================================================
# CSV HELPERS
# =========================================================================================
def new_csv_filename():
    return os.path.join(LOG_DIR, f"health_data_{datetime.now().strftime('%Y%m%d_%H%M%S')}.csv")

def write_header(file_path):
    header = (
        "PiTimestamp,UNOMillis,accX,accY,accZ,gyroX,gyroY,gyroZ,roomTempC,"
        "bodyTempF,BPM,SpO2,activity,tempStatus,BPMStatus,SPO2Status\n"
    )
    with open(file_path, "w") as f:
        f.write(header)


# =========================================================================================
# NON-BLOCKING EMAIL
# =========================================================================================
async def send_mail_async(subject, message):
    if not mail_enabled:
        return

    def send_now():
        try:
            msg = MIMEText(message)
            msg["From"] = EMAIL_USER
            msg["To"] = EMAIL_TO
            msg["Subject"] = subject

            with smtplib.SMTP_SSL("smtp.gmail.com", 465) as server:
                server.login(EMAIL_USER, EMAIL_PASS)
                server.send_message(msg)

            print(f"📨 Email sent → {subject}")
        except Exception as e:
            print(f"⚠️ Email error: {e}")

    loop = asyncio.get_running_loop()
    loop.run_in_executor(None, send_now)


# =========================================================================================
# ALERT TRIGGERING (formatted email)
# =========================================================================================
def trigger_alert_if_needed(csv_line):
    real_ts = datetime.now().strftime("%Y-%m-%d %H:%M:%S")

    alert_reasons = {
        "fall": "🚨 FALL DETECTED",
        "critical-low": "⚠️ SPO₂ CRITICAL LOW",
        "low": "⚠️ LOW SPO₂",
        "fast": "💓 HIGH BPM (Tachycardia)",
        "slow": "💙 LOW BPM (Bradycardia)",
        "fever": "🤒 FEVER DETECTED",
        "cold": "❄️ BODY TEMP LOW"
    }

    for key, alert in alert_reasons.items():
        if key in csv_line:

            labels = [
                "UNOMillis", "accX", "accY", "accZ",
                "gyroX", "gyroY", "gyroZ",
                "roomTempC", "bodyTempF", "BPM", "SpO2",
                "activity", "tempStatus", "BPMStatus", "SPO2Status"
            ]

            data_values = csv_line.split(",")
            formatted_values = "\n".join(
                f"{label}: {value}" for label, value in zip(labels, data_values)
            )

            email_body = (
                f"⏱ Timestamp: {real_ts}\n"
                f"🚨 Event: {alert}\n\n"
                f"📊 Sensor Readings:\n"
                f"{formatted_values}\n"
            )

            asyncio.create_task(send_mail_async(alert, email_body))
            print(f"📧 Alert queued → {alert}")


# =========================================================================================
# BLE SCANNING LOOP
# =========================================================================================
async def wait_for_device():
    print(f"🔍 Searching for BLE device '{DEVICE_NAME}'...")
    while True:
        try:
            devices = await BleakScanner.discover(timeout=3)
            for d in devices:
                if d.name and DEVICE_NAME in d.name:
                    print(f"✅ Found {d.name} [{d.address}]")
                    return d
        except Exception as e:
            print(f"⚠️ Scan error: {e}")

        await asyncio.sleep(1)


# =========================================================================================
# BLE CONNECT + LOGGING
# =========================================================================================
async def connect_and_log(target):
    try:
        async with BleakClient(target.address) as client:
            if not client.is_connected:
                print("❌ BLE connection failed.")
                return False

            print("✅ Connected to UNO R4 WiFi")

            csv_file = new_csv_filename()
            write_header(csv_file)
            print(f"💾 Logging to file: {csv_file}")

            next_rotation = datetime.now() + timedelta(minutes=LOG_ROTATE_MINUTES)

            async def handle_data(sender, data):
                nonlocal csv_file, next_rotation

                csv_line = data.decode().strip()
                real_ts = datetime.now().strftime("%Y-%m-%d %H:%M:%S")

                # Rotate log file
                if datetime.now() >= next_rotation:
                    csv_file = new_csv_filename()
                    write_header(csv_file)
                    next_rotation = datetime.now() + timedelta(minutes=LOG_ROTATE_MINUTES)
                    asyncio.create_task(send_mail_async("🆕 Log Rotated", f"New log started: {csv_file}"))
                    print(f"🆕 Log rotated → {csv_file}")

                print(f"[{real_ts}] {csv_line}")

                with open(csv_file, "a") as f:
                    f.write(f"{real_ts},{csv_line}\n")

                trigger_alert_if_needed(csv_line)
                await asyncio.sleep(0)

            await client.start_notify(CHAR_UUID, handle_data)
            print("📡 Receiving data...")

            while client.is_connected:
                await asyncio.sleep(0.3)

            asyncio.create_task(send_mail_async("⚠️ UNO Disconnected", "Device lost."))
            print("⚠️ Device disconnected.")

            return False

    except Exception as e:
        print(f"⚠️ BLE error: {e}")
        return False


# =========================================================================================
# MAIN LOOP
# =========================================================================================
async def main():
    while True:
        target = await wait_for_device()
        await connect_and_log(target)
        print("🔁 Reconnecting in 3s...")
        await asyncio.sleep(3)


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        print("\n🛑 Program stopped.")