"""
/**
 * @file TCID05_DisplaySettingsRestartEdidRecovery.py
 * @testcase TCID05_DisplaySettingsRestartEdidRecovery
 * @brief Verify the DisplaySettings client can reacquire the existing DeviceSettings EDID.
 * @details Establish EDID, restart only DisplaySettings, and read the same bytes without reinjection.
 * @expected_result The post-restart read exactly matches the pre-restart EDID.
 */
"""

import time
from utils import (
    SKIPPED, StimulusUnavailable, log_error, log_info,
    log_success, log_warning, log_with_timing,
)
from DSDisplay_Helpers import (
    CaseFailure, Unavailable, capture_edid_baseline, read_edid,
    restart_display_settings_client,
)


def run_test():
    start_time = time.perf_counter()
    log_info("Running TCID05_DisplaySettingsRestartEdidRecovery")
    try:
        baseline = capture_edid_baseline()
        read_edid(baseline)
        restart_display_settings_client()
        read_edid(baseline)
    except (Unavailable, StimulusUnavailable) as exc:
        log_warning(f"TCID05_DisplaySettingsRestartEdidRecovery Skipped: {exc}")
        return SKIPPED
    except CaseFailure as exc:
        log_error(f"TCID05_DisplaySettingsRestartEdidRecovery Failed: {exc}")
        return False
    elapsed_time = time.perf_counter() - start_time
    log_success(log_with_timing(
        "TCID05_DisplaySettingsRestartEdidRecovery Passed", elapsed_time,
    ))
    return True
