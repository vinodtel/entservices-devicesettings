DS Display L3 vDevice test suite
===============================

Run from this directory:
  python SuiteManager.py devicesettings
  python SuiteManager.py devicesettings --test TCID02_DisplayAspectRatio
  python SuiteManager.py -t devicesettings
  python SuiteManager.py devicesettings --test TCID04_ConnectedDeviceRepeaterQuery --test TCID05_DisplaySettingsRestartEdidRecovery --timing

The runner uses 11 sequential modules as an explicit manifest: TCID01-TCID10.
Missing cases fail
explicitly; the suite does not
import the HDMI Input test harness. Cases return True, False, or SKIPPED.
The SUITES configuration, normalize/resolve/load helpers, per-test lifecycle,
captured output, summary lists and CLI follow the HDMI Input SuiteManager and
the Suite Manager Uniformity Analysis. All selected testcase entrypoints are
imported and validated before any plugin activation or initialization.

Every case activates org.rdk.DeviceSettings, then org.rdk.DisplaySettings,
probes readEDID, runs the test, and deactivates both in reverse order even
after a failure. Cleanup failures fail the case. Set AUTO_ACTIVATE_PLUGINS=0
only when an external manager controls both plugins.
TCID06 additionally activates org.rdk.HdcpProfile after DeviceSettings and
before DisplaySettings.
Controller activation/deactivation helpers use the common 40-second retry
window. There is a configurable initialization wait after each activation.

Configuration: TARGET_HOST (default 127.0.0.1), JSONRPC_PORT (9998),
WPEFRAMEWORK_JSONRPC_URL (full endpoint override), DSDISPLAY_PLUGIN_INIT_WAIT
(seconds, default 6), DSDISPLAY_TRANSPORT_TIMEOUT (seconds, default 15).
JSON-RPC helpers build curl argv lists and expect the caller to invoke
utils.send_curl_command. Response helpers reject malformed envelopes and
unexpected request IDs (default 42). For custom request IDs pass expected_id.
Testcase assertion helpers explicitly use request ID 1 and validate its echo.
utils.JsonRpcEventListener provides a persistent WebSocket receiver.
DSDISPLAY_TIMING_ENABLED enables optional per-test timing; -t/--timing sets it
without overriding caller-selected endpoint, wait or lifecycle settings.

Uniform layout:
  SuiteManager.py              SUITES manifest and common execution contract
  DSDisplay_Curl.py            JSON-RPC curl request builders
  DSDisplay_Helpers.py         Response assertions and shared Display operations
  Init_DSDisplay_Populate.py   Per-test reachability initialization
  utils.py                    Logging, timing, transport, lifecycle and events
  Testcases/TCID*.py           Scenario bodies directly in run_test(), with
                              preconditions, plugin/response criteria and cleanup
  vcomponent_configurations/commands/  HDMI Output command YAML files

Unlike the earlier implementation, there are no scenario-routing modules,
thin TCID forwarding wrappers or separate OutputStimulus transport layer.

Authoritative JSON-RPC / notification mapping
-------------------------------------------
Reference: ../../../DSDisplay API mapping.xlsx, Sheet1.
Testcases retain their TCID names, but use the workbook's three DisplaySettings
query methods and connectedVideoDisplaysUpdated subscription. No standalone
AVI setter JSON-RPC is invented. The former SystemMode requestState and
getCurrentResolution/setCurrentResolution testcase calls have been removed.

Workbook row | Mapped client operation                 | Testcases
  2          | Controller activation / Display init    | 01 and common setup
  3          | Controller deactivation / destruction   | common cleanup
  4          | readEDID -> GetDisplayEdidBytes          | 04-07, 11
  5          | getDisplayAspectRatio                   | 02 and health checks
  6          | readEDID / isConnectedDeviceRepeater     | 01, 04, 05
 12/13       | connectedVideoDisplaysUpdated events    | 03, 07, 08, 11
 14          | onHDCPStatusChanged / protocol callback | 06
 API mapping | HdcpProfile status/event                | 06

Notification registration uses:
  org.rdk.DisplaySettings.1.register
  {"event":"connectedVideoDisplaysUpdated","id":"ID_<TCID>_display"}
Matching notification:
  {"jsonrpc":"2.0","method":"ID_<TCID>_display.connectedVideoDisplaysUpdated",
   "params":{"connectedVideoDisplays":["HDMI0"]}}
