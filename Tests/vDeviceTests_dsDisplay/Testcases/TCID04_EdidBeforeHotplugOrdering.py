"""
/**
 * @file TCID04_EdidBeforeHotplugOrdering.py
 * @testcase TCID04_EdidBeforeHotplugOrdering
 * @brief Verify EDID delivered before connected hotplug becomes readable afterward.
 * @details Post the approved EDID without readback polling, then post hotplug and poll exact bytes.
 * @expected_result readEDID returns the approved EDID after the connected stimulus.
 */
"""

import time
from utils import (
    SKIPPED, StimulusUnavailable, log_error, log_info,
    log_success, log_warning, log_with_timing,
)
from DSDisplay_Helpers import (
    CaseFailure, Unavailable, hotplug, post_edid_configuration, read_edid, wait_for_edid,
)


def run_test():
    start_time = time.perf_counter()
    log_info("Running TCID04_EdidBeforeHotplugOrdering")
    try:
        expected = post_edid_configuration()
        hotplug()
        wait_for_edid(expected)
        read_edid(expected)
    except (Unavailable, StimulusUnavailable) as exc:
        log_warning(f"TCID04_EdidBeforeHotplugOrdering Skipped: {exc}")
        return SKIPPED
    except CaseFailure as exc:
        log_error(f"TCID04_EdidBeforeHotplugOrdering Failed: {exc}")
        return False
    elapsed_time = time.perf_counter() - start_time
    log_success(log_with_timing("TCID04_EdidBeforeHotplugOrdering Passed", elapsed_time))
    return True
