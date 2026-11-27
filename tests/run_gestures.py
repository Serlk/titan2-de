#!/usr/bin/env python3
"""Tests of the gestures component (titan-gestured, titan-device) as plain unittest.

Modules that need python-evdev (the hardware-key tests) are skipped where it is missing —
a development machine; the phone has it and runs them all.
"""
import os
import sys
import unittest

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "gestures")
packages = [os.path.join(root, "titan-gestured"), os.path.join(root, "titan-device")]
sys.path[:0] = packages
try:
    import evdev  # noqa: F401
    has_evdev = True
except ImportError:
    has_evdev = False

suite = unittest.TestSuite()
loader = unittest.TestLoader()
for package in packages:
    tests = os.path.join(package, "tests")
    for name in sorted(os.listdir(tests)):
        if not (name.startswith("test_") and name.endswith(".py")):
            continue
        if name in ("test_hwkeys.py", "test_wakekeys.py") and not has_evdev:
            print("skipped (no python-evdev):", name)
            continue
        sys.path.insert(0, tests)
        suite.addTests(loader.loadTestsFromName(name[:-3]))
        sys.path.remove(tests)
result = unittest.TextTestRunner(verbosity=1).run(suite)
sys.exit(0 if result.wasSuccessful() else 1)
