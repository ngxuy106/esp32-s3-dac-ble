import argparse
import asyncio
import hashlib
import re
import struct
import sys
from pathlib import Path

from bleak import BleakClient, BleakScanner

NAME = "ESP32-S3-DAC"
OTA = "fa9f1002-bd45-4fb0-a0e1-6485586046d1"
PROJECT_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_IMAGE = PROJECT_ROOT / "build" / "esp32s3_connectivity.bin"


def read_image(path):
    image = path.read_bytes()
    if (len(image) < 288 or image[0] != 0xE9 or image[12:14] != b"\x09\x00"
            or image[32:36] != bytes.fromhex("3254cdab") or image[23] != 1):
        raise ValueError("Expected an ESP32-S3 ESP-IDF application with an appended digest.")
    if hashlib.sha256(image[:-32]).digest() != image[-32:]:
        raise ValueError("Firmware SHA-256 mismatch.")
    return image


async def find_board(address):
    for _ in range(3):
        found = await BleakScanner.discover(timeout=6, return_adv=True)
        boards = [device for device, adv in found.values()
                  if (device.address.lower() == address.lower() if address else adv.local_name == NAME)]
        if len(boards) == 1:
            return boards[0]
        if len(boards) > 1:
            raise RuntimeError("Found multiple boards. Use --scan and --address.")
    raise RuntimeError("Board not found after three BLE scans. Check power and Bluetooth.")


class PinRequired(Exception):
    pass


async def pair_windows(board, pin=None):
    from winrt.windows.devices.bluetooth import BluetoothLEDevice
    from winrt.windows.devices.enumeration import (
        DevicePairingKinds, DevicePairingProtectionLevel, DevicePairingResultStatus,
    )

    device = await BluetoothLEDevice.from_bluetooth_address_async(int(board.address.replace(":", ""), 16))
    if device is None:
        raise RuntimeError("Windows could not open the Bluetooth device.")
    try:
        pairing = device.device_information.pairing
        if pairing.is_paired:
            return
        if pin is None:
            raise PinRequired("Nhập PIN BLE gồm 6 chữ số để ghép đôi với mạch.")
        if not re.fullmatch(r"\d{6}", pin):
            raise ValueError("PIN BLE phải gồm đúng 6 chữ số.")
        custom = pairing.custom

        def provide_pin(sender, event):
            event.accept(pin)

        token = custom.add_pairing_requested(provide_pin)
        try:
            result = await custom.pair_with_protection_level_async(
                DevicePairingKinds.PROVIDE_PIN,
                DevicePairingProtectionLevel.ENCRYPTION_AND_AUTHENTICATION,
            )
            if result.status not in (DevicePairingResultStatus.PAIRED, DevicePairingResultStatus.ALREADY_PAIRED):
                raise RuntimeError(f"Windows pairing failed: {result.status.name}")
        finally:
            custom.remove_pairing_requested(token)
    finally:
        device.close()


async def run(args):
    if args.scan:
        for device, adv in (await BleakScanner.discover(timeout=6, return_adv=True)).values():
            if adv.local_name == NAME:
                print(NAME, device.address)
        return
    image = read_image(args.image)
    if args.check:
        print(f"Image OK: {len(image)} bytes, digest {image[-32:].hex()}")
        return
    board = await find_board(args.address)
    source = (PROJECT_ROOT / "main" / "main.c").read_text()
    pin = re.search(r"^#define BLE_TEST_PASSKEY (\d+)$", source, re.M)[1].zfill(6)
    await pair_windows(board, pin)
    async with BleakClient(board, pair=False, timeout=60,
                           winrt={"use_cached_services": False}) as client:
        char = client.services.get_characteristic(OTA)
        if char is None:
            raise RuntimeError("OTA service missing. Install the USB bootstrap first.")
        if client.mtu_size < 36:
            raise RuntimeError("OTA requires an ATT MTU of at least 36.")
        chunk = min(512, client.mtu_size - 3) - 1
        print(f"Sending {len(image)} bytes to {board.address}", flush=True)
        await client.write_gatt_char(char, b"\x01" + struct.pack("<I", len(image)), response=True)
        for start in range(0, len(image), chunk):
            await client.write_gatt_char(char, b"\x02" + image[start:start + chunk], response=True)
            if (start // chunk) % 100 == 0:
                print(f"{100 * start // len(image)}%", flush=True)
        await client.write_gatt_char(char, b"\x03" + image[-32:], response=True)
    await asyncio.sleep(3)
    board = await find_board(board.address)
    await pair_windows(board, pin)
    async with BleakClient(board, pair=False, timeout=60,
                           winrt={"use_cached_services": False}) as client:
        if bytes(await client.read_gatt_char(OTA)) != image[-32:]:
            raise RuntimeError("Running firmware digest differs after reboot.")
    print("Verified running firmware over BLE.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--image", type=Path, default=DEFAULT_IMAGE)
    parser.add_argument("--address")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--scan", action="store_true")
    modes.add_argument("--check", action="store_true")
    try:
        asyncio.run(run(parser.parse_args()))
    except Exception as exc:
        sys.exit(f"OTA failed: {exc}")
