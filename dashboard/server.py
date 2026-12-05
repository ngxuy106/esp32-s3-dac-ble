import asyncio
import ipaddress
import hmac
import json
import os
import subprocess
import re
import secrets
import sys
import threading
import urllib.error
import urllib.request
from urllib.parse import urlsplit, parse_qs
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from ble_ota import NAME, BleakClient, PinRequired, find_board, pair_windows
from winrt.windows.devices.wifi import WiFiAdapter, WiFiAccessStatus, WiFiReconnectionKind, WiFiConnectionStatus
from winrt.windows.networking.connectivity import NetworkInformation
from winrt.windows.security.credentials import PasswordCredential

HOST = "127.0.0.1:8765"
ADMIN_PASSWORD = os.environ.get("ESP32_DAC_ADMIN_PASSWORD", "")
LOCAL_FIRMWARE_TOKEN = secrets.token_urlsafe(32) if os.environ.get("ESP32_DAC_LOCAL_FIRMWARE") == "1" and not ADMIN_PASSWORD else ""
IDF_PYTHON = Path("C:/Espressif/tools/python/v5.4.4/venv/Scripts/python.exe")
COMMAND = "fa9f1001-bd45-4fb0-a0e1-6485586046d1"
CHANNELS = "fa9f1003-bd45-4fb0-a0e1-6485586046d1"
loop = asyncio.new_event_loop()
lock = asyncio.Lock()
client = None
firmware = {"state": "idle", "percent": 0, "message": ""}
firmware_lock = threading.Lock()
events = []
events_lock = threading.Lock()


class WifiPasswordRequired(Exception):
    pass


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, request, fp, code, msg, headers, newurl):
        return None


device_http = urllib.request.build_opener(urllib.request.ProxyHandler({}), NoRedirect)


def record(message):
    with events_lock:
        events.insert(0, {"time": datetime.now().strftime("%H:%M:%S"), "message": message})
        del events[50:]


def wifi_profiles():
    return [p for p in NetworkInformation.get_connection_profiles()
            if p.is_wlan_connection_profile and p.get_network_connectivity_level().value > 0
            and p.wlan_connection_profile_details.get_connected_ssid() == NAME]


def status():
    try:
        wifi = bool(wifi_profiles())
    except OSError:
        wifi = None
    with firmware_lock:
        job = firmware.copy()
    with events_lock:
        history = events.copy()
    return {"ble": bool(client and client.is_connected), "wifi": wifi,
            "firmwareModel": firmware_model(),
            "firmware": job, "events": history, "adminConfigured": bool(ADMIN_PASSWORD or LOCAL_FIRMWARE_TOKEN),
            "firmwareToken": LOCAL_FIRMWARE_TOKEN,
            "deviceWifiProvisioning": True, "bleChannelControl": True}


def firmware_model():
    pins_source = (ROOT / "main/board_pins.h").read_text(encoding="utf-8")
    signal_source = (ROOT / "main/waveform/signal_output.c").read_text(encoding="utf-8")
    pins = {name: int(number) for name, number in
            re.findall(r"^#define\s+(PIN_\w+)\s+GPIO_NUM_(\d+)", pins_source, re.M)}
    port = re.search(r"^#define\s+BOARD_OLED_PORT_J5\s+(\d+)", pins_source, re.M)
    rate = re.search(r"^#define\s+SAMPLE_RATE_HZ\s+(\d+)u?", signal_source, re.M)
    carrier = re.search(r"^#define\s+PWM_CARRIER_HZ\s+\((\d+)\s*\*\s*SAMPLE_RATE_HZ\)", signal_source, re.M)
    if not port or not rate or not carrier:
        raise ValueError("Không đọc được cấu hình firmware từ mã nguồn.")
    sample_rate = int(rate.group(1))
    return {"pins": pins, "oledPort": "J5" if int(port.group(1)) else "J2",
            "sampleRateHz": sample_rate, "pwmCarrierHz": sample_rate * int(carrier.group(1)),
            "source": "main/board_pins.h + main/waveform/signal_output.c"}


