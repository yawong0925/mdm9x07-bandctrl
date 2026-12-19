# bandctl — MDM9x07 RF Band Selection & Control Tool

Locks a Qualcomm MDM9x07 (MDM9207/9607) modem to chosen LTE band(s) only,
for RF testing. Speaks raw QMI (QMUX) to the modem control channel and uses
**QMI NAS Set System Selection Preference** (`lte_band_pref` mask +
LTE-only `mode_pref`), then triggers a network re-search. Commands arrive
over a TCP port (WiFi/LAN) or the local CLI. Single static binary, libc only.

## Quick start (adb)

```sh
adb push bandctl-arm /data/tools/bandctl
adb shell chmod +x /data/tools/bandctl
adb shell /data/tools/bandctl probe            # find the QMI channel
adb shell /data/tools/bandctl get              # current band preference
adb shell /data/tools/bandctl status           # registration + active RF band
adb shell /data/tools/bandctl set lte 3        # lock to LTE Band 3 only + re-search
adb shell /data/tools/bandctl reset            # restore original settings
```

Run the TCP server on the router:

```sh
adb shell "mkdir -p /data/tools/logs; /data/tools/bandctl serve --port 8899 --state /data/tools/bandctl-orig.state > /data/tools/logs/bandctl.log 2>&1 &"
```

Then from any host on the WiFi/LAN:

```sh
nc <router-ip> 8899
SET LTE 3
GET
STATUS
RESET
```

## TCP protocol

One command per line; every reply ends with `OK` or `ERR ...`.

| Command | Effect |
|---|---|
| `GET` | Current mode/band preference |
| `STATUS` | Registration state, PLMN, active RF band/channel/bandwidth, operating mode |
| `SET LTE <b>[,<b>...]` | Lock to LTE band(s) only (e.g. `SET LTE 3`, `SET LTE 1,3,7`), then re-search |
| `SET MASK 0x<hex>` | Lock by raw LTE band mask (bit = band−1; Band 3 = `0x4`, Band 20 = `0x80000`) |
| `RESET` | Restore the original settings saved before the first SET |
| `RESET ALL` | All bands, all RATs |
| `SEARCH` | Force network re-search (automatic registration; low-power cycle fallback) |
| `MODEM RESET` | Reset modem via DMS operating mode |
| `MODEM LOWPOWER` / `MODEM ONLINE` | RF off / on |
| `HELP` / `QUIT` | |

Modifiers on SET/RESET: `PERMANENT` (persist across reboot; default is
power-cycle duration, so a reboot restores modem defaults), `NOSEARCH`
(skip the automatic re-search).

Optional auth: `bandctl serve --token <secret>` requires clients to send
`AUTH <secret>` first. Without it, anyone on the LAN can control the modem —
fine for an RF test bench, not for production.

## PWA (button-only web UI)

`pwa/` contains a Progressive Web App (한국어/English/中文/日本語) that controls
the modem with buttons only: plain-language status cards on top, raw terminal
(sent/received lines) at the bottom. Browsers cannot open raw TCP, so something
must relay WebSocket ↔ TCP 8899. Two options:

**On the router (no PC needed, recommended)** — `ctl-web` is a dedicated
single-binary web server with the PWA embedded; it serves the page and relays
to bandctl on localhost:

```sh
adb push bandctl-arm /data/tools/bandctl
adb push ctl-web-arm /data/tools/ctl-web
adb shell chmod +x /data/tools/bandctl /data/tools/ctl-web
adb shell "mkdir -p /data/tools/logs; /data/tools/bandctl serve --port 8899 --state /data/tools/bandctl-orig.state > /data/tools/logs/bandctl.log 2>&1 &"
adb shell "/data/tools/ctl-web --port 8080 > /data/tools/logs/ctl-web.log 2>&1 &"
# browser on the LAN: http://<router-ip>:8080/
```

Dropping the static files on the stock GoAhead server alone is not enough
(no TCP relay); ctl-web leaves the stock UI on port 80 untouched.

**On a PC** — the dependency-free Node bridge serves the page and relays:

```sh
node pwa/bridge.js                 # http://127.0.0.1:8898
node pwa/bridge.js --listen 0.0.0.0  # also reachable from phone/tablet on LAN
```

See `pwa/USAGE.md` for the full step-by-step guide and security notes.

## How it works

- QMI transport: QMUX framing directly on the control device; CTL Allocate
  CID for NAS (0x03) and DMS (0x02). No libqmi / QMI SDK dependency.
- Device auto-detect probes `/dev/wwan0qmi0`, `/dev/qmi0`, `/dev/smdcntl0–7`,
  `/dev/cdc-wdm0/1` with CTL Get Version Info; override with `--device PATH`
  or `$BANDCTL_DEVICE`.
- Band lock = NAS Set System Selection Preference (0x0033) with
  `mode_pref = LTE only (0x10)`, `lte_band_pref = mask`,
  `change_duration = power-cycle (0) or permanent (1)`.
  Message/TLV IDs and enums verified against libqmi definitions.
- After SET/RESET it verifies by reading the preference back, then sends
  NAS Initiate Network Register (automatic) to restart cell search.
  A full modem reset is *not* needed for band changes; `MODEM RESET`
  (DMS Set Operating Mode = reset) is available if you want one.
- Before the first SET, the original preference is saved to
  `/data/tools/bandctl-orig.state` (`--state FILE` to change); `RESET` restores it.

## Notes / troubleshooting

- **qmuxd conflict:** if the firmware runs Qualcomm's qmuxd
  (`/var/qmux_connect_socket` exists, `ps | grep qmux`), it owns a control
  channel. Direct access to that same `smdcntlN` can fail or disturb data
  service. Options: use another `smdcntlN` that answers `probe`, or stop
  qmuxd / the data stack during RF testing.
- **Bands > 64** need the Extended LTE Band Preference TLV; not implemented
  (MDM9x07 band set is well below 64).
- **Unsupported band in mask:** firmware may reject the SET with a QMI error
  (reported verbatim) or silently mask it out — `GET` after SET shows what
  actually stuck. `STATUS` shows the band the modem is really camped on.
- **No service after lock:** expected if the chosen band has no coverage.
  `RESET` or reboot (power-cycle duration) recovers.
- Caller ID / data call: changing band preference drops any active data
  session; the modem re-registers on the new band.

## Build

```sh
make            # x86_64 (host test) + ARM static (target)
make test       # end-to-end test against mock QMI modem on a PTY
```

ARM target: `arm-linux-gnueabihf-gcc -O2 -static` (Cortex-A7, hard-float;
static so it runs on glibc or musl firmware). Source: `src/bandctl.c`
(single file). Tests: `tests/mock_modem.c` + `tests/run_tests.sh`
(26 checks: CLI + TCP protocol against a fake modem).
