#!/usr/bin/env python3
"""The builder's guest-listener decision: SSH on implies the Wi-Fi switch."""
import importlib.util
import sys
from pathlib import Path

firmware = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(firmware))
spec = importlib.util.spec_from_file_location(
    "make_flash_package", firmware / "make-flash-package.py")
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)

# (ssh_on, explicit --wifi-ssh-guest, expected staged switch)
cases = [
    (False, False, False),  # SSH off, not asked: the player stays off
    (True, False, True),    # SSH on: the listener survives a guest
    (False, True, True),    # explicit override for an otherwise SSH-off image
    (True, True, True),
]
for ssh_on, explicit, expected in cases:
    got = module.stage_wifi_guest(ssh_on, explicit)
    if got is not expected:
        raise SystemExit(
            f"FAIL ssh_on={ssh_on} explicit={explicit}: {got}, want {expected}")
print(f"wifi guest flag: {len(cases)} cases pass")
