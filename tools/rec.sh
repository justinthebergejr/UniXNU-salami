#!/usr/bin/env bash
# Get root ADB in recovery before any sda15 command: tools/rec.sh (prints "root ok" or says what is missing).
set -u
state=$(adb get-state 2>/dev/null)
[ "$state" = recovery ] || { echo "phone is '${state:-not connected}': boot recovery and turn ADB on (Erweitert > ADB aktivieren)"; exit 1; }
[ "$(adb shell id -u 2>/dev/null | tr -d '\r')" = 0 ] || { adb root >/dev/null 2>&1; sleep 2; adb wait-for-recovery; }
[ "$(adb shell id -u 2>/dev/null | tr -d '\r')" = 0 ] && echo "root ok" || { echo "adb is not root"; exit 1; }
