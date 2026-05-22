from bleak import BleakClient, BleakScanner, BleakError
from datetime import datetime, timedelta
import asyncio
import os
from dotenv import load_dotenv
import smtplib
from email.mime.text import MIMEText

# === CONFIGURATION ===
LOG_DIR = "sensor_logs"
os.makedirs(LOG_DIR, exist_ok=True)

DEVICE_NAME = "HealthMonitorUNO"
# Full 128-bit UUIDs
SERVICE_UUID = "00001101-0000-1000-8000-00805f9b34fb"  # Custom Service
CHAR_UUID = "00002101-0000-1000-8000-00805f9b34fb"    # Custom Characteristic

DEBUG = True  # Enable detailed debugging

# === LOAD ENVIRONMENT ===
load_dotenv()

EMAIL_USER = os.getenv("EMAIL_USER")
EMAIL_PASS = os.getenv("EMAIL_PASS")
EMAIL_TO = os.getenv("EMAIL_TO")
LOG_ROTATE_MINUTES = int(os.getenv("LOG_ROTATE_MINUTES", 1))  # ✅ configurable rotation time

mail_enabled = bool(EMAIL_USER and EMAIL_PASS and EMAIL_TO)
if not mail_enabled:
    print("📭 Mail service disabled (missing or invalid .env settings).")
else:
    print(f"📧 Mail service enabled. Rotation interval = {LOG_ROTATE_MINUTES} min")

# === CSV HELPERS ===
def new_csv_filename():
    """Generate unique CSV filename."""
    return os.path.join(
        LOG_DIR, f"health_data_{datetime.now().strftime('%Y%m%d_%H%M%S')}.csv"
    )

def write_header(file_path):
    """Write CSV header."""
    header = (
        "timestamp,accX,accY,accZ,gyroX,gyroY,gyroZ,"
        "resultantA,roomTempC,bodyTempF,activity,"
        "healthStatus,heartRateBPM,heartCondition\n"
    )
    with open(file_path, "w") as f:
        f.write(header)

# === MAIL FUNCTION ===
def send_mail_notification(subject, message):
    """Send email alert (only if mail_enabled)."""
    if not mail_enabled:
        return
    try:
        msg = MIMEText(message)
        msg["From"] = EMAIL_USER
        msg["To"] = EMAIL_TO
        msg["Subject"] = subject

        with smtplib.SMTP_SSL("smtp.gmail.com", 465) as server:
            server.login(EMAIL_USER, EMAIL_PASS)
            server.send_message(msg)
        print(f"📨 Mail sent: {subject}")
    except Exception as e:
        print(f"⚠️ Mail error: {e}")

# === BLE SCANNER ===
async def wait_for_device():
    """Keep scanning until device appears."""
    print(f"🔍 Waiting for BLE device '{DEVICE_NAME}'...")
    while True:
        try:
            devices = await BleakScanner.discover(timeout=5.0)
            if DEBUG:
                print("\nDiscovered devices:")
                for d in devices:
                    if d.name:
                        print(f"  - {d.name} ({d.address})")
                print()
                    
            for d in devices:
                if d.name and DEVICE_NAME in d.name:
                    print(f"✅ Found {d.name} at {d.address}")
                    return d
            await asyncio.sleep(3)
        except Exception as e:
            print(f"⚠️ Scanner error: {e}")
            await asyncio.sleep(5)

