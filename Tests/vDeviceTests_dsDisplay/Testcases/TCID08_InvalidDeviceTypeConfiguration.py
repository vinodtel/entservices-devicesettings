"""
/**
 * @file TCID08_InvalidDeviceTypeConfiguration.py
 * @testcase TCID08_InvalidDeviceTypeConfiguration
 * @brief Reject a YAML configuration with an invalid HDMI Output component key.
 * @expected_result No HTTP acknowledgement or explicit HTTP 4xx; EDID baseline remains unchanged.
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
    log_info("Running TCID08_InvalidDeviceTypeConfiguration")
    try:
        reject_invalid_vcomponent_configuration(
            "hdmioutput_invalid_device_type.yaml",
        )
    except (Unavailable, StimulusUnavailable) as exc:
        log_warning(f"TCID08_InvalidDeviceTypeConfiguration Skipped: {exc}")
        return SKIPPED
    except CaseFailure as exc:
        log_error(f"TCID08_InvalidDeviceTypeConfiguration Failed: {exc}")
        return False
    elapsed_time = time.perf_counter() - start_time
    log_success(log_with_timing(
        "TCID08_InvalidDeviceTypeConfiguration Passed (EDID baseline preserved)",
        elapsed_time,
    ))
    return True
