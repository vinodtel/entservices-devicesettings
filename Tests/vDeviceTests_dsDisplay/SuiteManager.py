"""
/**
 * @file SuiteManager.py
 * @brief Orchestrates the DS Display L3 vDevice test suite.
 *
 * @details Activates prerequisites and client plugins, initializes each test,
 *          executes validated run_test entrypoints, and guarantees cleanup.
 * @precondition WPEFramework and configured DS Display plugins are available.
 * @dependencies utils.py, Init_DSDisplay_Populate.py, Testcases/*.py
 * @expected_result Per-test pass/fail/skip results and a suite summary.
 * @pass_criteria No test, setup, or cleanup failures; skips are listed separately.
 * @failure_criteria Invalid input, setup failure, exception, or cleanup failure.
 */
"""

import argparse
import importlib
import io
import os
from pathlib import Path
import sys
import time
import traceback

from utils import (
    PLUGIN_INIT_WAIT, SKIPPED, WPEFRAMEWORK_JSONRPC_URL,
    activate_plugin, deactivate_plugin,
    log_error, log_info, log_success, log_warning,
)


BASE_DIR = Path(__file__).resolve().parent
SUITES = {
    "devicesettings": {
        "banner": "******************** L3 SUITE - RDK - DS DISPLAY **********************",
        "module_dir": BASE_DIR / "Testcases",
        "prerequisite_callsigns": ["org.rdk.DeviceSettings"],
        "test_prerequisite_callsigns": {
            "TCID03_ConnectedDisplayEventDelivery": ["org.rdk.SystemMode"],
            "TCID06_HdcpAuthenticatedStatusAndNotification": ["org.rdk.HdcpProfile"],
        },
        "plugin_callsigns": ["org.rdk.DisplaySettings"],
        "init_module": "Init_DSDisplay_Populate",
        "timing_env_var": "DSDISPLAY_TIMING_ENABLED",
        "lifecycle": "per_test",
        "tests": [
            "TCID01_DisplayInitializationAndDiscovery",
            "TCID02_DisplayAspectRatio",
            "TCID03_ConnectedDisplayEventDelivery",
            "TCID04_EdidBeforeHotplugOrdering",
            "TCID05_DisplaySettingsRestartEdidRecovery",
            "TCID06_HdcpAuthenticatedStatusAndNotification",
            "TCID07_RepeatedHotplugNotificationDeduplication",
            "TCID08_InvalidRegistrationAndRecovery",
            "TCID09_InvalidDeviceTypeConfiguration",
            "TCID10_InvalidEdidConfiguration",
            "TCID11_RejectedRequestIsolationAndRecovery",
        ],
    },
}


def normalize_suite_name(raw_name):
    return raw_name.strip().replace("_", "").replace("-", "").lower()


def normalize_test_name(raw_name):
    return raw_name.strip().replace("_", "").replace("-", "").lower()


def resolve_selected_tests(suite_name, requested_tests):
    available_tests = SUITES[suite_name]["tests"]
    if not requested_tests:
        return list(available_tests)
    resolved = []
    for requested in requested_tests:
        normalized = normalize_test_name(requested)
        matches = [name for name in available_tests
                   if normalize_test_name(name) == normalized]
        if not matches:
            raise ValueError(f"Unknown test '{requested}'. Available tests: {available_tests}")
        resolved.extend(matches)
    return resolved


def load_test_cases(suite_name, selected_tests=None):
    suite_config = SUITES[suite_name]
    module_dir = str(suite_config["module_dir"])
    if module_dir not in sys.path:
        sys.path.insert(0, module_dir)
    test_cases = []
    for module_name in resolve_selected_tests(suite_name, selected_tests):
        module = importlib.import_module(module_name)
        run_fn = getattr(module, "run_test", None)
        if not callable(run_fn):
            raise AttributeError(
                f"{getattr(module, '__file__', module_name)} does not expose callable run_test()"
            )
        test_cases.append((module_name, run_fn))
    return suite_config["banner"], test_cases


def run_suite_init(suite_name):
    module_name = SUITES[suite_name].get("init_module")
    if not module_name:
        return True
    base_dir = str(BASE_DIR)
    if base_dir not in sys.path:
        sys.path.insert(0, base_dir)
    log_info(f"Running suite initialization: {module_name}.run_test()")
    try:
        module = importlib.import_module(module_name)
        run_fn = getattr(module, "run_test", None)
        if not callable(run_fn):
            log_error(f"Init module missing run_test(): {module_name}")
            return False
        ok = run_fn() is True
    except Exception:
        log_error(f"Suite initialization failed:\n{traceback.format_exc()}")
        return False
    if ok:
        log_success("Suite initialization completed successfully")
    else:
        log_error("Suite initialization failed")
    return ok


