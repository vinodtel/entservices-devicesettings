"""Strict DS Display JSON-RPC response parsing helpers."""

import base64
import binascii
import json
import math
import os
from pathlib import Path
import re
import time

import DSDisplay_Curl as DSDisplayApis
from utils import (
    HDMIOUT_CMD_BASE, HDMIOUT_OUTPUT_PORT, JsonRpcEventListener, StimulusUnavailable,
    PLUGIN_INIT_WAIT,
    JSONRPC_REQUEST_TIMEOUT, VCOMPONENT_NO_HTTP_ACK,
    activate_plugin, deactivate_plugin,
    log_info, log_success, log_warning, send_curl_command,
    send_invalid_vcomponent_command,
    send_vcomponent_negative_payload,
    send_vcomponent_command, send_vcomponent_payload,
)


def envelope(response, expected_id=42):
    """Return a valid response envelope, or None for transport/protocol failures."""
    if not isinstance(response, str):
        return None
    try:
        body = json.loads(response)
    except (ValueError, TypeError):
        return None
    if not isinstance(body, dict) or body.get("jsonrpc") != "2.0":
        return None
    response_id = body.get("id")
    if (type(response_id) is not type(expected_id) or response_id != expected_id
            or ("result" in body) == ("error" in body)):
        return None
    if "error" in body:
        error = body["error"]
        if (not isinstance(error, dict) or type(error.get("code")) is not int
                or not isinstance(error.get("message"), str)):
            return None
    return body


def result_success(response, expected_id=42):
    body = envelope(response, expected_id)
    result = body.get("result") if body else None
    return isinstance(result, dict) and result.get("success") is True


def result_rejected(response, expected_id=42):
    """Only explicit protocol-valid rejection counts; timeouts never do."""
    body = envelope(response, expected_id)
    if body is None:
        return False
    if "error" in body:
        return True
    result = body["result"]
    return isinstance(result, dict) and result.get("success") is False


def edid_bytes(response, expected_id=42):
    body = envelope(response, expected_id)
    result = body.get("result") if body else None
    if not isinstance(result, dict) or result.get("success") is not True:
        return None
    encoded = result.get("EDID")
    if not isinstance(encoded, str):
        return None
    try:
        return base64.b64decode(encoded + "=" * (-len(encoded) % 4), validate=True)
    except (binascii.Error, ValueError):
        return None


def aspect_result(response, expected_id=42):
    """Return (aspectRatio, aspectRatioValue) only for a consistent typed pair."""
    body = envelope(response, expected_id)
    result = body.get("result") if body else None
    if not isinstance(result, dict) or result.get("success") is not True:
        return None
    name, value = result.get("aspectRatio"), result.get("aspectRatioValue")
    if type(value) is not int or (name, value) not in (("4x3", 0), ("16x9", 1)):
        return None
    return name, value


def repeater_result(response, expected_id=42):
    body = envelope(response, expected_id)
    result = body.get("result") if body else None
    if not isinstance(result, dict) or result.get("success") is not True:
        return None
    value = result.get("HdcpRepeater")
    return value if type(value) is bool else None


def _post(yaml_name, verify_by_readback=False, verify_by_event=False):
    check(HDMIOUT_OUTPUT_PORT == 0,
          "The supplied RAFT configurations select port 0; port overrides are unsupported")
    path = Path(HDMIOUT_CMD_BASE) / yaml_name
    log_info(f"Sending approved RAFT HDMI Output configuration unchanged: {path}")
    status, body = send_vcomponent_command(path)
    log_warning(f"RAFT {yaml_name} acknowledgement: HTTP {status}: {body}")
    if status == VCOMPONENT_NO_HTTP_ACK and verify_by_event:
        log_warning(
            f"{yaml_name}: no HTTP acknowledgement; the expected downstream event "
            "must verify delivery"
        )
        return body
    if status == VCOMPONENT_NO_HTTP_ACK and verify_by_readback:
        log_warning(
            f"{yaml_name}: no HTTP acknowledgement; continuing the EDID setup sequence "
            "only to verify its result through readEDID; this is not a successful stimulus assertion"
        )
        return body
    if status == VCOMPONENT_NO_HTTP_ACK:
        raise StimulusUnavailable(
            f"RAFT HDMI Output {yaml_name} returned no HTTP acknowledgement and this "
            "scenario has no downstream evidence to verify delivery"
        )
    if not 200 <= status < 300:
        raise CaseFailure(f"RAFT HDMI Output {yaml_name} failed: HTTP {status}: {body}")
    return body


