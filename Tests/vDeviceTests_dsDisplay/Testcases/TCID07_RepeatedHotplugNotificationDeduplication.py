"""
/**
 * @file TCID07_RepeatedHotplugNotificationDeduplication.py
 * @testcase TCID07_RepeatedHotplugNotificationDeduplication
 * @brief Verify repeated connected hotplug does not replay an unchanged connection notification.
 * @precondition The connected baseline is established before listener registration.
 * @details
 *   1. Establish connected HDMI0 and EDID.
 *   2. Register a listener and drain it.
 *   3. Post connected=true twice and require a quiet event window after each.
 *   4. Verify EDID is still readable.
 * @expected_result No duplicate connected/disconnected event and unchanged EDID.
 * @dependencies DSDisplay_Curl.py, DSDisplay_Helpers.py, utils.py, SuiteManager.py
 */
"""

import time
from utils import (
    SKIPPED, StimulusUnavailable, log_error, log_info,
    log_success, log_warning, log_with_timing,
)
from DSDisplay_Helpers import (
    CaseFailure, Unavailable, capture_edid_baseline, expect_quiet, hotplug, listener,
    read_edid,
)


def run_test():
    start_time = time.perf_counter()
    log_info("Running TCID07_RepeatedHotplugNotificationDeduplication")
    try:
        baseline = capture_edid_baseline()
        connection = listener("TCID07")
        try:
            expect_quiet(connection, seconds=0.5)
            for _ in range(2):
                hotplug()
                expect_quiet(connection)
            read_edid(baseline)
        finally:
            connection.close()
    except (Unavailable, StimulusUnavailable) as exc:
        log_warning(f"TCID07_RepeatedHotplugNotificationDeduplication Skipped: {exc}")
        return SKIPPED
    except CaseFailure as exc:
        log_error(f"TCID07_RepeatedHotplugNotificationDeduplication Failed: {exc}")
        return False
    elapsed_time = time.perf_counter() - start_time
    log_success(log_with_timing(
        "TCID07_RepeatedHotplugNotificationDeduplication Passed", elapsed_time,
    ))
    return True