def activate_test_plugins(suite_name, test_name=None):
    suite_config = SUITES[suite_name]
    callsigns = list(suite_config["prerequisite_callsigns"])
    callsigns.extend(
        suite_config.get("test_prerequisite_callsigns", {}).get(test_name, [])
    )
    callsigns.extend(suite_config["plugin_callsigns"])
    activated = []
    for callsign in callsigns:
        log_info(f"Auto-activating plugin '{callsign}' via curl JSON-RPC at {WPEFRAMEWORK_JSONRPC_URL}")
        try:
            ready = activate_plugin(callsign)
        except Exception:
            log_error(f"Plugin activation raised for '{callsign}':\n{traceback.format_exc()}")
            return False, activated
        if not ready:
            log_error(f"Plugin activation failed: {callsign}")
            return False, activated
        activated.append(callsign)
        log_success(f"Plugin activated: {callsign}")
        log_info(f"Waiting {PLUGIN_INIT_WAIT}s for plugin to fully initialise...")
        try:
            time.sleep(PLUGIN_INIT_WAIT)
        except Exception:
            log_error(f"Plugin initialization wait failed:\n{traceback.format_exc()}")
            return False, activated
    return True, activated


def deactivate_test_plugins(callsigns):
    success = True
    for callsign in reversed(callsigns):
        log_info(f"Auto-deactivating plugin '{callsign}'")
        try:
            closed = deactivate_plugin(callsign)
        except Exception:
            log_error(f"Plugin deactivation raised for '{callsign}':\n{traceback.format_exc()}")
            closed = False
        if closed:
            log_success(f"Plugin deactivated: {callsign}")
        else:
            log_error(f"Plugin deactivation failed: {callsign}")
            success = False
    return success


def run_suite(suite_name, selected_tests=None):
    lifecycle = SUITES[suite_name].get("lifecycle")
    if lifecycle != "per_test":
        raise ValueError(f"Unsupported lifecycle '{lifecycle}' for suite '{suite_name}'")
    banner, test_cases = load_test_cases(suite_name, selected_tests)
    print(banner)
    auto_activate = os.environ.get("AUTO_ACTIVATE_PLUGINS", "1").lower() not in (
        "0", "false", "no"
    )
    log_info(f"Plugin lifecycle: {lifecycle}")
    log_info(f"Auto plugin activation: {'enabled' if auto_activate else 'disabled'}")
    log_info(f"Plugin initialization wait: {PLUGIN_INIT_WAIT}s")
    log_info(f"JSON-RPC endpoint: {WPEFRAMEWORK_JSONRPC_URL}")
    log_info(f"Selected tests: {len(test_cases)}")

    passed = failed = skipped = 0
    skipped_cases = []
    failed_cases = []
    for tc_name, tc_fn in test_cases:
        log_info(f"\n{'=' * 60}\nRunning: {tc_name}\n{'=' * 60}")
        captured = io.StringIO()
        original_stdout = sys.stdout
        sys.stdout = captured
        activated_callsigns = []
        result = False
        try:
            plugins_ready = True
            if auto_activate:
                plugins_ready, activated_callsigns = activate_test_plugins(
                    suite_name, tc_name,
                )
            if not plugins_ready:
                log_error("Testcase setup failed because plugin activation did not complete.")
            elif not run_suite_init(suite_name):
                log_error("Testcase setup failed because initialization did not complete.")
            else:
                result = tc_fn()
        except Exception:
            log_error(f"EXCEPTION in {tc_name}:\n{traceback.format_exc()}")
            result = False
        finally:
            try:
                if auto_activate and not deactivate_test_plugins(activated_callsigns):
                    result = False
            except Exception:
                result = False
                log_error(f"Cleanup raised in {tc_name}:\n{traceback.format_exc()}")
            finally:
                sys.stdout = original_stdout

        print(captured.getvalue(), end="")
        if result == SKIPPED:
            skipped += 1
            skipped_cases.append(tc_name)
            log_warning(f"[SKIP] {tc_name}")
        elif result is True:
            passed += 1
            log_success(f"[PASS] {tc_name}")
        else:
            failed += 1
            failed_cases.append(tc_name)
            log_error(f"[FAIL] {tc_name}")
        time.sleep(1)

    log_info(f"\n{'=' * 60}")
    log_info(f"Suite Summary: {passed} passed, {failed} failed, {skipped} skipped")
    if skipped_cases:
        log_warning(f"Skipped cases: {skipped_cases}")
    if failed_cases:
        log_error(f"Failed cases: {failed_cases}")
    log_info(f"{'=' * 60}")
    return failed == 0


def main(argv=None):
    parser = argparse.ArgumentParser(description="Run DS Display L3 test suites")
    parser.add_argument("suite", help=f"Test suite name. Available: {list(SUITES.keys())}")
    parser.add_argument("-t", "--timing", action="store_true",
                        help="Enable timing output for passed test cases")
    parser.add_argument("--test", dest="tests", action="append",
                        help="Run only the named testcase module. Repeat to run multiple tests.")
    try:
        args = parser.parse_args(argv)
    except SystemExit as exc:
        return 0 if exc.code == 0 else 1
    suite_arg = normalize_suite_name(args.suite)
    if suite_arg == "dsdisplay":
        suite_arg = "devicesettings"
    matching = [key for key in SUITES if normalize_suite_name(key) == suite_arg]
    if not matching:
        log_error(f"Unknown suite '{args.suite}'. Available: {list(SUITES.keys())}")
        return 1
    suite_name = matching[0]
    if args.timing:
        os.environ[SUITES[suite_name]["timing_env_var"]] = "1"
    try:
        return 0 if run_suite(suite_name, args.tests) else 1
    except (ValueError, AttributeError, ImportError, OSError) as exc:
        log_error(str(exc))
        return 1


if __name__ == "__main__":
    sys.exit(main())
