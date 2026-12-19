#!/bin/sh
# install-router.sh — one-command install of bandctl + ctl-web on an
# MDM9x07 router over adb, so the PWA is reachable with no PC afterwards:
#   http://<router-ip>:8080/
#
# Usage:
#   ./install-router.sh [router-ip] [--token TOKEN] [--serial SERIAL]
#   ./install-router.sh --diagnose [output-file]
#
# Run it from the folder that contains bandctl-arm / ctl-web-arm
# (the mdm9x07-router-web package). Linux/macOS; needs adb in PATH.
#
# What it does:
#   1. checks an adb device is present
#   2. pushes the hard-float binaries, verifies they execute on the
#      router, and falls back to the soft-float pair if they do not
#   3. stops any previous bandctl/ctl-web, starts both servers
#   4. verifies ctl-web answers HTTP and prints the URL to open
#
# Router layout (persistent /data):
#   /data/tools/bandctl          band control server (TCP 8899)
#   /data/tools/ctl-web          PWA web server (HTTP 8080)
#   /data/tools/logs/bandctl.log, /data/tools/logs/ctl-web.log
#   /data/tools/bandctl-orig.state  saved original band settings
#
# --diagnose only reads (uname/mount/df/init layout/processes) and saves
# a report you can send back to decide the permanent (reboot-proof)
# install location for your firmware. It changes nothing on the router.
#
# Note: binaries live in /data/tools (persistent across reboot), but
# the servers do not autostart yet; re-run this script after a reboot,
# or use --diagnose to plan the firmware init hook.

set -u

TOKEN=""
SERIAL=""
ROUTER_IP=""
DIAGNOSE=0
DIAG_OUT="band-router-diagnose.txt"

while [ $# -gt 0 ]; do
  case "$1" in
    --token)    TOKEN="${2:-}"; shift 2 ;;
    --serial)   SERIAL="${2:-}"; shift 2 ;;
    --diagnose)
      DIAGNOSE=1; shift
      if [ $# -gt 0 ]; then case "$1" in -*) ;; *) DIAG_OUT="$1"; shift ;; esac; fi
      ;;
    -h|--help)
      sed -n '2,26p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    -*) echo "unknown option: $1" >&2; exit 2 ;;
    *)  ROUTER_IP="$1"; shift ;;
  esac
done

ADB="adb"
[ -n "$SERIAL" ] && ADB="adb -s $SERIAL"

command -v adb >/dev/null 2>&1 || { echo "ERROR: adb not found in PATH" >&2; exit 1; }

# --- device present? -------------------------------------------------
DEVICES="$($ADB devices 2>/dev/null | awk 'NR>1 && $2=="device" {print $1}')"
if [ -z "$DEVICES" ]; then
  echo "ERROR: no adb device in 'device' state. Check USB/WiFi adb and run: adb devices" >&2
  exit 1
fi
COUNT="$(printf '%s\n' "$DEVICES" | wc -l | tr -d ' ')"
if [ "$COUNT" -gt 1 ] && [ -z "$SERIAL" ]; then
  echo "ERROR: $COUNT adb devices connected; pick one with --serial SERIAL:" >&2
  printf '%s\n' "$DEVICES" >&2
  exit 1
fi
echo "adb device: $(printf '%s' "$DEVICES" | head -n 1)"

shell() { $ADB shell "$1" 2>/dev/null | tr -d '\r'; }

# --- diagnose mode (read-only) ---------------------------------------
if [ "$DIAGNOSE" = 1 ]; then
  {
    echo "== uname ==";            shell 'uname -a'
    echo; echo "== /proc/cmdline =="; shell 'cat /proc/cmdline'
    echo; echo "== mount ==";       shell 'mount'
    echo; echo "== df ==";          shell 'df -h 2>/dev/null || df'
    echo; echo "== init layout =="
    shell 'ls -la /etc/init.d 2>/dev/null; ls -la /etc/rc.local /etc/rc.d 2>/dev/null; ls /etc | head -50'
    echo; echo "== writable persistent candidates =="
    shell 'for d in /data /usrdata /persist /overlay /mnt/data /etc/config; do [ -d "$d" ] && echo "$d exists"; done'
    echo; echo "== processes (qmux/goahead/band) =="
    shell 'ps 2>/dev/null | grep -i -E "qmux|goahead|band" | grep -v grep'
    echo; echo "== listening ports =="
    shell 'netstat -tln 2>/dev/null || ss -tln 2>/dev/null'
    echo; echo "== network interfaces =="
    shell 'ip addr 2>/dev/null || ifconfig'
  } > "$DIAG_OUT"
  echo "diagnosis saved to $DIAG_OUT (read-only; nothing changed on the router)"
  echo "send that file back to decide the permanent autostart location."
  exit 0
