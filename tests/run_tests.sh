#!/usr/bin/env bash
# End-to-end test: bandctl (CLI + TCP server) against mock QMI modem on a PTY.
set -u
cd "$(dirname "$0")/.."
PASS=0; FAIL=0
check() { # check <name> <haystack> <needle>
    if printf '%s' "$2" | grep -qF "$3"; then
        echo "PASS: $1"; PASS=$((PASS+1))
    else
        echo "FAIL: $1 (expected to contain: $3)"; echo "--- got ---"; echo "$2"; echo "-----------"
        FAIL=$((FAIL+1))
    fi
}

rm -f /tmp/bandctl-test.state /tmp/mock.log
./tests/mock_modem > /tmp/mock.log 2>&1 &
MOCK_PID=$!
sleep 0.5
PTY=$(awk '/^PTY /{print $2}' /tmp/mock.log)
echo "mock modem on $PTY"
B="./bandctl-x86_64 --device $PTY --state /tmp/bandctl-test.state"

OUT=$($B probe --device "$PTY" 2>/dev/null); check "probe" "$OUT" "QMI OK"
OUT=$($B get 2>/dev/null);                 check "get initial all bands" "$OUT" "bands=ALL"
OUT=$($B status 2>/dev/null);              check "status registered LTE" "$OUT" "reg=registered"
check "status RF band 3" "$OUT" "RF rat=LTE band=3 channel=1650"
check "status PLMN" "$OUT" "plmn=310-26"

OUT=$($B set lte 3 2>/dev/null);           check "set LTE 3 mask" "$OUT" "mask=0x0000000000000004"
check "set LTE 3 search" "$OUT" "SEARCH triggered"
OUT=$($B get 2>/dev/null);                 check "get after set = band 3 only" "$OUT" "bands=3"
check "get after set LTE-only mode" "$OUT" "mode_pref=0x0010"

OUT=$($B set lte 1,3,7 --permanent 2>/dev/null)
check "set 1,3,7 permanent" "$OUT" "duration=permanent"
OUT=$($B get 2>/dev/null);                 check "get 1,3,7" "$OUT" "bands=1,3,7"

OUT=$($B reset 2>/dev/null);               check "reset restores saved" "$OUT" "restore saved original"
OUT=$($B get 2>/dev/null);                 check "get after reset = ALL" "$OUT" "bands=ALL"
check "mode restored" "$OUT" "mode_pref=0x001f"

OUT=$($B set mask 0x80000 2>/dev/null);    check "set mask band20" "$OUT" "bands=20"
OUT=$($B reset --all 2>/dev/null);         check "reset all" "$OUT" "all bands"

OUT=$($B search 2>/dev/null);              check "search" "$OUT" "SEARCH triggered"
OUT=$($B modem-reset 2>/dev/null);         check "modem reset" "$OUT" "MODEM reset accepted"

# --- TCP server mode ---
$B serve --port 18899 > /tmp/bandctl-serve.log 2>&1 &
SRV_PID=$!
sleep 0.7
TCP_OUT=$(python3 - <<'EOF'
import socket, time
s = socket.create_connection(("127.0.0.1", 18899), timeout=5)
f = s.makefile("rwb", buffering=0)
def cmd(c):
    f.write((c + "\n").encode())
    lines = []
    while True:
        line = f.readline().decode().strip()
        lines.append(line)
        if line == "OK" or line.startswith("ERR") or line == "BYE":
            break
    return "\n".join(lines)
print(f.readline().decode().strip())          # banner
print(cmd("SET LTE 7"))
print(cmd("GET"))
print(cmd("STATUS"))
print(cmd("RESET"))
print(cmd("SET LTE 99"))
print(cmd("BOGUS"))
print(cmd("QUIT"))
EOF
)
echo "$TCP_OUT"
check "tcp set LTE 7" "$TCP_OUT" "bands=7"
check "tcp get band 7" "$TCP_OUT" "lte_band_pref=0x0000000000000040"
check "tcp status" "$TCP_OUT" "reg=registered"
check "tcp invalid band rejected" "$TCP_OUT" "ERR invalid band"
check "tcp unknown command" "$TCP_OUT" "ERR unknown command"
kill $SRV_PID 2>/dev/null

echo "--- mock modem request log ---"
cat /tmp/mock.log
check "mock saw duration power-cycle=0" "$(cat /tmp/mock.log)" "duration=0"
check "mock saw duration permanent=1" "$(cat /tmp/mock.log)" "duration=1"
check "mock saw DMS reset mode=4" "$(cat /tmp/mock.log)" "SET_OPERATING_MODE mode=4"

kill $MOCK_PID 2>/dev/null
echo "=============================="
echo "PASS=$PASS FAIL=$FAIL"
[ "$FAIL" -eq 0 ]
