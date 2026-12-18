"""Transport, lifecycle and notification utilities isolated from HDMI Input."""

import base64
import hashlib
import json
import os
from pathlib import Path
import socket
import ssl
import struct
import subprocess
import tempfile
import time
from urllib.parse import urlsplit


SKIPPED = "SKIPPED"
TARGET_HOST = os.environ.get("TARGET_HOST", "127.0.0.1")
WPEFRAMEWORK_JSONRPC_URL = (
    os.environ.get("WPEFRAMEWORK_JSONRPC_URL")
    or os.environ.get("JSONRPC_URL")
    or f"http://{TARGET_HOST}:{os.environ.get('JSONRPC_PORT', '9998')}/jsonrpc"
)
PLUGIN_INIT_WAIT = float(
    os.environ.get("DSDISPLAY_PLUGIN_INIT_WAIT", os.environ.get("PLUGIN_INIT_WAIT", "6"))
)
JSONRPC_REQUEST_TIMEOUT = float(
    os.environ.get("DSDISPLAY_JSONRPC_TIMEOUT", "20")
)
CONTROLLER_REQUEST_TIMEOUT = float(
    os.environ.get("DSDISPLAY_CONTROLLER_REQUEST_TIMEOUT", "30")
)
TRANSPORT_TIMEOUT = float(
    os.environ.get("DSDISPLAY_TRANSPORT_TIMEOUT", "45")
)
if PLUGIN_INIT_WAIT < 0:
    raise ValueError("Plugin initialization wait must be non-negative")
if JSONRPC_REQUEST_TIMEOUT <= 0:
    raise ValueError("JSON-RPC request timeout must be greater than zero")
if CONTROLLER_REQUEST_TIMEOUT <= 0:
    raise ValueError("Controller request timeout must be greater than zero")
if TRANSPORT_TIMEOUT <= 0:
    raise ValueError("Transport timeout must be greater than zero")

HDMIOUT_VCOMPONENT_API_URL = os.environ.get("HDMIOUT_VCOMPONENT_API_URL") or (
    f"http://{TARGET_HOST}:{os.environ.get('HDMIOUT_VCOMPONENT_PORT', '8083')}/api/postKVP"
)
HDMIOUT_CMD_BASE = os.environ.get("HDMIOUT_CMD_BASE") or str(
    Path(__file__).resolve().parent / "vcomponent_configurations" / "commands"
)
HDMIOUT_OUTPUT_PORT = int(os.environ.get("DSDISPLAY_OUTPUT_PORT", "0"))
RESET = "\033[0m"
BOLD = "\033[1m"
RED = "\033[91m"
GREEN = "\033[92m"
YELLOW = "\033[93m"
CYAN = "\033[96m"


def log_info(message):
    print(f"{CYAN}{message}{RESET}", flush=True)


def log_success(message):
    print(f"{GREEN}{BOLD}{message}{RESET}", flush=True)


def log_warning(message):
    print(f"{YELLOW}{message}{RESET}", flush=True)


def log_error(message):
    print(f"{RED}{BOLD}{message}{RESET}", flush=True)


def log_with_timing(message, elapsed_time):
    if os.environ.get("DSDISPLAY_TIMING_ENABLED"):
        return f"{message} time consumed: {elapsed_time:.3f}s"
    return message


def send_curl_command(command):
    """Return one complete response string, or '' on transport/protocol failure."""
    try:
        completed = subprocess.run(
            command, capture_output=True, text=True, check=False,
            timeout=TRANSPORT_TIMEOUT,
        )
    except (OSError, ValueError, subprocess.TimeoutExpired) as exc:
        log_error(f"JSON-RPC transport failed: {exc}")
        return ""
    if completed.returncode:
        log_error(f"JSON-RPC curl failed ({completed.returncode}): {completed.stderr.strip()}")
        return ""
    text = completed.stdout.strip()
    try:
        json.loads(text)
    except (ValueError, TypeError):
        log_error(f"JSON-RPC returned empty or malformed JSON: {text[:200]!r}")
        return ""
    return text


def send_jsonrpc_command(method, params=None, request_id=1, timeout=None):
    from DSDisplay_Curl import _request
    timeout = JSONRPC_REQUEST_TIMEOUT if timeout is None else timeout
    response = send_curl_command(_request(method, params, timeout, request_id))
    try:
        body = json.loads(response)
    except (ValueError, TypeError):
        return None
    if (not isinstance(body, dict) or body.get("jsonrpc") != "2.0"
            or type(body.get("id")) is not type(request_id)
            or body["id"] != request_id
            or ("result" in body) == ("error" in body)):
        log_error(f"Invalid JSON-RPC envelope for {method}: {response[:200]}")
        return None
    return body