def _post_payload(command, params, verify_by_readback=False, verify_by_event=False):
    status, body = send_vcomponent_payload(
        command, {"port": HDMIOUT_OUTPUT_PORT, **params},
    )
    log_warning(f"RAFT {command} acknowledgement: HTTP {status}: {body}")
    if status == VCOMPONENT_NO_HTTP_ACK and verify_by_event:
        log_warning(
            f"{command}: no HTTP acknowledgement; the expected downstream event "
            "must verify delivery"
        )
        return body
    if status == VCOMPONENT_NO_HTTP_ACK and verify_by_readback:
        log_warning(
            f"{command}: no HTTP acknowledgement; verifying the result through readback"
        )
        return body
    if status == VCOMPONENT_NO_HTTP_ACK:
        raise StimulusUnavailable(
            f"RAFT HDMI Output {command} returned no HTTP acknowledgement and this "
            "scenario has no downstream evidence to verify delivery"
        )
    if not 200 <= status < 300:
        raise CaseFailure(f"RAFT HDMI Output {command} failed: HTTP {status}: {body}")
    return body


def hotplug(connected=True, verify_by_event=False, verify_by_readback=False):
    if connected:
        return _post(
            "hdmioutput_hotplug_state.yaml",
            verify_by_event=verify_by_event,
            verify_by_readback=verify_by_readback,
        )
    return _post_payload(
        "hotplug_state", {"connected": False},
        verify_by_event=verify_by_event,
        verify_by_readback=verify_by_readback,
    )


def edid(data):
    data = bytes(data)
    body = _post_payload("edid_read", {"data": list(data)}, verify_by_readback=True)
    expected = data.ljust(256, b"\x00") if len(data) <= 256 else UNKNOWN
    wait_for_edid(expected)
    return body


def inject_fixture_edid(data):
    return edid(data)


def load_edid_configuration():
    path = Path(HDMIOUT_CMD_BASE) / "hdmioutput_edid_read.yaml"
    try:
        source = path.read_text(encoding="utf-8")
    except (OSError, UnicodeError) as exc:
        raise CaseFailure(f"Cannot read EDID YAML {path}: {exc}") from exc
    # Read only the supplied command's fixed layout, not arbitrary YAML syntax.
    source = "\n".join(line.split("#", 1)[0].rstrip() for line in source.splitlines()
                       if line.split("#", 1)[0].strip())
    match = re.fullmatch(
        r"hdmioutput:\n"
        r"  command: *edid_read\n"
        r"(?:  description: *[^\n]*\n)?"
        r"  params:\n"
        r"    port: *([0-9]+)\n"
        r"    data: *\[([^\[\]]*)\]\s*",
        source,
    )
    check(match is not None,
          f"{path}: unsupported EDID configuration format; expected the supplied "
          "hdmioutput/edid_read layout with an integer port and bracketed byte list")
    values = match.group(2).strip()
    check(re.fullmatch(
        r"(?:0[xX][0-9a-fA-F]+|[0-9]+)"
        r"(?:\s*,\s*(?:0[xX][0-9a-fA-F]+|[0-9]+))*\s*,?", values
    ) is not None, f"{path}: data must be a nonempty list of decimal or hex integer bytes")
    data = [int(value.strip(), 16 if value.strip().lower().startswith("0x") else 10)
            for value in values.rstrip(",").split(",")]
    check(all(0 <= value <= 255 for value in data),
          f"{path}: data values must be in the range 0..255")
    return int(match.group(1)), bytes(data)


