import asyncio
from bleak import BleakClient

# ── Configuration ──────────────────────────────────────────────────────────────
ESP32_ADDRESS  = "58:8c:81:a9:09:e2"
CHAR_UUID      = "beb5483e-36e1-4688-b7f5-ea07361b26a8"
RECONNECT_DELAY = 5  # seconds between reconnect attempts

# Status codes sent by the ESP32 (from MAX32664 datasheet)
STATUS_LABELS = {
    0: "Success",
    1: "Not Ready",
    2: "No Finger / Poor Contact",
    3: "Finger Detected ✓",
}


def notification_handler(sender, data):
    """Called every time the ESP32 sends a BLE notification."""
    message = data.decode("utf-8", errors="replace").strip()

    # ── Safe packet parsing ────────────────────────────────────────────────────
    try:
        values = message.split(",")
        if len(values) < 10:
            print(f"[WARN] Incomplete packet ({len(values)} fields): {message}")
            return

        yaw        = float(values[0])
        pitch      = float(values[1])
        roll       = float(values[2])
        ax         = float(values[3])
        ay         = float(values[4])
        az         = float(values[5])
        hr         = int(values[6])
        spo2       = int(values[7])
        confidence = int(values[8])
        status     = int(values[9])

    except (ValueError, IndexError) as e:
        print(f"[ERROR] Failed to parse packet: {message!r} — {e}")
        return

    # ── Display ────────────────────────────────────────────────────────────────
    status_label = STATUS_LABELS.get(status, f"Unknown ({status})")

    print("================================")
    print(f"Yaw: {yaw:.2f}° | Pitch: {pitch:.2f}° | Roll: {roll:.2f}°")
    print(f"Accel X: {ax:.3f} | Accel Y: {ay:.3f} | Accel Z: {az:.3f} m/s²")

    if status == 3 and confidence > 0:
        # Valid reading — show full bio data
        print(f"Heart Rate:  {hr} bpm")
        print(f"SpO2:        {spo2} %")
        print(f"Confidence:  {confidence} %")
    else:
        # Finger off or sensor searching — make it obvious
        print(f"Heart Rate:  -- (no valid reading)")
        print(f"SpO2:        --")
        print(f"Confidence:  --")

    print(f"Sensor Status: {status_label}")


# ── Connection loop with auto-reconnect ─────────────────────────────────────
async def connect_loop():
    while True:
        try:
            print(f"Connecting to {ESP32_ADDRESS} ...")
            async with BleakClient(ESP32_ADDRESS) as client:
                print("Connected to ESP32")
                await client.start_notify(CHAR_UUID, notification_handler)

                # Keep alive until disconnected
                while client.is_connected:
                    await asyncio.sleep(1)

                print("ESP32 disconnected.")

        except Exception as e:
            print(f"Connection error: {e}")
            print(f"Retrying in {RECONNECT_DELAY} s ...")
            await asyncio.sleep(RECONNECT_DELAY)


if __name__ == "__main__":
    asyncio.run(connect_loop())