def _controller_request(action, callsign, timeout_seconds):
    deadline = time.monotonic() + timeout_seconds
    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            log_error(f"Controller {action} timed out for {callsign}")
            return False
        response = send_jsonrpc_command(
            f"Controller.1.{action}",
            {"callsign": callsign},
            timeout=min(CONTROLLER_REQUEST_TIMEOUT, remaining),
        )
        if response is not None and "result" in response:
            result = response["result"]
            if result is not False and not (
                isinstance(result, dict) and result.get("success") is False
            ):
                return True
        if time.monotonic() + 1 >= deadline:
            log_error(f"Controller {action} failed for {callsign}: {response}")
            return False
        time.sleep(1)


def activate_plugin(callsign, timeout_seconds=40):
    return _controller_request("activate", callsign, timeout_seconds)


def deactivate_plugin(callsign, timeout_seconds=40):
    return _controller_request("deactivate", callsign, timeout_seconds)


class StimulusUnavailable(RuntimeError):
    pass


VCOMPONENT_NO_HTTP_ACK = -52


def _send_output(command, payload=None, expected_http_rejection=False):
    try:
        completed = subprocess.run(
            command, input=payload, text=True, capture_output=True,
            check=False, timeout=10,
        )
    except (OSError, subprocess.TimeoutExpired) as exc:
        log_error(f"HDMI Output transport failed: {exc}")
        return 0, str(exc)
    stdout = completed.stdout or ""
    parts = stdout.rsplit("\n", 1)
    if len(parts) == 2:
        body = parts[0]
        code = parts[1].strip()
    else:
        body = stdout.strip()
        code = "0"
    if (
        code == "000"
        and completed.returncode == 52
        and "Empty reply from server" in (completed.stderr or "")
    ):
        return 200, "Empty reply from server (accepted)"
    if completed.returncode != 0 or len(parts) != 2:
        detail = f"rc={completed.returncode}, stdout={completed.stdout!r}, stderr={completed.stderr!r}"
        log_error(f"HDMI Output transport failed: {detail}")
        return 0, detail
    try:
        status = int(code)
    except ValueError:
        log_error(f"HDMI Output missing HTTP status: {completed.stdout!r}")
        return 0, completed.stdout
    if not 200 <= status < 300:
        if expected_http_rejection and 400 <= status < 500:
            log_warning(f"HDMI Output expected HTTP rejection {status}: {body}")
        else:
            log_error(f"HDMI Output HTTP {status}: {body}")
    return status, body


def _output_curl():
    return [
        "curl", "-sS", "--max-time", "8", "-w", "\n%{http_code}", "-X", "POST",
        "-H", "Content-Type: application/x-yaml",
    ]


APPROVED_VCOMPONENT_COMMANDS = (
    "hdmioutput_hotplug_state.yaml",
    "hdmioutput_edid_read.yaml",
    "hdmioutput_hdcp_status.yaml",
    "hdmioutput_frame_rate_changed.yaml",
)

INVALID_VCOMPONENT_PAYLOADS = {
    "hdmioutput_invalid_device_type.yaml": (
        "invalid_device_type:\n"
        "  command: hotplug_state\n"
        "  description: Invalid HDMI Output component type.\n"
        "  params:\n"
        "    port: 0\n"
        "    connected: true\n"
    ),
    "hdmioutput_invalid_command.yaml": (
        "hdmioutput:\n"
        "  command: unsupported_command\n"
        "  description: Invalid HDMI Output command.\n"
        "  params:\n"
        "    port: 0\n"
    ),
    "hdmioutput_invalid_hotplug_state.yaml": (
        "hdmioutput:\n"
        "  command: hotplug_state\n"
        "  description: Invalid hotplug connection value type.\n"
        "  params:\n"
        "    port: 0\n"
        "    connected: \"connected\"\n"
    ),
    "hdmioutput_invalid_edid_read.yaml": (
        "hdmioutput:\n"
        "  command: edid_read\n"
        "  description: EDID data contains a value outside the byte range.\n"
        "  params:\n"
        "    port: 0\n"
        "    data: [0x100]\n"
    ),
    "hdmioutput_invalid_frame_rate_changed.yaml": (
        "hdmioutput:\n"
        "  command: frame_rate_changed\n"
        "  description: Frame-rate port must be an integer.\n"
        "  params:\n"
        "    port: \"zero\"\n"
    ),
}