def post_edid_configuration():
    port, data = load_edid_configuration()
    check(port == HDMIOUT_OUTPUT_PORT,
          f"Supplied EDID YAML port {port} differs from configured output port "
          f"{HDMIOUT_OUTPUT_PORT}; RAFT payload overrides are unsupported")
    _post("hdmioutput_edid_read.yaml", verify_by_readback=True)
    expected = data.ljust(256, b"\x00") if len(data) <= 256 else UNKNOWN
    return expected


def send_edid_configuration():
    expected = post_edid_configuration()
    wait_for_edid(expected)
    return expected


def hdcp(status=None, version=None, verify_by_event=False):
    if status is None and version is None:
        return _post(
            "hdmioutput_hdcp_status.yaml",
            verify_by_event=verify_by_event,
        )
    check(status is not None and version is not None,
          "HDCP status and version must both be provided for a variant")
    return _post_payload(
        "hdcp_status",
        {"status": status, "version": version},
        verify_by_event=verify_by_event,
    )


def frame_rate_changed():
    return _post("hdmioutput_frame_rate_changed.yaml")


def require_verified(feature):
    raise StimulusUnavailable(
        f"HDMI Output vComponent has no verified {feature} command/readback; "
        "cannot execute this scenario as an L3 test"
    )


DISPLAY = DSDisplayApis.DISPLAY

EVENT = "connectedVideoDisplaysUpdated"
HDCP_PROFILE = "org.rdk.HdcpProfile"
HDCP_EVENT = "onDisplayConnectionChanged"

EVENT_TIMEOUT = float(os.environ.get("DSDISPLAY_EVENT_TIMEOUT", "8"))
EDID_TIMEOUT = float(os.environ.get("DSDISPLAY_EDID_TIMEOUT", "20"))

if EVENT_TIMEOUT <= 0:
    raise ValueError("Event timeout must be greater than zero")
if EDID_TIMEOUT <= 0:
    raise ValueError("EDID timeout must be greater than zero")

UNKNOWN = b"unknown"


class CaseFailure(AssertionError):
    pass


class Unavailable(RuntimeError):
    pass


def check(condition, message):
    if not condition:
        raise CaseFailure(message)


def expect_vcomponent_rejection(yaml_name):
    """Require an explicit HTTP client error for an invalid raw YAML fixture."""
    status, body = send_invalid_vcomponent_command(yaml_name)
    check(400 <= status < 500,
          f"{yaml_name}: expected HTTP 4xx rejection, got HTTP {status}: {body}")
    return status, body


def rpc(method, params=None, timeout=None):
    timeout = JSONRPC_REQUEST_TIMEOUT if timeout is None else timeout
    log_info(f"JSON-RPC request: {method}, params={params!r}")
    response = send_curl_command(DSDisplayApis.raw_display(
        method, params, timeout=timeout, request_id=1,
    ))
    log_warning(f"JSON-RPC response: {response}")
    body = envelope(response, expected_id=1)
    check(body is not None, f"{method}: invalid JSON-RPC response: {response!r}")
    return body


def result(method, params=None, timeout=None):
    response = rpc(method, params, timeout)
    check("error" not in response, f"{method}: {response}")
    value = response["result"]
    check(isinstance(value, dict) and value.get("success") is True,
          f"{method}: expected result.success=true, got {response}")
    return value


def expect_rejected(method, params=None):
    response = rpc(method, params)
    if "error" not in response:
        value = response["result"]
        check(isinstance(value, dict) and value.get("success") is False,
              f"{method}: expected explicit rejection, got {response}")
    return response


def decode_edid(value):
    check(isinstance(value, str), f"EDID must be a base64 string: {value!r}")
    try:
        return base64.b64decode(value + "=" * (-len(value) % 4), validate=True)
    except (ValueError, binascii.Error) as exc:
        raise CaseFailure(f"invalid EDID base64: {exc}") from exc