fi

# --- binaries present next to the script / in cwd? -------------------
DIR="$(cd "$(dirname "$0")" && pwd)"
for f in bandctl-arm ctl-web-arm bandctl-arm-softfloat ctl-web-arm-softfloat; do
  if [ -f "./$f" ]; then SRC="."; elif [ -f "$DIR/$f" ]; then SRC="$DIR"; else
    echo "ERROR: $f not found in . or $DIR — run from the mdm9x07-router-web folder" >&2
    exit 1
  fi
done

push_pair() {  # $1 = suffix ("" or "-softfloat")
  shell 'mkdir -p /data/tools/logs' >/dev/null
  $ADB push "$SRC/bandctl-arm$1" /data/tools/bandctl >/dev/null || return 1
  $ADB push "$SRC/ctl-web-arm$1" /data/tools/ctl-web >/dev/null || return 1
  shell 'chmod +x /data/tools/bandctl /data/tools/ctl-web' >/dev/null
  # old adb shells do not propagate exit codes; check output text
  OUT="$(shell '/data/tools/bandctl --help')"
  case "$OUT" in *"bandctl 1.0.0"*) ;; *) return 1 ;; esac
  OUT="$(shell '/data/tools/ctl-web --help')"
  case "$OUT" in *"ctl-web 1.0.0"*) ;; *) return 1 ;; esac
  return 0
}

echo "pushing hard-float binaries..."
if push_pair ""; then
  echo "hard-float binaries run on this router."
else
  echo "hard-float did not execute; trying soft-float..."
  if push_pair "-softfloat"; then
    echo "soft-float binaries run on this router."
  else
    echo "ERROR: neither binary pair executes. Check: adb shell /data/tools/bandctl --help" >&2
    exit 1
  fi
fi

# --- (re)start both servers ------------------------------------------
shell 'killall ctl-web bandweb bandctl 2>/dev/null; sleep 1; mkdir -p /data/tools/logs' >/dev/null
if [ -n "$TOKEN" ]; then
  shell "/data/tools/bandctl serve --port 8899 --token '$TOKEN' --state /data/tools/bandctl-orig.state > /data/tools/logs/bandctl.log 2>&1 &" >/dev/null
else
  shell '/data/tools/bandctl serve --port 8899 --state /data/tools/bandctl-orig.state > /data/tools/logs/bandctl.log 2>&1 &' >/dev/null
fi
shell '/data/tools/ctl-web --port 8080 > /data/tools/logs/ctl-web.log 2>&1 &' >/dev/null
sleep 2

echo "--- bandctl log (/data/tools/logs/bandctl.log) ---"; shell 'cat /data/tools/logs/bandctl.log'
echo "--- ctl-web log (/data/tools/logs/ctl-web.log) ---"; shell 'cat /data/tools/logs/ctl-web.log'

# --- find router IP if not given --------------------------------------
if [ -z "$ROUTER_IP" ]; then
  ROUTER_IP="$(shell 'ip -4 addr show 2>/dev/null || ifconfig' \
    | grep -o 'inet [0-9.]*' | awk '{print $2}' \
    | grep -v '^127\.' | head -n 1)"
fi

# --- verify HTTP -------------------------------------------------------
OK=0
if [ -n "$ROUTER_IP" ] && command -v curl >/dev/null 2>&1; then
  if curl -fs -m 5 "http://$ROUTER_IP:8080/" >/dev/null 2>&1; then OK=1; fi
fi

echo
if [ "$OK" = 1 ]; then
  echo "READY — open this on phone/PC (same WiFi/LAN), no PC needed after this:"
  echo "  http://$ROUTER_IP:8080/"
elif [ -n "$ROUTER_IP" ]; then
  echo "Servers started, but http://$ROUTER_IP:8080/ did not answer from this PC yet."
  echo "Try opening it in a browser anyway; if it fails, check the logs above"
  echo "and that this PC is on the router's WiFi/LAN."
else
  echo "Servers started. Router IP not auto-detected; open http://<router-ip>:8080/"
  echo "(usually the PC's default gateway address)."
fi
[ -n "$TOKEN" ] && echo "Token auth is ON — enter the same token in the PWA when connecting."
[ -z "$TOKEN" ] && echo "WARNING: no token set; anyone on the LAN can control the modem. Re-run with --token TOKEN to protect it."
echo "Binaries/logs are in /data/tools (persistent). Servers do not autostart after reboot yet — re-run this script, or use --diagnose to plan the init hook."
