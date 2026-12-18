"""
/**
 * @file TCID04_ConnectedDeviceRepeaterQuery.py
 * @testcase TCID04_ConnectedDeviceRepeaterQuery
 * @brief Exercise parsed EDID through the repeater query.
 * @json_rpc_plugins `org.rdk.DisplaySettings`: readEDID and isConnectedDeviceRepeater.
 * @precondition Connected default port resolves to HDMI0; valid EDID A available.
 * @details
 *   1. Deliver A, then send REPEATER.
 *   2. Verify Display `GetDisplay` and successful `GetDisplayEdid` in the trace.
 *   3. Check `HdcpRepeater` is boolean and false.
 * @api_mapping REPEATER -> `GetDisplay -> GetDisplayEdid` -> cached `onEDID` bytes parsed in
 *   Display.
 * @expected_result `{"jsonrpc":"2.0","id":1,"result":{"HdcpRepeater":false,"success":true}}` for
 *   the current implementation.
 * @pass_criteria `result` matches `{"HdcpRepeater":false,"success":true}` with actual boolean
 *   fields; trace confirms successful `GetDisplayEdid` parsing.
 * @failure_criteria GLOBAL_RESPONSE_FAILURE; REJECT, `{"HdcpRepeater":true,"success":true}`, or
 *   string/numeric repeater value. Identical-looking REPEATER_OK with an underlying parser failure
 *   or wrong backend also fails this positive case.
 * @cleanup None beyond common teardown.
 * @dependencies DSDisplay_Curl.py, DSDisplay_Helpers.py, utils.py, SuiteManager.py
 */
"""

import time
from utils import (
    SKIPPED, StimulusUnavailable, log_error, log_info,
    log_success, log_warning, log_with_timing,
)
from DSDisplay_Helpers import (
    CaseFailure, Unavailable, capture_edid_baseline, repeater,
)


def run_test():
    start_time = time.perf_counter()
    log_info("Running TCID04_ConnectedDeviceRepeaterQuery")
    try:
        capture_edid_baseline()
        repeater()
    except (Unavailable, StimulusUnavailable) as exc:
        log_warning(f"TCID04_ConnectedDeviceRepeaterQuery Skipped: {exc}")
        return SKIPPED
    except CaseFailure as exc:
        log_error(f"TCID04_ConnectedDeviceRepeaterQuery Failed: {exc}")
        return False
    elapsed_time = time.perf_counter() - start_time
    log_success(log_with_timing("TCID04_ConnectedDeviceRepeaterQuery Passed", elapsed_time))
    return True