def read_edid(expected, timeout=None):
    response = result(f"{DISPLAY}.readEDID", timeout=timeout)
    actual = decode_edid(response.get("EDID"))
    check(actual == expected, f"EDID mismatch: expected {len(expected)} bytes, got {len(actual)}: {actual[:24].hex()}")
    return actual


def wait_for_edid(expected, timeout=EDID_TIMEOUT):
    check(math.isfinite(timeout) and timeout > 0,
          "EDID response timeout must be finite and positive")
    deadline = time.monotonic() + timeout
    actual = None
    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        response = result(
            f"{DISPLAY}.readEDID",
            timeout=min(JSONRPC_REQUEST_TIMEOUT, remaining),
        )
        actual = decode_edid(response.get("EDID"))
        if actual == expected and time.monotonic() <= deadline:
            log_success(f"RAFT EDID response verified: {len(actual)} decoded bytes")
            return actual
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        time.sleep(min(0.1, remaining))
    raise CaseFailure(
        f"After posting the EDID configuration, DisplaySettings did not return "
        f"the expected {len(expected)} bytes within {timeout}s; "
        f"last decoded response: {actual!r}"
    )


def capture_edid_baseline():
    port, configured = load_edid_configuration()
    check(port == HDMIOUT_OUTPUT_PORT,
          "The normal EDID YAML port must match DSDISPLAY_OUTPUT_PORT")
    check(len(configured) == 256,
          "The normal EDID YAML must contain 256 bytes for these suite baselines")
    log_info(
        "Establishing the allocated-vDevice baseline using only the supplied "
        "hotplug and EDID YAMLs; no arbitrary previous state will be re-injected"
    )
    hotplug(verify_by_readback=True)
    return send_edid_configuration()


def current_edid():
    response = result(f"{DISPLAY}.readEDID")
    data = decode_edid(response.get("EDID"))
    if data == UNKNOWN:
        raise Unavailable("connected sink did not provide EDID; readEDID returned 'unknown'")
    check(len(data) == 256, f"unexpected DisplaySettings EDID buffer length: {len(data)}")
    return data


def repeater():
    response = result(f"{DISPLAY}.isConnectedDeviceRepeater")
    check(response.get("HdcpRepeater") is False, f"unexpected repeater result: {response}")
    return response


def aspect(expected="16x9", video_display="HDMI0", omit_params=False):
    params = None if omit_params else ({} if video_display is None else {"videoDisplay": video_display})
    response = result(f"{DISPLAY}.getDisplayAspectRatio", params)
    pair = (response.get("aspectRatio"), response.get("aspectRatioValue"))
    check(type(pair[1]) is int and pair in (("4x3", 0), ("16x9", 1)),
          f"aspect mismatch: {response}")
    if expected is not None:
        check(pair[0] == expected, f"expected aspect {expected}, got {response}")
    return response


def reject_invalid_vcomponent_configuration(yaml_name, verify_aspect=False):
    baseline = capture_edid_baseline()
    previous_aspect = aspect(expected=None) if verify_aspect else None
    status, body = send_invalid_vcomponent_command(yaml_name)
    if status == VCOMPONENT_NO_HTTP_ACK:
        log_warning(
            f"{yaml_name}: endpoint returned no HTTP acknowledgement; "
            "validating state preservation through readback"
        )
    if verify_aspect:
        check(aspect(expected=None) == previous_aspect,
              f"{yaml_name}: invalid configuration changed the display aspect")
    read_edid(baseline)
    check(400 <= status < 500,
           f"{yaml_name}: expected explicit HTTP 4xx rejection, "
          f"got HTTP {status}: {body}")
    return status, body


def reject_invalid_vcomponent_payload(payload, verify_aspect=False):
    baseline_edid = capture_edid_baseline()
    baseline_aspect = aspect(expected=None) if verify_aspect else None
    status, body = send_vcomponent_negative_payload(payload)
    check(
        400 <= status < 500,
        f"Invalid RAFT payload was not rejected with HTTP 4xx: HTTP {status}: {body}",
    )
    check(current_edid() == baseline_edid,
          "Invalid RAFT payload changed the readable EDID")
    if baseline_aspect is not None:
        current_aspect = aspect(expected=None)
        check(
            current_aspect == baseline_aspect,
            f"Invalid RAFT payload changed display aspect: "
            f"{baseline_aspect} -> {current_aspect}",
        )
    return status, body


