#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/.."
BIN="./rmp"
PASS=0
FAIL=0

assert_eq() {
    local name="$1" got="$2" exp="$3"
    if [ "$got" = "$exp" ]; then
        echo "  [PASS] $name"
        PASS=$((PASS + 1))
    else
        echo "  [FAIL] $name (got='$got', expected='$exp')"
        FAIL=$((FAIL + 1))
    fi
}

assert_contains() {
    local name="$1" haystack="$2" needle="$3"
    if [[ "$haystack" == *"$needle"* ]]; then
        echo "  [PASS] $name"
        PASS=$((PASS + 1))
    else
        echo "  [FAIL] $name (missing '$needle' in '$haystack')"
        FAIL=$((FAIL + 1))
    fi
}

TMP_HOME="$(mktemp -d)"
trap 'rm -rf "$TMP_HOME"' EXIT
export XDG_CONFIG_HOME="${TMP_HOME}/config"
export XDG_RUNTIME_DIR="${TMP_HOME}/run"
mkdir -p "$XDG_CONFIG_HOME" "$XDG_RUNTIME_DIR"

echo "=== RMP v1.0 Automated Test Suite ==="

# 1. Version & Help
ver="$($BIN --version)"
assert_eq "version output" "$ver" "RMP v1.0"

help_out="$($BIN --help)"
assert_contains "help mentions start" "$help_out" "rmp start"
assert_contains "help mentions set-mon" "$help_out" "set-mon"
assert_contains "help mentions lossless" "$help_out" "lossless"

# 2. System check
chk="$($BIN check)"
assert_contains "check detects backend" "$chk" "Playback backend"
assert_contains "check shows VA-API" "$chk" "VA-API drivers"

# 3. Config path & defaults
cpath="$($BIN config path)"
assert_eq "config path respects XDG_CONFIG_HOME" "$cpath" "${XDG_CONFIG_HOME}/rmp/config.ini"

cfg_out="$($BIN config)"
assert_contains "default mode per-monitor" "$cfg_out" "mode=per-monitor"
assert_contains "default scale fill" "$cfg_out" "scale=fill"
assert_contains "default mute true" "$cfg_out" "mute=true"
assert_contains "default pause_fullscreen true" "$cfg_out" "pause_fullscreen=true"

# 4. Autostart toggle
assert_eq "autostart initially disabled" "$($BIN autostart status)" "Autostart: disabled"
$BIN autostart on >/dev/null
assert_eq "autostart enabled" "$($BIN autostart status)" "Autostart: enabled"
if [ -f "${XDG_CONFIG_HOME}/autostart/rmp.desktop" ]; then
    echo "  [PASS] autostart desktop file created"
    PASS=$((PASS + 1))
else
    echo "  [FAIL] autostart desktop file missing"
    FAIL=$((FAIL + 1))
fi
$BIN autostart off >/dev/null
assert_eq "autostart disabled again" "$($BIN autostart status)" "Autostart: disabled"

# 5. IPC gracefully fails when daemon not running
if $BIN status >/dev/null 2>&1; then
    echo "  [FAIL] status should fail when daemon stopped"
    FAIL=$((FAIL + 1))
else
    echo "  [PASS] status returns nonzero when daemon stopped"
    PASS=$((PASS + 1))
fi

# 6. Unknown command fails
if $BIN nonexistent_cmd >/dev/null 2>&1; then
    echo "  [FAIL] unknown cmd should fail"
    FAIL=$((FAIL + 1))
else
    echo "  [PASS] unknown cmd returns nonzero"
    PASS=$((PASS + 1))
fi

# 7. GUI Python syntax & GI import check (catches Gtk/Gdk version mismatches)
if python3 -m py_compile gui/rmp-gui; then
    echo "  [PASS] rmp-gui syntax valid"
    PASS=$((PASS + 1))
else
    echo "  [FAIL] rmp-gui syntax error"
    FAIL=$((FAIL + 1))
fi

if python3 -c "import warnings, importlib.util, importlib.machinery; warnings.simplefilter('error', UserWarning); l=importlib.machinery.SourceFileLoader('rmp_gui','gui/rmp-gui'); s=importlib.util.spec_from_loader('rmp_gui', l); m=importlib.util.module_from_spec(s); l.exec_module(m); assert hasattr(m, 'RmpGui'); assert m.Gtk.get_major_version() == 3 and m.Gdk.MAJOR_VERSION == 3"; then
    echo "  [PASS] rmp-gui GI imports clean (Gtk 3 & Gdk 3, no PyGIWarning)"
    PASS=$((PASS + 1))
else
    echo "  [FAIL] rmp-gui GI import failed"
    FAIL=$((FAIL + 1))
fi

# 8. AppDir build check
make appdir >/dev/null
for f in AppDir/AppRun AppDir/usr/bin/rmp AppDir/usr/bin/rmp-gui AppDir/rmp.desktop AppDir/rmp.svg; do
    if [ -e "$f" ]; then
        echo "  [PASS] AppDir contains $f"
        PASS=$((PASS + 1))
    else
        echo "  [FAIL] AppDir missing $f"
        FAIL=$((FAIL + 1))
    fi
done

echo "=== Results: ${PASS} passed, ${FAIL} failed ==="
[ "$FAIL" -eq 0 ]
