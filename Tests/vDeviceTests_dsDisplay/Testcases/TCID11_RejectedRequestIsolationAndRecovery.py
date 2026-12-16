"""
/**
 * @file TCID11_RejectedRequestIsolationAndRecovery.py
 * @testcase TCID11_RejectedRequestIsolationAndRecovery
 * @brief Verify a rejected Display request emits no event and does not corrupt EDID access.
 * @precondition Healthy baseline; hot-plug listener active; no background mode/state transitions.
 * @details
 *   1. Establish EDID and drain the listener.
 *   2. Reject an invalid display name and verify a quiet event window.
 *   3. Read the original EDID to prove recovery without state mutation.
 * @expected_result Explicit rejection, no event, and unchanged EDID.
 * @dependencies DSDisplay_Curl.py, DSDisplay_Helpers.py, utils.py, SuiteManager.py
 */
"""

import time
from utils import (
    SKIPPED, StimulusUnavailable, log_error, log_info,
    log_success, log_warning, log_with_timing,
)
from DSDisplay_Helpers import (
    CaseFailure, DISPLAY, Unavailable, capture_edid_baseline, expect_quiet,
    expect_rejected, listener, read_edid,
)

INVALID_NAME = "__invalid_display__"


def run_test():
    start_time = time.perf_counter()
    log_info("Running TCID11_RejectedRequestIsolationAndRecovery")
    try:
        baseline = capture_edid_baseline()
        connection = listener("TCID11")
        try:
            expect_quiet(connection, seconds=0.5)
            expect_rejected(f"{DISPLAY}.getDisplayAspectRatio", {"videoDisplay": INVALID_NAME})
            expect_quiet(connection)
            read_edid(baseline)
        finally:
            connection.close()
    except (Unavailable, StimulusUnavailable) as exc:
        log_warning(f"TCID11_RejectedRequestIsolationAndRecovery Skipped: {exc}")
        return SKIPPED
    except CaseFailure as exc:
        log_error(f"TCID11_RejectedRequestIsolationAndRecovery Failed: {exc}")
        return False
    elapsed_time = time.perf_counter() - start_time
    log_success(log_with_timing("TCID11_RejectedRequestIsolationAndRecovery Passed", elapsed_time))
    return True