STOPPING uses an empty connectedVideoDisplays array. Notifications must not
contain a request ID and must match the registered listener/event route.
TCID06 separately registers:
  org.rdk.HdcpProfile.1.register
  {"event":"onDisplayConnectionChanged","id":"ID_TCID06_hdcp"}
and requires:
  {"jsonrpc":"2.0","method":"ID_TCID06_hdcp.onDisplayConnectionChanged",
   "params":{"HDCPStatus":{"isConnected":true,"isHDCPCompliant":true,
   "isHDCPEnabled":true,"hdcpReason":<integer>,
   "supportedHDCPVersion":"2.2","receiverHDCPVersion":"2.2",
   "currentHDCPVersion":"2.2"}}}
TCID01 opens this WebSocket and validates the registration acknowledgement
before posting the supplied hotplug/EDID configurations. It logs any matching
notification received within DSDISPLAY_EVENT_TIMEOUT, and closes the socket
on every outcome. Registration failure or an invalid connection payload fails.
No notification is logged as an explicit observation warning, not proof of an
event. The supplied hotplug command does not force STARTED/STOPPING, and
registration does not invalidate the plugin's connectivity cache. Existing
aspect assertions and the startup-trace limitation remain unchanged.

Source-qualified details for interpreting the workbook:
  - GetDisplay selects a cached output ID. getHDMIOutputIds/getHDMIOutput occur
    during backend initialization, not on every readEDID/repeater query.
    No unprovided RAFT "query IDs" command is introduced.
  - getDisplayAspectRatio reads the current VIC. Case 02 first posts the supplied
    hdmioutput_hotplug_state.yaml unchanged to RAFT to request connected=true.
    It does not inject EDID/VIC or change resolution, and
    accepts either the consistent ("4x3",0) or ("16x9",1) pair.
    An unacknowledged hotplug POST is not proof of connectivity; success:false
    from the aspect query still fails, and subscription/cache behavior is unchanged.
  - connectedVideoDisplaysUpdated dispatch calls Request(currentState) when
    the environment's DEVICE_OPTIMIZE currentstate is GAME or VIDEO. That
    indirect route invokes both AVI setters, matching rows 8/9.
    The notification contains connectedVideoDisplays ONLY, not scan/content
    values. It is emitted before Request finishes, so receiving it does not
    establish setter completion or successful property application.
  - AVI property reads are on the output; writes are through its controller.
    The AVI setter scenario remains blocked until state/mode controls, trace
    and readback exist.
    Case 03 validates connected-display delivery without claiming AVI setter
    coverage. Case 07 validates duplicate connected-event suppression after an
    established baseline.
  - Row 14 identifies onHDCPStatusChanged for dsDISPLAY_HDCPPROTOCOL_CHANGE.
    DisplaySettings does not expose a JSON HDCP event, so TCID06 uses the
    separately mapped HdcpProfile getHDCPStatus/onDisplayConnectionChanged API.
    HdcpProfile also subscribes to the DeviceSettings VideoPort HDCP callback;
    its event is downstream HDCP evidence but does not uniquely attribute the
    event to Display. Target logs must show
    dDisplayAIDLImpl::OnHDCPStatusChanged for direct Display-path trace.