def device_status(ip):
    try:
        address = ipaddress.ip_address(ip)
        lan_ranges = tuple(ipaddress.ip_network(block) for block in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16"))
        if address.version != 4 or not any(address in network for network in lan_ranges):
            raise ValueError("Chỉ nhập IP nội bộ của mạch.")
        with device_http.open(f"http://{address}/api/status", timeout=1.5) as response:
            payload = response.read(8193)
        if len(payload) > 8192:
            raise ValueError("Phản hồi mạch quá dài.")
        data = json.loads(payload)
        if data.get("apName") != NAME or not isinstance(data.get("channels"), list) or len(data["channels"]) != 4:
            raise ValueError("Địa chỉ này không phải mạch ESP32-S3 DAC.")
        return {"online": True, "status": data}
    except (ValueError, OSError, TimeoutError, json.JSONDecodeError) as exc:
        return {"online": False, "reason": str(exc) or "Không kết nối được mạch."}


def configure_device_wifi(ip, ssid, password):
    if not isinstance(ssid, str) or not 1 <= len(ssid.encode("utf-8")) <= 32:
        raise ValueError("Tên Wi-Fi cần từ 1 đến 32 byte.")
    if not isinstance(password, str) or not (password == "" or 8 <= len(password.encode("utf-8")) <= 63):
        raise ValueError("Mật khẩu Wi-Fi cần từ 8 đến 63 byte, hoặc để trống nếu mạng mở.")
    check = device_status(ip)
    if not check["online"]:
        raise ValueError("Chưa thấy ESP32 tại IP này. Hãy nối laptop vào Wi-Fi dự phòng của mạch hoặc dùng IP LAN đúng.")
    if not isinstance(check["status"].get("wifiSaved"), str):
        raise ValueError("Firmware trên mạch vẫn tự kết nối sau khi lưu. Cần nạp bản mới trước khi dùng nút Chỉ lưu mạng.")
    payload = json.dumps({"ssid": ssid, "password": password}).encode("utf-8")
    request = urllib.request.Request(
        f"http://{ip}/api/wifi", data=payload, method="POST",
        headers={"Content-Type": "application/json", "Origin": f"http://{ip}"})
    try:
        with device_http.open(request, timeout=4) as response:
            result = json.loads(response.read(1024))
    except (urllib.error.URLError, TimeoutError, json.JSONDecodeError) as exc:
        raise ValueError("Mất kết nối khi mạch đang lưu hoặc đổi mạng. Chưa xác nhận được kết quả; kiểm tra lại trạng thái và nhật ký trên mạch.") from exc
    if result.get("saved") is not True:
        raise ValueError("Mạch chưa xác nhận đã lưu Wi-Fi.")
    record("Đã gửi cấu hình Wi-Fi tới ESP32: " + ssid)
    return {"saved": True, "message": "ESP32 đã lưu mạng. Mạch chưa kết nối; bấm Kết nối khi bạn muốn."}


def device_wifi_action(ip, command):
    check = device_status(ip)
    if command not in ("connect", "disconnect") or not check["online"]:
        raise ValueError("Chưa thấy ESP32 tại IP này để điều khiển Wi-Fi.")
    if not isinstance(check["status"].get("wifiSaved"), str):
        raise ValueError("Firmware trên mạch chưa hỗ trợ điều khiển Wi-Fi theo lệnh; cần nạp bản mới.")
    request = urllib.request.Request(
        f"http://{ip}/api/wifi/{command}", data=b"{}", method="POST",
        headers={"Content-Type": "application/json", "Origin": f"http://{ip}"})
    try:
        with device_http.open(request, timeout=4) as response:
            result = json.loads(response.read(1024))
    except (urllib.error.URLError, TimeoutError, json.JSONDecodeError) as exc:
        raise ValueError("Mất kết nối khi gửi lệnh Wi-Fi; kiểm tra lại trạng thái mạch.") from exc
    if result.get("connecting" if command == "connect" else "disconnecting") is not True:
        raise ValueError("ESP32 chưa xác nhận lệnh Wi-Fi.")
    record("Đã yêu cầu ESP32 " + ("kết nối" if command == "connect" else "ngắt") + " Wi-Fi chung.")
    return {"accepted": True}


def usb_ports():
    result = subprocess.run(
        [str(IDF_PYTHON), "-m", "serial.tools.list_ports", "-v"],
        capture_output=True, text=True, encoding="utf-8", errors="replace",
        env={**os.environ, "PYTHONIOENCODING": "utf-8"},
        timeout=10, check=True, creationflags=subprocess.CREATE_NO_WINDOW,
    )
    ports = []
    for line in result.stdout.splitlines():
        if re.fullmatch(r"COM[1-9][0-9]*", line.strip(), re.I):
            ports.append({"port": line.strip().upper(), "description": "", "espUsb": False})
        elif ports and line.strip().startswith("desc:"):
            ports[-1]["description"] = line.strip().removeprefix("desc:").strip()
        elif ports and line.strip().startswith("hwid:"):
            ports[-1]["espUsb"] = "VID:PID=303A:1001" in line.upper()
    return ports


def firmware_worker(mode, port=None):
    def progress(state=None, percent=None, message=None):
        with firmware_lock:
            if state is not None:
                firmware["state"] = state
            if percent is not None:
                firmware["percent"] = percent
            if message is not None:
                firmware["message"] = message

    try:
        if mode in ("build", "usb"):
            progress("building", 0, "Đang build firmware...")
            command = ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
                       "-File", str(ROOT / "Build-FlashBLE.ps1"), "-BuildOnly"]
            process = subprocess.Popen(command, cwd=ROOT, stdout=subprocess.PIPE,
                                       stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                                       errors="replace", bufsize=1,
                                       creationflags=subprocess.CREATE_NO_WINDOW)
            last_line = ""
            for line in process.stdout:
                last_line = line.strip()
                match = re.search(r"\[(\d+)/(\d+)\]", last_line)
                if match and int(match[2]):
                    progress(percent=min(99, int(match[1]) * 100 // int(match[2])),
                             message="Đang build firmware...")
            if process.wait(timeout=900) != 0:
                raise RuntimeError(last_line or "Build thất bại")
            record("Build firmware thành công.")
            if mode == "build":
                progress("built", 100, "Build thành công. Firmware sẵn sàng nạp.")
                return
            if port not in {item["port"] for item in usb_ports()}:
                raise RuntimeError(f"{port} đã biến mất. Kiểm tra cáp USB rồi quét lại.")
            progress("flashing", 0, f"Đang kết nối qua {port}…")
            flash_command = [*command[:-1], "-UsbPort", port]
            with subprocess.Popen(flash_command, cwd=ROOT, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                                  errors="replace", creationflags=subprocess.CREATE_NO_WINDOW) as process:
                recent = []
                for line in process.stdout:
                    line = line.strip()
                    if not line:
                        continue
                    recent = (recent + [line])[-6:]
                    match = re.search(r"Writing at .*?\(\s*(\d+)\s*%\)", line)
                    if match:
                        progress(percent=min(99, int(match[1])), message=f"{port} · Đang ghi vùng flash hiện tại")
                    elif "Hash of data verified" in line:
                        progress(message=f"{port} · Đã xác minh vùng vừa ghi")
                if process.wait() != 0:
                    raise RuntimeError(f"Nạp USB qua {port} thất bại. " + " ".join(recent)[-550:])
            progress("done", 100, f"Đã ghi và xác minh firmware qua {port}.")
            record(f"Nạp USB qua {port} thành công.")
            return

        image = ROOT / "build/esp32s3_connectivity.bin"
        if not image.is_file():
            raise ValueError("Chưa có firmware. Hãy bấm Build trước.")
        progress("flashing", 0, "Đang kết nối và nạp qua BLE...")
        command = [str(ROOT / ".ota-venv/Scripts/python.exe"), "-u",
                   str(ROOT / "tools/ble_ota.py"), "--image", str(image)]
        process = subprocess.Popen(command, cwd=ROOT, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                                   errors="replace", bufsize=1,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        last_line = ""
        for line in process.stdout:
            last_line = line.strip()
            if last_line.endswith("%") and last_line[:-1].isdigit():
                progress(percent=int(last_line[:-1]))
            elif last_line:
                progress(message=last_line)
        if process.wait() != 0:
            raise RuntimeError(last_line or "Nạp BLE thất bại")
        progress("done", 100, "Đã nạp và xác minh firmware đang chạy qua BLE.")
        record("Nạp firmware qua BLE và xác minh thành công.")
    except Exception as exc:
        progress("error", message=str(exc))
        record("Tác vụ firmware lỗi: " + str(exc))


def start_firmware(mode, port=None):
    global client
    if mode == "usb":
        if not isinstance(port, str) or not re.fullmatch(r"COM[1-9][0-9]*", port):
            raise ValueError("Chọn một cổng COM đã quét.")
        if port not in {item["port"] for item in usb_ports()}:
            raise ValueError("Không thấy cổng COM đã chọn. Hãy quét lại.")
    with firmware_lock:
        if firmware["state"] in ("starting", "building", "flashing"):
            raise ValueError("Đang có tác vụ firmware chạy.")
        firmware.update(state="starting", percent=0, message="Đang chuẩn bị...")
    try:
        if mode in ("flash", "usb") and client and client.is_connected:
            asyncio.run_coroutine_threadsafe(action("ble-off"), loop).result(15)
    except Exception:
        with firmware_lock:
            firmware["state"] = "error"
        raise
    threading.Thread(target=firmware_worker, args=(mode, port), daemon=True).start()
    record("Bắt đầu " + {"build": "build firmware.", "flash": "nạp firmware qua BLE.", "usb": f"build và nạp qua {port}."}[mode])
    return {"started": mode}


async def wifi_action(connect, password=None):
    if await WiFiAdapter.request_access_async() != WiFiAccessStatus.ALLOWED:
        raise ValueError("Windows chưa cấp quyền Wi-Fi. Hãy kiểm tra quyền Vị trí cho ứng dụng trên máy tính.")
    profiles = wifi_profiles()
    if connect and profiles:
        return
    for adapter in await WiFiAdapter.find_all_adapters_async():
        if not connect:
            if any(p.network_adapter.network_adapter_id == adapter.network_adapter.network_adapter_id for p in profiles):
                adapter.disconnect()
            continue
        await adapter.scan_async()
        networks = [n for n in adapter.network_report.available_networks if n.ssid == NAME]
        if networks:
            if password is None:
                raise WifiPasswordRequired("Nhập mật khẩu Wi-Fi của ESP32-S3-DAC.")
            if len(password) < 8 or len(password) > 63:
                raise ValueError("Mật khẩu Wi-Fi cần từ 8 đến 63 ký tự.")
            key = PasswordCredential()
            key.password = password
            result = await adapter.connect_async(networks[0], WiFiReconnectionKind.MANUAL, key)
            if result.connection_status != WiFiConnectionStatus.SUCCESS:
                raise ValueError("Windows: " + result.connection_status.name)
            return
    if connect:
        raise ValueError("Chưa tìm thấy mạng Wi-Fi ESP32-S3-DAC.")


async def action(name, credential=None):
    global client
    if name == "status":
        return status()
    with firmware_lock:
        if firmware["state"] == "flashing" and name in ("ble-on", "ble-off", "ping", "ble-channels", "ble-save-channel"):
            raise ValueError("Đang nạp firmware.")
    async with lock:
        message = ""
        if name == "ble-on" and not (client and client.is_connected):
            board = await find_board(None)
            await pair_windows(board, credential)
            new_client = BleakClient(board, timeout=30)
            await new_client.connect()
            try:
                await new_client.read_gatt_char(COMMAND)
            except BaseException:
                await new_client.disconnect()
                raise
            client = new_client
            record("BLE đã kết nối và xác thực.")
        elif name == "ble-off" and client:
            await client.disconnect()
            client = None
            record("Đã ngắt BLE.")
        elif name == "ping":
            if not client or not client.is_connected:
                raise ValueError("Hãy kết nối BLE trước.")
            await client.write_gatt_char(COMMAND, b"PING", response=True)
            if bytes(await client.read_gatt_char(COMMAND)) != b"PONG":
                raise ValueError("Phản hồi khác PONG.")
            message = "Mạch đã trả lời PONG."
            record(message)
        elif name in ("ble-channels", "ble-save-channel"):
            if not client or not client.is_connected:
                raise ValueError("Hãy kết nối BLE trước.")
            if client.services.get_characteristic(CHANNELS) is None:
                raise ValueError("Mạch chưa có giao thức điều khiển kênh qua BLE. Cần nạp firmware mới và kết nối lại.")
            if name == "ble-save-channel":
                data = credential
                if not isinstance(data, dict):
                    raise ValueError("Dữ liệu kênh không hợp lệ.")
                channel, frequency, amplitude = (data.get(key) for key in ("channel", "frequency", "amplitude"))
                if any(type(value) is not int for value in (channel, frequency, amplitude)) or not (
                    0 <= channel < 4 and 1 <= frequency <= 9999 and 0 <= amplitude <= 100
                ):
                    raise ValueError("Kênh cần 1–4, tần số 1–9999 Hz và biên độ 0–100%.")
                payload = bytes((ord("S"), channel, frequency & 0xff, frequency >> 8, amplitude))
                await client.write_gatt_char(CHANNELS, payload, response=True)
            raw = bytes(await client.read_gatt_char(CHANNELS))
            if len(raw) != 12:
                raise ValueError("Phản hồi BLE của 4 kênh không đúng định dạng.")
            channels = [{"frequency": int.from_bytes(raw[i*3:i*3+2], "little"),
                         "amplitude": raw[i*3+2]} for i in range(4)]
            if name == "ble-save-channel":
                actual = channels[channel]
                if actual != {"frequency": frequency, "amplitude": amplitude}:
                    raise ValueError("Mạch chưa xác nhận giá trị vừa lưu; hãy đọc lại kênh.")
                record(f"BLE lưu CH{channel+1}: {frequency} Hz, {amplitude}%")
            return {"channels": channels}
        elif name in ("wifi-on", "wifi-off"):
            await wifi_action(name == "wifi-on", credential)
            record("Wi-Fi đã kết nối với mạch." if name == "wifi-on" else "Đã ngắt Wi-Fi của mạch.")
        return dict(status(), message=message)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, format, *args):
        pass

    def reply(self, code, body, mime="application/json"):
        if not isinstance(body, bytes):
            body = json.dumps(body).encode()
        self.send_response(code)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Frame-Options", "DENY")
        self.end_headers()
        self.wfile.write(body)

    def handle_api(self, name):
        credential = None
        if self.command == "POST":
            try:
                length = int(self.headers.get("Content-Length", "0"))
            except ValueError:
                return self.reply(400, {"error": "Độ dài yêu cầu không hợp lệ."})
            if length > 256:
                return self.reply(413, {"error": "Yêu cầu quá dài."})
            if length:
                try:
                    credential = json.loads(self.rfile.read(length)).get("credential")
                    if not isinstance(credential, str):
                        return self.reply(400, {"error": "Dữ liệu xác thực không hợp lệ."})
                except (ValueError, AttributeError):
                    return self.reply(400, {"error": "Dữ liệu xác thực không hợp lệ."})
        task = asyncio.run_coroutine_threadsafe(action(name, credential), loop)
        try:
            self.reply(200, task.result(100))
        except (PinRequired, WifiPasswordRequired) as exc:
            self.reply(428, {"error": str(exc), "credentialRequired": "ble" if isinstance(exc, PinRequired) else "wifi"})
        except Exception as exc:
            task.cancel()
            record("Thao tác " + name + " lỗi: " + (str(exc) or "quá thời gian"))
            self.reply(409, {"error": str(exc) or "Thao tác quá thời gian."})

    def do_GET(self):
        if self.headers.get("Host") != HOST:
            return self.reply(403, {})
        if self.path == "/api/status":
            return self.handle_api("status")
        if self.path == "/api/usb-ports":
            try:
                return self.reply(200, {"ports": usb_ports()})
            except (OSError, subprocess.SubprocessError):
                return self.reply(503, {"error": "Không quét được cổng COM. Kiểm tra bộ công cụ ESP-IDF."})
        if self.path == "/api/ble-channels":
            return self.handle_api("ble-channels")
        if self.path.startswith("/api/device-status?"):
            ip = parse_qs(urlsplit(self.path).query).get("ip", [""])[0]
            return self.reply(200, device_status(ip))
        if self.path == "/":
            return self.reply(200, Path(__file__).with_name("index.html").read_bytes(), "text/html; charset=utf-8")
        self.reply(404, {})

    def do_POST(self):
        if self.headers.get("Host") != HOST or self.headers.get("Origin") != "http://" + HOST:
            return self.reply(403, {})
        if self.path == "/api/device-wifi":
            try:
                length = int(self.headers.get("Content-Length", "0"))
                if length <= 0 or length > 512:
                    return self.reply(400, {"error": "Dữ liệu Wi-Fi không hợp lệ."})
                data = json.loads(self.rfile.read(length))
                result = configure_device_wifi(data.get("ip"), data.get("ssid"), data.get("password"))
                return self.reply(200, result)
            except (ValueError, AttributeError, TypeError) as exc:
                return self.reply(409, {"error": str(exc)})
        if self.path == "/api/device-wifi-action":
            try:
                length = int(self.headers.get("Content-Length", "0"))
                if length <= 0 or length > 128:
                    return self.reply(400, {"error": "Lệnh Wi-Fi không hợp lệ."})
                data = json.loads(self.rfile.read(length))
                return self.reply(200, device_wifi_action(data.get("ip"), data.get("command")))
            except (ValueError, AttributeError, TypeError) as exc:
                return self.reply(409, {"error": str(exc)})
        if self.path == "/api/ble-save-channel":
            try:
                length = int(self.headers.get("Content-Length", "0"))
                if length <= 0 or length > 128:
                    return self.reply(400, {"error": "Dữ liệu kênh không hợp lệ."})
                data = json.loads(self.rfile.read(length))
                task = asyncio.run_coroutine_threadsafe(action("ble-save-channel", data), loop)
                return self.reply(200, task.result(20))
            except (ValueError, AttributeError, TypeError) as exc:
                return self.reply(409, {"error": str(exc)})
            except Exception as exc:
                return self.reply(409, {"error": str(exc) or "Không ghi được kênh qua BLE."})
        if self.path in ("/api/build", "/api/flash", "/api/usb"):
            expected = ADMIN_PASSWORD or LOCAL_FIRMWARE_TOKEN
            if not expected:
                return self.reply(503, {"error": "Chưa cấu hình mật khẩu quản trị trên máy tính."})
            try:
                length = int(self.headers.get("Content-Length", "0"))
            except ValueError:
                return self.reply(400, {"error": "Yêu cầu quản trị không hợp lệ."})
            if length <= 0 or length > 256:
                return self.reply(400, {"error": "Yêu cầu quản trị không hợp lệ."})
            try:
                data = json.loads(self.rfile.read(length))
                credential = data.get("credential")
            except (ValueError, AttributeError):
                data, credential = {}, None
            if not isinstance(credential, str) or not hmac.compare_digest(credential.encode("utf-8"), expected.encode("utf-8")):
                return self.reply(403, {"error": "Mật khẩu quản trị không đúng."})
            try:
                return self.reply(202, start_firmware(self.path.split("/")[-1], data.get("port")))
            except Exception as exc:
                return self.reply(409, {"error": str(exc)})
        if self.path not in {"/api/" + n for n in ("ble-on", "ble-off", "wifi-on", "wifi-off", "ping")}:
            return self.reply(404, {})
        self.handle_api(self.path.split("/")[-1])


if __name__ == "__main__":
    threading.Thread(target=loop.run_forever, daemon=True).start()
    ThreadingHTTPServer(("127.0.0.1", 8765), Handler).serve_forever()
