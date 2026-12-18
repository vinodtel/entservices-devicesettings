"""
/**
 * @file TCID01_DisplayInitializationAndDiscovery.py
 * @testcase TCID01_DisplayInitializationAndDiscovery
 * @brief Verify Display startup and acquire a usable HDMI display.
 * @json_rpc_plugins Thunder Controller: ACTIVATE/DEACTIVATE targeting `org.rdk.DeviceSettings` and
 *   `org.rdk.DisplaySettings`; `org.rdk.DisplaySettings`: READ_EDID and ASPECT.
 * @precondition HDMI Output/Panel services available; output session free; trace starts before the
 *   DS Display backend is created.
 * @details
 *   1. Activate DeviceSettings, then DisplaySettings; verify backend construction rather than only
 *     plugin activation.
 *   2. Capture output discovery/open and listener registration; establish EDID A using the baseline
 *     stimulus.
 *   3. Send READ_EDID and ASPECT.
 * @api_mapping Backend creation -> `InitialiseHAL/OpenDevice` -> panel `getFactoryInterface`,
 *   manager `getHDMIOutputIds/getHDMIOutput`, output `registerEventListener/open/getState`,
 *   controller `start` when READY.
 * @expected_result Lifecycle calls return FRAMEWORK_ACK. READ_EDID:
 *   `{"jsonrpc":"2.0","id":1,"result":{"EDID":"<base64(A)>","success":true}}`. ASPECT:
 *   `{"jsonrpc":"2.0","id":1,"result":{"aspectRatio":"16x9","aspectRatioValue":1,"success":true}}`.
 *   Non-JSON: output IDs enumerated, state listener registered before start, controller listener
 *   supplied to open.
 * @pass_criteria Each lifecycle response has the successful target ACK; query results match
 *   `{"EDID":"<base64(A)>","success":true}` and
 *   `{"aspectRatio":"16x9","aspectRatioValue":1,"success":true}`, with exact decoded A. Expected
 *   startup calls also recorded.
 * @failure_criteria GLOBAL_RESPONSE_FAILURE; READ_EDID instead returns
 *   `{"EDID":"dW5rbm93bg","success":true}` or wrong bytes; ASPECT returns REJECT or a different
 *   aspect/value. Missing startup call, legacy backend, or wrong output association also fails even
 *   if JSON looks successful.
 * @cleanup Normal reverse-order suite teardown. Do not require an initial JSON event: startup
 *   callbacks may precede client registration.
 * @dependencies DSDisplay_Curl.py, DSDisplay_Helpers.py, utils.py, SuiteManager.py
 */
"""

import time
from utils import (
    SKIPPED, StimulusUnavailable, log_error, log_info,
    log_success, log_warning, log_with_timing,
)
from DSDisplay_Helpers import (
    CaseFailure, Unavailable, aspect, capture_edid_baseline,
)


def run_test():
    start_time = time.perf_counter()
    log_info("Running TCID01_DisplayInitializationAndDiscovery")
    try:
        capture_edid_baseline()
        aspect()
    except (Unavailable, StimulusUnavailable) as exc:
        log_warning(f"TCID01_DisplayInitializationAndDiscovery Skipped: {exc}")
        return SKIPPED
    except CaseFailure as exc:
        log_error(f"TCID01_DisplayInitializationAndDiscovery Failed: {exc}")
        return False
    elapsed_time = time.perf_counter() - start_time
    log_success(log_with_timing("TCID01_DisplayInitializationAndDiscovery Passed", elapsed_time))
    return True
