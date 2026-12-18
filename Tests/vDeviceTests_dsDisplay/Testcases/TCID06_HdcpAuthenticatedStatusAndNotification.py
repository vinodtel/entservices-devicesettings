"""
/**
 * @file TCID06_HdcpAuthenticatedStatusAndNotification.py
 * @testcase TCID06_HdcpAuthenticatedStatusAndNotification
 * @brief Exercise the HDMI Output HDCP callback path and validate the mapped HdcpProfile API.
 * @json_rpc_plugins org.rdk.HdcpProfile: register onDisplayConnectionChanged and
 *   getHDCPStatus. org.rdk.DisplaySettings: readEDID during baseline setup.
 * @precondition DeviceSettings, HdcpProfile and DisplaySettings are active; the approved HDMI
 *   Output hotplug, EDID and HDCP YAML files are available.
 * @details
 *   1. Establish connected=true and exact EDID readback using the approved YAML files.
 *   2. Register for org.rdk.HdcpProfile.onDisplayConnectionChanged.
 *   3. Post hdmioutput_hdcp_status.yaml with AUTHENTICATED/VERSION_2_X.
 *   4. Validate the notification's nested HDCPStatus object.
 *   5. Call getHDCPStatus and require the same authenticated HDCP 2.2 state.
 * @api_mapping HDMI Output onHdcpStatus -> dDisplayAIDLImpl::OnHDCPStatusChanged ->
 *   ToDsHdcpStatus -> DeviceSettings HDCP callback; org.rdk.HdcpProfile.getHDCPStatus and
 *   org.rdk.HdcpProfile.onDisplayConnectionChanged provide mapped client-visible evidence.
 * @expected_result Notification method:
 *   ID_TCID06_hdcp.onDisplayConnectionChanged with params.HDCPStatus containing connected,
 *   compliant and enabled true, integer hdcpReason, and 2.2 protocol versions.
 *   getHDCPStatus returns result.success=true and the same authenticated fields.
 * @pass_criteria Approved HDCP stimulus is dispatched, the matching notification arrives, and
 *   getHDCPStatus confirms authenticated HDCP 2.2.
 * @failure_criteria Baseline, registration or stimulus transport fails; notification times out
 *   or has invalid fields; getHDCPStatus fails or disagrees with the expected state.
 * @coverage_note HdcpProfile also subscribes to the DeviceSettings VideoPort HDCP notification.
 *   The mapped event proves downstream HDCP handling but does not uniquely attribute the event
 *   to Display; target logs should show dDisplayAIDLImpl::OnHDCPStatusChanged for direct trace.
 * @cleanup Close the WebSocket listener. The allocated-vDevice remains at the approved
 *   connected/EDID/AUTHENTICATED baseline because no approved prior-state restore exists.
 */
"""

import time

from utils import (
    SKIPPED,
    StimulusUnavailable,
    log_error,
    log_info,
    log_success,
    log_warning,
    log_with_timing,
)
from DSDisplay_Helpers import (
    CaseFailure,
    Unavailable,
    capture_edid_baseline,
    current_hdcp_status,
    expect_authenticated_hdcp_event,
    hdcp,
    hdcp_profile_listener,
)


def run_test():
    start_time = time.perf_counter()
    connection = None
    try:
        capture_edid_baseline()
        log_info("Register for HdcpProfile onDisplayConnectionChanged (TCID06)")
        connection = hdcp_profile_listener("TCID06")

        log_info("Post approved HDMI Output HDCP AUTHENTICATED/VERSION_2_X stimulus")
        hdcp(verify_by_event=True)
        event_status = expect_authenticated_hdcp_event(connection)
        query_status = current_hdcp_status()
        if query_status != event_status:
            raise CaseFailure(
                "getHDCPStatus does not match onDisplayConnectionChanged: "
                f"event={event_status}, query={query_status}"
            )
    except (Unavailable, StimulusUnavailable) as exc:
        log_warning(f"TCID06_HdcpAuthenticatedStatusAndNotification Skipped: {exc}")
        return SKIPPED
    except CaseFailure as exc:
        log_error(f"TCID06_HdcpAuthenticatedStatusAndNotification Failed: {exc}")
        return False
    finally:
        if connection is not None:
            connection.close()

    elapsed_time = time.perf_counter() - start_time
    log_success(log_with_timing(
        "TCID06_HdcpAuthenticatedStatusAndNotification Passed",
        elapsed_time,
    ))
    return True