VCOMPONENT_PAYLOAD_DESCRIPTIONS = {
    "hotplug_state": "Sends the hotplug event for HDMI output port.",
    "edid_read": "Sends the EDID read event for HDMI output port.",
    "hdcp_status": "Sends the HDCP status event for HDMI output port.",
    "frame_rate_changed": "Sends the frame-rate-changed event for HDMI Output port.",
}

def send_vcomponent_command(yaml_file_path):
    """Post only an approved configuration file, without rewriting its payload."""
    path = Path(yaml_file_path)
    if (path.name not in APPROVED_VCOMPONENT_COMMANDS
            or path.resolve().parent != Path(HDMIOUT_CMD_BASE).resolve()):
        log_error(f"Unsupported RAFT configuration: {path}")
        return 0, f"Only the four supplied configurations in {HDMIOUT_CMD_BASE} are supported"
    if not path.is_file():
        log_error(f"HDMI Output YAML file not found: {path}")
        return 0, f"YAML file not found: {path}"
    log_info(f"Posting RAFT YAML {path} to {HDMIOUT_VCOMPONENT_API_URL}")
    return _send_output(
        _output_curl() + ["--data-binary", f"@{path}", HDMIOUT_VCOMPONENT_API_URL]
    )


def send_vcomponent_negative_payload(payload):
    """Post an intentionally invalid YAML payload without creating a fixture file."""
    if not isinstance(payload, str) or not payload.strip():
        log_error("Invalid negative HDMI Output payload")
        return 0, "Negative HDMI Output payload must be a nonempty string"
    log_info(
        f"Posting negative RAFT HDMI Output payload to "
        f"{HDMIOUT_VCOMPONENT_API_URL}: {payload}"
    )
    return _send_output(
        _output_curl() + ["--data-binary", "@-", HDMIOUT_VCOMPONENT_API_URL],
        payload,
        expected_http_rejection=True,
    )


def send_invalid_vcomponent_command(yaml_name):
    """Send one allowlisted invalid configuration through the raw-payload path."""
    if not isinstance(yaml_name, str) or yaml_name not in INVALID_VCOMPONENT_PAYLOADS:
        detail = f"Unsupported negative HDMI Output configuration: {yaml_name!r}"
        log_error(detail)
        return 0, detail
    return send_vcomponent_negative_payload(INVALID_VCOMPONENT_PAYLOADS[yaml_name])


def _yaml_payload_value(value, *, list_item=False):
    if isinstance(value, bool):
        return "true" if value else "false"
    if value is None:
        return "null"
    if isinstance(value, str):
        return json.dumps(value)
    if isinstance(value, int):
        if list_item:
            if not 0 <= value <= 255:
                raise ValueError("integer list values must be bytes in the range 0..255")
            return f"0x{value:02X}"
        return str(value)
    raise ValueError(f"unsupported YAML payload value: {type(value).__name__}")


def _build_vcomponent_payload(command, params):
    lines = [
        "hdmioutput:",
        f"  command: {command}",
        f"  description: {VCOMPONENT_PAYLOAD_DESCRIPTIONS[command]}",
        "  params:" if params else "  params: {}",
    ]
    for key, value in params.items():
        if not isinstance(key, str) or not key.isidentifier():
            raise ValueError(f"invalid HDMI Output parameter name: {key!r}")
        if isinstance(value, list):
            if not value:
                rendered = "[]"
            else:
                items = [_yaml_payload_value(item, list_item=True) for item in value]
                row_size = 4 if key == "data_hex_chunks" else 16
                rows = [items[offset:offset + row_size]
                        for offset in range(0, len(items), row_size)]
                rendered = "[" + ",\n            ".join(", ".join(row) for row in rows) + "]"
        else:
            rendered = _yaml_payload_value(value)
        lines.append(f"    {key}: {rendered}")
    return "\n".join(lines) + "\n"


