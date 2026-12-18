"""
/**
 * @file TCID02_DisplayAspectRatio.py
 * @testcase TCID02_DisplayAspectRatio
 * @brief Query the current aspect ratio using the workbook's mapped JSON-RPC.
 * @json_rpc_plugins org.rdk.DisplaySettings: getDisplayAspectRatio.
 * @precondition HDMI0 available with an established current video mode.
 * @details Post the supplied hdmioutput_hotplug_state.yaml unchanged to RAFT,
 *          then query the middleware's current aspect. Do not change resolution
 *          or inject EDID/VIC properties.
 * @api_mapping DSDisplay API mapping.xlsx, row 5: getDisplayAspectRatio ->
 *              GetDisplayAspectRatio -> IHDMIOutput.getProperty(VIC).
 * @expected_result result.success=true and either ("4x3", 0) or ("16x9", 1)
 *                  in aspectRatio/aspectRatioValue.
 * @pass_criteria Valid matching JSON-RPC envelope and a consistent string/integer pair.
 * @failure_criteria Error, missing fields, invalid aspect, inconsistent enum or boolean enum.
 * @cleanup Leave the supplied connected=true baseline; the current video mode is not modified.
 * @dependencies DSDisplay_Curl.py, DSDisplay_Helpers.py, utils.py, SuiteManager.py
 */
"""

import time
from utils import (
    SKIPPED, StimulusUnavailable, log_error, log_info,
    log_success, log_warning, log_with_timing,
)
from DSDisplay_Helpers import CaseFailure, Unavailable, aspect, hotplug


def run_test():
    start_time = time.perf_counter()
    try:
        log_info("Step 1: send the supplied HDMI Output hotplug connection YAML to RAFT")
        hotplug()
        log_info("Step 2: getDisplayAspectRatio for the current HDMI0 mode")
        aspect(expected=None)
    except (Unavailable, StimulusUnavailable) as exc:
        log_warning(f"TCID02_DisplayAspectRatio Skipped: {exc}")
        return SKIPPED
    except CaseFailure as exc:
        log_error(f"TCID02_DisplayAspectRatio Failed: {exc}")
        return False
    elapsed_time = time.perf_counter() - start_time
    log_success(log_with_timing("TCID02_DisplayAspectRatio Passed", elapsed_time))
    return True
