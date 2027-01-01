#!/bin/sh
# Host check of the iOS battery passthrough against docs/BATTERY-PASSTHROUGH.md:
# VpodBattery mapping/writer and the bridge's PODIUM_POWER_JSON setter. Runs on
# macOS without an iOS SDK.
set -eu

DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
SRC="$DIR/VpodIOS"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

swiftc -warnings-as-errors -typecheck "$SRC/VpodBattery.swift"

cat >"$TMP/main.swift" <<'EOF'
import Foundation

func check(_ ok: Bool, _ what: String) {
    if !ok { fputs("FAIL \(what)\n", stderr); exit(1) }
}

let charging = VpodBatterySample.evaluate(enabled: true, level: 0.42, state: .charging)
check(charging.percent == 42 && charging.charging && !charging.full && charging.externalPower && charging.hasBattery, "charging flags")
check(charging.json == "{\"battery\":{\"has_battery\":true,\"external_power\":true,\"charging\":true,\"percent\":42,\"status\":\"Charging\",\"full_latched\":false}}", "charging json \(charging.json)")

let full = VpodBatterySample.evaluate(enabled: true, level: 1.0, state: .full)
check(full.percent == 100 && full.full && !full.charging && full.externalPower, "full flags")
check(full.json == "{\"battery\":{\"has_battery\":true,\"external_power\":true,\"charging\":false,\"percent\":100,\"status\":\"Full\",\"full_latched\":true}}", "full json \(full.json)")

let unplugged = VpodBatterySample.evaluate(enabled: true, level: 0.55, state: .unplugged)
check(unplugged.percent == 55 && !unplugged.charging && !unplugged.full && !unplugged.externalPower, "unplugged")
check(unplugged.json == "{\"battery\":{\"has_battery\":true,\"external_power\":false,\"charging\":false,\"percent\":55,\"status\":\"Discharging\",\"full_latched\":false}}", "unplugged json \(unplugged.json)")

let simulator = VpodBatterySample.evaluate(enabled: true, level: -1, state: .unknown)
check(simulator == .absent && simulator.json == "{\"battery\":{\"has_battery\":false}}", "simulator absent \(simulator.json)")

let desktop = VpodBatterySample.evaluate(enabled: true, level: 0.8, state: .unknown)
check(desktop == .absent, "unknown state absent")

let off = VpodBatterySample.evaluate(enabled: false, level: 0.42, state: .charging)
check(off == .disabled && off.json == "{\"battery\":{\"enabled\":false}}", "toggle off \(off.json)")

let clamped = VpodBatterySample.evaluate(enabled: true, level: 1.4, state: .unplugged)
check(clamped.percent == 100, "clamp high")
let low = VpodBatterySample.evaluate(enabled: true, level: 0.0, state: .unplugged)
check(low.percent == 0 && low.hasBattery, "zero level")

let dir = URL(fileURLWithPath: CommandLine.arguments[1]).appendingPathComponent("run")
let file = dir.appendingPathComponent("power.json")
try charging.write(to: file)
check((try String(contentsOf: file, encoding: .utf8)) == charging.json, "written file")
try off.write(to: file)
check((try String(contentsOf: file, encoding: .utf8)) == "{\"battery\":{\"enabled\":false}}", "rewritten off file")
print("battery-self-test: PASS (charging, full, on-battery, simulator, unknown, off, clamp, write)")
EOF

swiftc -warnings-as-errors "$SRC/VpodBattery.swift" "$TMP/main.swift" -o "$TMP/battery-self-test"
"$TMP/battery-self-test" "$TMP"

cat >"$TMP/stub_runner.c" <<'EOF'
int vpod_runner_main(int argc, char **argv) { (void)argc; (void)argv; return 0; }
EOF
cat >"$TMP/bridge_power.c" <<'EOF'
#include "VpodRunnerBridge.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    unsetenv("PODIUM_POWER_JSON");
    vpod_ios_set_host_power("/tmp/vpod-test-power.json");
    if (!getenv("PODIUM_POWER_JSON") || strcmp(getenv("PODIUM_POWER_JSON"), "/tmp/vpod-test-power.json")) return 1;
    vpod_ios_set_host_power("/tmp/other-power.json");
    if (strcmp(getenv("PODIUM_POWER_JSON"), "/tmp/other-power.json")) return 2;
    vpod_ios_set_host_power(NULL);
    if (getenv("PODIUM_POWER_JSON") != NULL) return 3;
    if (getenv("PODIUM_USB_CABLE") != NULL) return 4;
    puts("bridge-power-env: PASS (PODIUM_POWER_JSON set/replace/unset; USB cable untouched)");
    return 0;
}
EOF

cal_src="$DIR/../../firmware/poc/vpod-calendar.c"
cc -std=gnu99 -Wall -Wextra -Werror -O2 -I"$SRC" -I"$(dirname "$cal_src")" -c "$SRC/VpodRunnerBridge.c" -o "$TMP/VpodRunnerBridge.o"
cc -std=c99 -Wall -Wextra -Werror -O2 -I"$SRC" -c "$TMP/stub_runner.c" -o "$TMP/stub_runner.o"
cc -std=c99 -Wall -Wextra -Werror -O2 -I"$SRC" -c "$TMP/bridge_power.c" -o "$TMP/bridge_power.o"
cc -std=gnu99 -Wall -Wextra -Werror -O2 -c "$cal_src" -o "$TMP/vpod-calendar.o"
cc "$TMP/bridge_power.o" "$TMP/VpodRunnerBridge.o" "$TMP/stub_runner.o" "$TMP/vpod-calendar.o" -o "$TMP/bridge_power"
"$TMP/bridge_power"
