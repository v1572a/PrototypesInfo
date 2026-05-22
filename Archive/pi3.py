import asyncio
from bleak import BleakScanner, BleakClient

DEVICE_NAME = "UNO_R4_LOGGER"

# Use a known service/characteristic UUID if your UNO exposes standard data service
SERVICE_UUID = "0000180a-0000-1000-8000-00805f9b34fb"
CHAR_UUID    = "00002a57-0000-1000-8000-00805f9b34fb"

async def connect_and_listen():
    while True:
        print(f"🔍 Scanning for {DEVICE_NAME} ...")
        device = await BleakScanner.find_device_by_filter(
            lambda d, adv: d.name == DEVICE_NAME,
            timeout=10.0
        )

        if not device:
            print("❌ Device not found. Retrying...")
            await asyncio.sleep(3)
            continue

        print(f"✅ Found {DEVICE_NAME} [{device.address}]")

        try:
            async with BleakClient(device, use_cached=False) as client:
                print("🔗 Connected! Waiting 3s for UNO to get ready...")
                await asyncio.sleep(3.0)

                # Discover services
                if hasattr(client, "get_services"):
                    services = await client.get_services()
                else:
                    services = client.services

                print("✅ Services discovered:")
                for s in services:
                    print("  🔹", s.uuid)

                # Check if target characteristic exists
                if CHAR_UUID not in [c.uuid for s in services for c in s.characteristics]:
                    print("⚠️ Characteristic not found — check UUIDs.")
                    await asyncio.sleep(3)
                    continue

                # Callback for notifications
                def handle_notify(_, data: bytearray):
                    try:
                        print("📩", data.decode(errors="ignore"))
                    except Exception:
                        print("📩 (raw)", data)

                await client.start_notify(CHAR_UUID, handle_notify)
                print("🟢 Listening for notifications...")

                while client.is_connected:
                    await asyncio.sleep(1)

                print("⚠️ Disconnected, will retry...")

        except Exception as e:
            print("⚠️ Connection error:", e)

        print("🔁 Retrying in 3s...\n")
        await asyncio.sleep(3)

if __name__ == "__main__":
    asyncio.run(connect_and_listen())