def listener(case_id):
    connection = JsonRpcEventListener(DISPLAY.rsplit(".", 1)[0], EVENT,
                                      f"ID_{case_id}_display", timeout=EVENT_TIMEOUT)
    check(connection.connect(), f"{case_id}: event subscription failed")
    return connection


def hdcp_profile_listener(case_id):
    connection = JsonRpcEventListener(
        HDCP_PROFILE,
        HDCP_EVENT,
        f"ID_{case_id}_hdcp",
        timeout=EVENT_TIMEOUT,
    )
    check(connection.connect(), f"{case_id}: HDCP event subscription failed")
    return connection


def authenticated_hdcp_status(value, source):
    check(isinstance(value, dict), f"{source}: HDCPStatus must be an object: {value!r}")
    check(value.get("isConnected") is True,
          f"{source}: expected isConnected=true: {value}")
    check(value.get("isHDCPCompliant") is True,
          f"{source}: expected isHDCPCompliant=true: {value}")
    check(value.get("isHDCPEnabled") is True,
          f"{source}: expected isHDCPEnabled=true: {value}")
    check(type(value.get("hdcpReason")) is int,
          f"{source}: hdcpReason must be an integer: {value}")
    for field in (
        "supportedHDCPVersion",
        "receiverHDCPVersion",
        "currentHDCPVersion",
    ):
        check(value.get(field) == "2.2",
              f"{source}: expected {field}='2.2': {value}")
    return value


def expect_authenticated_hdcp_event(connection):
    params = connection.wait_for_event(
        lambda value: isinstance(value.get("HDCPStatus"), dict),
        timeout=EVENT_TIMEOUT,
    )
    check(isinstance(params, dict),
          f"missing {HDCP_EVENT} notification from {HDCP_PROFILE}")
    return authenticated_hdcp_status(
        params.get("HDCPStatus"),
        f"{HDCP_PROFILE}.{HDCP_EVENT}",
    )


def current_hdcp_status():
    response = rpc(f"{HDCP_PROFILE}.getHDCPStatus")
    check("error" not in response, f"{HDCP_PROFILE}.getHDCPStatus: {response}")
    value = response.get("result")
    check(isinstance(value, dict) and value.get("success") is True,
          f"{HDCP_PROFILE}.getHDCPStatus: expected result.success=true: {response}")
    return authenticated_hdcp_status(
        value.get("HDCPStatus"),
        f"{HDCP_PROFILE}.getHDCPStatus",
    )


def expect_event(connection, connected):
    desired = ["HDMI0"] if connected else []
    value = connection.wait_for_event(
        lambda params: params.get("connectedVideoDisplays") == desired,
        timeout=EVENT_TIMEOUT,
    )
    check(isinstance(value, dict) and value.get("connectedVideoDisplays") == desired,
          f"missing connectedVideoDisplaysUpdated {desired}")
    return value


def expect_quiet(connection, seconds=1):
    value = connection.wait_for_event(timeout=seconds)
    check(value is None, f"unexpected Display event: {value}")


def wait_until(predicate, timeout=3, interval=0.1):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if predicate():
            return True
        time.sleep(interval)
    return False


def unavailable_feature(feature):
    try:
        require_verified(feature)
    except StimulusUnavailable as exc:
        raise Unavailable(str(exc)) from exc


def restart_display_settings_client():
    callsign = "org.rdk.DisplaySettings"
    check(deactivate_plugin(callsign), f"failed to deactivate {callsign}")
    time.sleep(PLUGIN_INIT_WAIT)
    check(activate_plugin(callsign), f"failed to activate {callsign}")
    time.sleep(PLUGIN_INIT_WAIT)