HDMI Output vComponent:
  HDMIOUT_VCOMPONENT_API_URL (default http://TARGET_HOST:8083/api/postKVP)
  HDMIOUT_VCOMPONENT_PORT (default 8083)
  DSDISPLAY_OUTPUT_PORT (default 0)
  HDMIOUT_CMD_BASE (default local vcomponent_configurations/commands directory)
RAFT dispatch uses the existing vComponent HTTP /api/postKVP endpoint confirmed
for this environment. Set HDMIOUT_VCOMPONENT_API_URL to the RAFT/vComponent
endpoint; WPEFRAMEWORK_JSONRPC_URL remains the separate plugin endpoint.
The verified Milestone4 command names are hotplug_state, edid_read,
hdcp_status, and frame_rate_changed. utils.send_vcomponent_command posts only
the four supplied original YAML files unchanged. Dispatch checks both the
approved filename and configured command directory; no inline-payload API is provided.
It returns (http_status, response_body); transport failure
returns status 0 with a logged reason, never synthetic HTTP success.
Exception: curl 52 with an empty body and HTTP 000 returns the explicit
VCOMPONENT_NO_HTTP_ACK (-52) status. This target behavior also occurs in the
HDMI Input harness. Callers must explicitly opt in to accepting that status
and then require positive evidence for that exact stimulus. Hotplug commands
require an HTTP acknowledgement unless the caller waits for the corresponding
connectedVideoDisplaysUpdated event or exact EDID readback verifies the combined
connected-sink setup. Silence and unchanged pre-existing state are not delivery
evidence. EDID commands may use exact readEDID readback within the configured
deadline. Scenarios with no downstream evidence are skipped when delivery is
unconfirmed rather than reported as product failures.
No HTTP 200 is synthesized. Empty replies do not prove HPD callbacks, state
events, or EDID delivery; unchanged pre-existing EDID alone is not callback
coverage. Other transport failures and HTTP errors still fail immediately.
Frame-rate operations without verifiable results do not accept this status.
TCID06 may accept curl 52 only after the registered HdcpProfile notification
provides downstream evidence for that exact HDCP stimulus.
The supplied hdmioutput_edid_read.yaml is the normal EDID source of truth.
The suite reads expected bytes using Python's standard library and posts the YAML file
unchanged through send_vcomponent_command. No EDID_A generator or hardcoded
normal EDID bytes remain. HDMI Input commands on port 8082 are NOT
used. A successful POST is not proof of callback delivery.
No pip or third-party Python packages are required. The EDID reader supports
the supplied fixed layout: hdmioutput, command: edid_read, optional description,
params, decimal port, and a bracketed list of decimal/hex bytes (including
multiline lists and comments). Other YAML syntax fails explicitly; this is
not a general-purpose YAML parser. The file sent to RAFT is never rewritten.

The supplied configurations select port 0. Port overrides fail explicitly;
the suite does not modify the YAML or synthesize another payload.
Command dispatch logs the configuration, endpoint and HTTP acknowledgement.
Missing YAMLs and rejected/failed POSTs fail explicitly.

EDID-dependent cases 01, 04-07 and 09-11 use the supplied
hotplug and/or EDID files. No EDID-injection opt-in is required.
After each EDID POST,
the suite polls readEDID until the exact expected decoded bytes are returned.
The response wait uses DSDISPLAY_EVENT_TIMEOUT (default 8 seconds); transport,
JSON-RPC or malformed-response errors fail immediately. An accepted POST with
no matching readback before the deadline also fails, never passes or skips.

These cases establish and leave the designated allocated-vDevice baseline:
connected=true with the supplied EDID. Arbitrary pre-test EDID restoration
would itself require an unsupported payload, so it is not attempted.
SuiteManager still performs reverse-order plugin cleanup.

Valid RAFT configurations:
  hdmioutput_hotplug_state.yaml
  hdmioutput_edid_read.yaml
  hdmioutput_hdcp_status.yaml
  hdmioutput_frame_rate_changed.yaml

No invalid YAML fixture files are included. TCID09 and TCID10 post bounded
in-memory negative payloads and verify HTTP rejection plus unchanged display state.

Cases 04 and 05 use executable scenarios supported by the approved fixtures:
  04 EDID-before-hotplug callback ordering
  05 DisplaySettings-only restart with cached EDID recovery

The supplied normal YAML has 256 bytes but nonzero block checksum sums
(20 and 229 modulo 256). It is deliberately preserved, not repaired.
Raw-byte comparisons still use its exact contents; parsed-EDID success must
not be inferred from them or from HdcpRepeater=false. Any configuration
correction must be supplied/approved for RAFT externally, not generated by this suite.

Command-to-scenario mapping:
  edid_read          01, 04-07, 11
  hotplug_state      01-04, 06, 07, 11
  hdcp_status        06
  frame_rate_changed approved helper available; no active testcase

The supplied Output commands do not expose output stop/start, VIC injection,
AVI property readback, setter-failure injection, or per-listener AIDL tracing.
Remaining cases that depend on those capabilities report SKIPPED with a reason;
the replacement cases use only observable hotplug, EDID, registration, restart
and rejection behavior and do not claim unavailable AVI or STOPPING coverage.
The runner exits nonzero on test, setup or cleanup failure. Skips are counted
and listed separately and do not change the exit status, matching HDMI Input
and the uniformity contract. Exit 0 does NOT certify complete AIDL coverage:
automation must inspect skipped counts/lists when complete coverage is required.
Mode cases skip before mutation when initial mode/property readback and
restoration are unavailable; the runner does not assume VIDEO was the baseline.

Common initialization still probes reachability only; fixture configuration
is sent within the testcase so query-only cases do not acquire a new RAFT dependency.
The suite must run on an allocated device because HDMI Output and plugin
lifecycle commands can affect other clients. A full live run has not been
performed in this workspace; syntax/import and offline helper checks do not
establish vendor behavior.