def send_vcomponent_payload(command, params):
    """Post a generated YAML variant for one of the supported HDMI Output commands."""
    if not isinstance(command, str) or command not in VCOMPONENT_PAYLOAD_DESCRIPTIONS:
        detail = f"Unsupported HDMI Output command: {command!r}"
        log_error(detail)
        return 0, detail
    if not isinstance(params, dict):
        detail = "HDMI Output command params must be a mapping"
        log_error(detail)
        return 0, detail

    try:
        payload = _build_vcomponent_payload(command, params)
    except ValueError as exc:
        log_error(f"Invalid HDMI Output payload: {exc}")
        return 0, str(exc)

    temp_path = None
    try:
        with tempfile.NamedTemporaryFile(
            mode="w",
            suffix=".yaml",
            prefix="hdmioutput_command_",
            delete=False,
            encoding="utf-8",
        ) as temp_file:
            temp_file.write(payload)
            temp_file.flush()
            temp_path = temp_file.name
        log_info(
            f"Posting RAFT HDMI Output {command} to "
            f"{HDMIOUT_VCOMPONENT_API_URL}: {payload}"
        )
        return _send_output(
            _output_curl() + ["--data-binary", f"@{temp_path}", HDMIOUT_VCOMPONENT_API_URL]
        )
    except OSError as exc:
        detail = f"Unable to prepare HDMI Output payload: {exc}"
        log_error(detail)
        return 0, detail
    finally:
        if temp_path is not None:
            try:
                os.unlink(temp_path)
            except OSError:
                pass


class _WebSocket:
    GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

    def __init__(self, connection):
        self.connection = connection
        self.buffer = bytearray()
        self._message = bytearray()
        self._message_opcode = None

    @classmethod
    def connect(cls, endpoint, timeout):
        url = urlsplit(endpoint)
        if url.scheme not in ("http", "https") or not url.hostname:
            raise ValueError(f"Invalid JSON-RPC URL: {endpoint}")
        connection = socket.create_connection(
            (url.hostname, url.port or (443 if url.scheme == "https" else 80)), timeout
        )
        if url.scheme == "https":
            connection = ssl.create_default_context().wrap_socket(
                connection, server_hostname=url.hostname
            )
        connection.settimeout(timeout)
        client = cls(connection)
        try:
            key = base64.b64encode(os.urandom(16)).decode("ascii")
            path = (url.path or "/") + (f"?{url.query}" if url.query else "")
            connection.sendall(
                (f"GET {path} HTTP/1.1\r\nHost: {url.netloc}\r\n"
                 "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                 f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n"
                 "Sec-WebSocket-Protocol: jsonrpc\r\n\r\n").encode("ascii")
            )
            headers = bytearray()
            while b"\r\n\r\n" not in headers:
                chunk = connection.recv(4096)
                if not chunk:
                    raise ConnectionError("WebSocket closed during upgrade")
                headers.extend(chunk)
                if len(headers) > 65536:
                    raise ConnectionError("WebSocket headers too large")
            header, remainder = bytes(headers).split(b"\r\n\r\n", 1)
            client.buffer.extend(remainder)
            lines = header.decode("iso-8859-1").split("\r\n")
            if " 101 " not in lines[0]:
                raise ConnectionError(f"WebSocket upgrade rejected: {lines[0]}")
            expected = base64.b64encode(
                hashlib.sha1((key + cls.GUID).encode("ascii")).digest()
            ).decode("ascii")
            if f"sec-websocket-accept: {expected}".lower() not in header.decode(
                "iso-8859-1"
            ).lower():
                raise ConnectionError("Invalid WebSocket accept key")
            return client
        except Exception:
            connection.close()
            raise

    def _fill(self, count, deadline):
        while len(self.buffer) < count:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise socket.timeout("WebSocket receive deadline expired")
            self.connection.settimeout(remaining)
            chunk = self.connection.recv(max(4096, count - len(self.buffer)))
            if not chunk:
                raise ConnectionError("WebSocket connection closed")
            self.buffer.extend(chunk)

    @property
    def has_incomplete_message(self):
        return bool(self.buffer) or self._message_opcode is not None

    def _receive_frame(self, deadline):
        self._fill(2, deadline)
        first, second = self.buffer[:2]
        offset = 2
        length = second & 127
        if length == 126:
            self._fill(offset + 2, deadline)
            length = struct.unpack("!H", self.buffer[offset:offset + 2])[0]
            offset += 2
        elif length == 127:
            self._fill(offset + 8, deadline)
            length = struct.unpack("!Q", self.buffer[offset:offset + 8])[0]
            offset += 8
        if length > 1024 * 1024:
            raise ValueError("WebSocket frame too large")

        mask = None
        if second & 0x80:
            self._fill(offset + 4, deadline)
            mask = bytes(self.buffer[offset:offset + 4])
            offset += 4

        self._fill(offset + length, deadline)
        data = bytes(self.buffer[offset:offset + length])
        del self.buffer[:offset + length]
        if mask:
            data = bytes(value ^ mask[i % 4] for i, value in enumerate(data))
        return first, data

    def send(self, value):
        payload = json.dumps(value).encode("utf-8")
        self._frame(1, payload)

    def _frame(self, opcode, payload=b""):
        mask = os.urandom(4)
        size = len(payload)
        header = bytearray([0x80 | opcode])
        if size < 126:
            header.append(0x80 | size)
        elif size <= 65535:
            header.extend((0x80 | 126, *struct.pack("!H", size)))
        else:
            header.append(0x80 | 127)
            header.extend(struct.pack("!Q", size))
        self.connection.sendall(
            bytes(header) + mask + bytes(v ^ mask[i % 4] for i, v in enumerate(payload))
        )

    def receive(self, deadline):
        while True:
            if time.monotonic() >= deadline:
                raise socket.timeout("WebSocket receive deadline expired")
            first, data = self._receive_frame(deadline)
            opcode = first & 15
            if opcode == 8:
                raise ConnectionError("WebSocket closed")
            if opcode == 9:
                self._frame(10, data)
                continue
            if opcode in (1, 2):
                if self._message_opcode is not None:
                    raise ValueError("New WebSocket message before final continuation")
                self._message_opcode = opcode
                self._message = bytearray(data)
            elif opcode == 0:
                if self._message_opcode is None:
                    raise ValueError("Unexpected WebSocket continuation frame")
                self._message.extend(data)
            else:
                continue
            if first & 0x80:
                message_opcode = self._message_opcode
                message = bytes(self._message)
                self._message.clear()
                self._message_opcode = None
                if message_opcode == 1:
                    return json.loads(message.decode("utf-8"))

    def close(self):
        try:
            self._frame(8)
        except OSError:
            pass
        self.connection.close()