# === CONNECTION + LOGGING ===
async def connect_and_log(target):
    """Connect and log until device disconnects."""
    disconnect_event = asyncio.Event()
    
    def disconnect_callback(client):
        if not disconnect_event.is_set():
            print("⚠️ Device disconnected")
            disconnect_event.set()
    
    print(f"🔗 Attempting to connect to {target.address} ...")
    try:
        # Try to connect multiple times with different timeouts
        for attempt in range(3):
            try:
                print(f"Connection attempt {attempt + 1}/3...")
                client = BleakClient(target.address, disconnected_callback=disconnect_callback, timeout=10.0)
                await client.connect(timeout=10.0)
                if client.is_connected:
                    break
            except Exception as e:
                print(f"Attempt {attempt + 1} failed: {e}")
                if attempt < 2:  # Don't wait on last attempt
                    print("Waiting 5 seconds before next attempt...")
                    await asyncio.sleep(5)
                continue
        
        if not client.is_connected:
            print("❌ All connection attempts failed")
            return False
            
        async with client:
            if not client.is_connected:
                print("❌ Connection failed.")
                return False
                
            print("✅ Connected successfully, waiting for device to stabilize...")
            await asyncio.sleep(2)  # Give device time to stabilize

            if DEBUG:
                print("📝 Discovering services...")
                services = await client.get_services()
                print("\nAvailable Services:")
                for service in services:
                    print(f"\nService: {service.uuid}")
                    for char in service.characteristics:
                        props = []
                        if "read" in char.properties:
                            props.append("read")
                        if "write" in char.properties:
                            props.append("write")
                        if "notify" in char.properties:
                            props.append("notify")
                        print(f"  Characteristic: {char.uuid}")
                        print(f"    Properties: {', '.join(props)}")
                        print(f"    Handle: {char.handle}")
                print("\nLooking for our service UUID:", SERVICE_UUID)
                print("And characteristic UUID:", CHAR_UUID)
            
            print("✅ Connected to device")

        csv_file = new_csv_filename()
        write_header(csv_file)
        print(f"💾 Logging started: {csv_file}")

        next_rotation = datetime.now() + timedelta(minutes=LOG_ROTATE_MINUTES)

        def handle_data(sender, data):
            nonlocal csv_file, next_rotation
            try:
                csv_line = data.decode().strip()
                now = datetime.now()
                now_str = now.strftime("%Y-%m-%d %H:%M:%S")

                # Handle log rotation
                if now >= next_rotation:
                    csv_file = new_csv_filename()
                    write_header(csv_file)
                    next_rotation = now + timedelta(minutes=LOG_ROTATE_MINUTES)
                    print(f"🆕 Started new log file: {csv_file}")
                    send_mail_notification("🆕 Log File Rotated", f"New file created: {csv_file}")

                print(f"[{now_str}] {csv_line}")
                with open(csv_file, "a") as f:
                    f.write(f"{now_str},{csv_line}\n")

            except Exception as e:
                print(f"⚠️ Decode error: {e}")

        # Try to discover the characteristic with retries
        max_retries = 3
        for attempt in range(max_retries):
            try:
                if attempt > 0:
                    print(f"Retry attempt {attempt + 1}/{max_retries}...")
                    await asyncio.sleep(2)
                
                char = await client.get_characteristic(CHAR_UUID)
                if char:
                    print(f"✅ Found characteristic: {char.uuid}")
                    break
            except Exception as e:
                print(f"⚠️ Attempt {attempt + 1}: Error finding characteristic: {e}")
                if attempt == max_retries - 1:
                    return False
                
        if not char:
            print(f"❌ Could not find characteristic {CHAR_UUID} after {max_retries} attempts")
            return False
            
        await client.start_notify(CHAR_UUID, handle_data)
        print("📡 Receiving data... (Ctrl+C to stop)")

        # Wait for disconnect event or keep running
        try:
            while not disconnect_event.is_set():
                if not client.is_connected:
                    print("⚠️ Lost connection to device")
                    break
                await asyncio.sleep(1)
        except Exception as e:
            print(f"⚠️ Error during connection: {e}")
        finally:
            try:
                await client.stop_notify(CHAR_UUID)
            except:
                pass
            print("❌ Connection closed")
            return False

    except BleakError as e:
        print(f"⚠️ BLE error: {e}")
        return False
    except Exception as e:
        print(f"⚠️ Unexpected error: {e}")
        return False

# === MAIN LOOP ===
async def main():
    while True:
        target = await wait_for_device()
        success = await connect_and_log(target)
        if not success:
            print("🔁 Reconnecting in 5 seconds...")
            await asyncio.sleep(5)

# === ENTRY POINT ===
if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        print("\n🛑 Program stopped by user.")