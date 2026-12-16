"""
/**
 * @file TCID03_ConnectedDisplayEventDelivery.py
 * @testcase TCID03_ConnectedDisplayEventDelivery.py
 * @brief Validate GAME AVI application through the mapped connection notification.
 * @json_rpc_plugins org.rdk.SystemMode: getState and requestState for device_optimize.
 *   org.rdk.DisplaySettings: register for connectedVideoDisplaysUpdated.
 * @precondition SystemMode exposes device_optimize with video/game states; the original state is restored.
 * @details
 *   1. Read and save the current device_optimize state.
 *   2. Request GAME and poll getState until GAME is confirmed.
 *   3. Register a persistent listener for connectedVideoDisplaysUpdated.
 *   4. Post HDMI Output vComponent disconnect and reconnect stimuli and observe
 *      notifications in order: [], then ["HDMI0"].
 *   5. When available, verify successful AVI setters and AVI property readback.
 *   6. Restore the original device_optimize state.
 * @api_mapping DSDisplay API mapping.xlsx, rows 8/9:
 *   connectedVideoDisplaysUpdated -> Request(currentState) ->
 *   SetAVIContentType / SetAVIScanInformation -> output getProperty / controller setProperty.
 * @expected_result Notification method: ID_TCID03_display.connectedVideoDisplaysUpdated.
 *   params={"connectedVideoDisplays":["HDMI0"]}; no request ID.
 *   Expected non-JSON CONTENT_TYPE=3 and SCAN_INFORMATION=2.
 * @pass_criteria GAME state and the ordered disconnect/reconnect notifications are
 *   confirmed; successful AVI setters and property readback are also verified.
 * @failure_criteria SystemMode request/readback or event registration fails, an event
 *   is missing/timed out or has the wrong payload/order, or the eventual
 *   setter/property values are wrong.
 * @availability The HDMI Output vComponent stimuli must reach the DisplaySettings hotplug
 *   callback. The case remains SKIPPED until AVI setter success and property readback are verifiable.
 * @cleanup Close the listener and restore the original SystemMode state.
 * @dependencies DSDisplay_Curl.py, DSDisplay_Helpers.py, utils.py, SuiteManager.py
 */
"""

import time
from utils import (
    SKIPPED, log_error, log_info,
    log_warning, log_with_timing,
)
from DSDisplay_Helpers import (
    CaseFailure, Unavailable, capture_edid_baseline, check, hotplug, listener, rpc,
)


SYSTEM_MODE = "org.rdk.SystemMode"
DEVICE_OPTIMIZE = "device_optimize"
GAME_STATE = "game"
SYSTEM_MODE_TIMEOUT = 10
SYSTEM_MODE_POLL_INTERVAL = 0.1


def get_device_optimize_state():
    response = rpc(
        f"{SYSTEM_MODE}.getState",
        {"systemMode": DEVICE_OPTIMIZE},
    )
    check("error" not in response, f"SystemMode.getState failed: {response}")
    result = response.get("result")
    check(isinstance(result, dict) and result.get("state") in ("video", "game"),
          f"SystemMode.getState returned an invalid state: {response}")
    return result["state"]


def request_device_optimize_state(state):
    response = rpc(
        f"{SYSTEM_MODE}.requestState",
        {"systemMode": DEVICE_OPTIMIZE, "state": state},
    )
    check("error" not in response and "result" in response and response["result"] is None,
          f"SystemMode.requestState({state}) did not return success/null: {response}")


def wait_for_device_optimize_state(expected):
    deadline = time.monotonic() + SYSTEM_MODE_TIMEOUT
    while True:
        actual = get_device_optimize_state()
        if actual == expected:
            return
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            check(False,
                  f"SystemMode state did not reach {expected!r}; last state was {actual!r}")
        time.sleep(min(SYSTEM_MODE_POLL_INTERVAL, remaining))


def wait_for_display_update(connection, expected_displays, transition_name):
    params = connection.wait_for_event()
    if params is None:
        raise CaseFailure(
            f"Timed out waiting for the {transition_name} connectedVideoDisplaysUpdated "
            "notification; the HDMI Output vComponent hotplug stimulus must reach "
            "DisplaySettings after listener registration"
        )
    actual_displays = params.get("connectedVideoDisplays")
    check(actual_displays == expected_displays,
          f"Expected {transition_name} connectedVideoDisplays={expected_displays}, "
          f"received {params}")
    log_info(f"Received {transition_name} connectedVideoDisplaysUpdated: {actual_displays}")


def run_test():
    original_state = None
    connection = None
    outcome = False
    try:
        capture_edid_baseline()
        original_state = get_device_optimize_state()
        log_info(f"Original SystemMode device_optimize state: {original_state}")
        request_device_optimize_state(GAME_STATE)
        wait_for_device_optimize_state(GAME_STATE)
        log_info("SystemMode device_optimize state verified as GAME")

        log_info("Register for connectedVideoDisplaysUpdated (TCID03)")
        connection = listener("TCID03")
        log_info("Post HDMI Output hotplug disconnect; expect connectedVideoDisplays: []")
        hotplug(connected=False, verify_by_event=True)
        wait_for_display_update(connection, [], "disconnect")
        log_info("Post HDMI Output hotplug reconnect; expect connectedVideoDisplays: ['HDMI0']")
        hotplug(connected=True, verify_by_event=True)
        wait_for_display_update(connection, ["HDMI0"], "reconnect")

        raise Unavailable(
            "GAME mode and the disconnect/reconnect notifications are verified, but successful "
            "GAME AVI setter execution and AVI property readback are not yet verifiable"
        )
    except Unavailable as exc:
        log_warning(f"TCID03_ConnectedDisplayEventDelivery Skipped: {exc}")
        outcome = SKIPPED
    except CaseFailure as exc:
        log_error(f"TCID03_ConnectedDisplayEventDelivery Failed: {exc}")
        outcome = False
    finally:
        if connection is not None:
            try:
                connection.close()
            except Exception as exc:
                log_error(f"TCID03 failed to close event listener: {exc}")
                outcome = False
        if original_state is not None:
            try:
                current_state = get_device_optimize_state()
                if current_state != original_state:
                    request_device_optimize_state(original_state)
                    wait_for_device_optimize_state(original_state)
                log_info(f"Restored SystemMode device_optimize state: {original_state}")
            except CaseFailure as exc:
                log_error(f"TCID03 failed to restore SystemMode state: {exc}")
                outcome = False

    return outcome
