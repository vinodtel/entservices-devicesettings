"""
/**
 * @file TCID10_InvalidEdidConfiguration.py
 * @testcase TCID10_InvalidEdidConfiguration
 * @brief Reject EDID YAML containing a byte outside the 0..255 range.
 * @expected_result No HTTP acknowledgement or explicit HTTP 4xx; the EDID baseline remains unchanged.
 * @failure_criteria Any other HTTP status, transport failure, or changed/unreadable EDID.
 */
"""

import time

from utils import (
    SKIPPED, StimulusUnavailable, log_error, log_info,
    log_success, log_warning, log_with_timing,
)
from DSDisplay_Helpers import (
    CaseFailure, Unavailable, reject_invalid_vcomponent_configuration,
)


def run_test():
    start_time = time.perf_counter()
    log_info("Running TCID10_InvalidEdidConfiguration")
    try:
        reject_invalid_vcomponent_configuration(
            "hdmioutput_invalid_edid_read.yaml",
        )
    except (Unavailable, StimulusUnavailable) as exc:
        log_warning(f"TCID10_InvalidEdidConfiguration Skipped: {exc}")
        return SKIPPED
    except CaseFailure as exc:
        log_error(f"TCID10_InvalidEdidConfiguration Failed: {exc}")
        return False
    elapsed_time = time.perf_counter() - start_time
    log_success(log_with_timing(
        "TCID10_InvalidEdidConfiguration Passed (EDID baseline preserved)",
        elapsed_time,
    ))
    return True