class JsonRpcEventListener:
    """Persistent WebSocket registration, with bounded event and drain waits."""

    def __init__(self, callsign, event_name, listener_id, timeout=8):
        self.callsign = callsign
        self.event_name = event_name
        self.listener_id = listener_id
        self.timeout = timeout
        self._socket = None

    def connect(self):
        try:
            log_info(f"Opening JSON-RPC WebSocket at {WPEFRAMEWORK_JSONRPC_URL}")
            self._socket = _WebSocket.connect(WPEFRAMEWORK_JSONRPC_URL, self.timeout)
            request = {
                "jsonrpc": "2.0", "id": 1,
                "method": f"{self.callsign}.1.register",
                "params": {"event": self.event_name, "id": self.listener_id},
            }
            log_info(f"WebSocket registration request: {json.dumps(request)}")
            self._socket.send(request)
            response = self._receive_until(lambda msg: msg.get("id") == 1, self.timeout)
            log_info(f"WebSocket registration response: {json.dumps(response)}")
            if (not response or response.get("jsonrpc") != "2.0"
                    or "result" not in response or response["result"] is False
                    or isinstance(response["result"], dict)
                    and response["result"].get("success") is False):
                raise ConnectionError(f"Event registration rejected: {response}")
            return True
        except Exception as exc:
            log_error(str(exc))
            self.close()
            return False

    def _receive_until(self, predicate, timeout):
        if self._socket is None:
            return None
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                message = self._socket.receive(deadline)
            except socket.timeout:
                if self._socket.has_incomplete_message:
                    raise ConnectionError(
                        "Timed out while receiving an incomplete WebSocket message"
                    )
                return None
            if isinstance(message, dict) and predicate(message):
                return message
        return None

    def wait_for_event(self, predicate=None, timeout=None):
        def matches(message):
            method = message.get("method")
            params = message.get("params")
            return (
                message.get("jsonrpc") == "2.0"
                and "id" not in message
                and isinstance(method, str)
                and method == f"{self.listener_id}.{self.event_name}"
                and isinstance(params, dict)
                and (predicate is None or predicate(params))
            )
        message = self._receive_until(matches, self.timeout if timeout is None else timeout)
        if message is not None:
            log_info(f"WebSocket notification: {json.dumps(message)}")
        return message["params"] if message else None

    def close(self):
        if self._socket is not None:
            try:
                self._socket.close()
            finally:
                self._socket = None
