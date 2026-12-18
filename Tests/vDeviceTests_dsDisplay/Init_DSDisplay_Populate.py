"""Verify DisplaySettings is reachable before a testcase runs.

The HDMI Output stimulus binding and fixture EDID belong to the testcase's
output helper. This module does not fabricate a virtual-display baseline.
"""

from DSDisplay_Curl import read_edid
from DSDisplay_Helpers import edid_bytes, envelope
from utils import log_error, log_info, log_warning, send_curl_command


def run_test():
    response = send_curl_command(read_edid())
    body = envelope(response)
    if body is None or "result" not in body or edid_bytes(response) is None:
        log_error(f"DisplaySettings readEDID baseline probe failed: {response!r}")
        return False
    data = edid_bytes(response)
    if data == b"unknown":
        log_warning("No sink EDID yet: case must inject and verify its own output fixture")
    else:
        log_info(f"DisplaySettings baseline EDID available ({len(data)} bytes)")
    return True
