# bandctl PWA — MDM9x07 밴드 컨트롤

버튼만 눌러서 MDM9x07 라우터의 LTE 밴드를 바꾸는 PWA입니다.
**처음 쓰는 분은 [USAGE.md](USAGE.md)의 단계별 사용 설명을 먼저 보세요.**
화면 언어는 **한국어 / English / 中文 / 日本語** 네 가지로 전환할 수 있습니다 (오른쪽 위 버튼, 선택은 저장됩니다).

- 위쪽: 지금 상태를 쉬운 문장과 카드로 표시 (망 등록, 접속 중인 밴드, 허용 밴드, 통신사, 모뎀 상태)
- 가운데: 밴드 버튼 선택 → 적용, 복구·모뎀 제어 버튼
- 아래: 터미널 — 보낸 명령(`>`)과 라우터 응답(`<`) 원문 그대로, 응답은 `OK`/`ERR …` 줄로 종료

## 왜 중계 프로그램이 필요한가

브라우저 JavaScript는 raw TCP 소켓을 열 수 없습니다. 그래서
**WebSocket ↔ 라우터 TCP 8899**를 중계하는 프로그램이 필요합니다.
라우터의 GoAhead에 정적 파일만 올려서는 동작하지 않습니다.
명령은 bandctl 규격 allowlist(`GET`, `STATUS`, `SET LTE …`, `RESET`,
`SEARCH`, `MODEM …` 등)만 통과합니다.

## 실행 방법 A — 라우터에서 직접 (PC 불필요, 권장)

전용 웹서버 `ctl-web`(PWA 내장 단일 바이너리)를 라우터에서 실행합니다.

```sh
adb push bandctl-arm /data/tools/bandctl
adb push ctl-web-arm /data/tools/ctl-web
adb shell chmod +x /data/tools/bandctl /data/tools/ctl-web
adb shell "mkdir -p /data/tools/logs; /data/tools/bandctl serve --port 8899 --state /data/tools/bandctl-orig.state > /data/tools/logs/bandctl.log 2>&1 &"
adb shell "/data/tools/ctl-web --port 8080 > /data/tools/logs/ctl-web.log 2>&1 &"
# 폰/PC 브라우저: http://<라우터IP>:8080/ → 연결하기
```

자세한 단계와 문제 해결은 [USAGE.md](USAGE.md)를 보세요.

## 실행 방법 B — PC에서 bridge.js

1. 라우터에서 bandctl 서버 실행:

   ```sh
   adb push bandctl-arm /data/tools/bandctl
   adb shell chmod +x /data/tools/bandctl
   adb shell "mkdir -p /data/tools/logs; /data/tools/bandctl serve --port 8899 --state /data/tools/bandctl-orig.state > /data/tools/logs/bandctl.log 2>&1 &"
   # 토큰을 쓰려면: serve --port 8899 --token <secret>
   ```

2. PC에서 브리지 실행 (Node.js만 있으면 됩니다, `npm install` 불필요):

   ```sh
   node bridge.js                 # http://127.0.0.1:8898
   node bridge.js --listen 0.0.0.0  # 같은 LAN의 폰/태블릿에서도 접속
   ```

3. 브라우저에서 `http://127.0.0.1:8898` 접속 → 라우터 IP 입력 → **연결하기**.
   `localhost`에서는 PWA 설치(앱으로 설치 버튼)와 오프라인 셸이 동작합니다.
   LAN IP(http)에서는 설치/서비스 워커가 브라우저 정책상 제한될 수 있지만
   화면과 제어는 그대로 동작합니다.

## 보안 주의

- 브리지 기본 바인딩은 `127.0.0.1`입니다. `--listen 0.0.0.0`으로 열면 같은
  네트워크의 누구나 이 페이지를 통해 모뎀을 제어할 수 있으니, 그 경우
  bandctl `--token` 사용을 권장합니다. 토큰은 화면에 입력만 하고 저장하지 않습니다.
- 다른 웹사이트가 브리지를 몰래 쓰지 못하도록 Origin 호스트를 대조합니다.

## 파일

| 파일 | 역할 |
|---|---|
| `index.html` / `styles.css` / `app.js` | PWA 화면·버튼·응답 해석·4개 언어 |
| `manifest.webmanifest` / `sw.js` / `icon.svg` | PWA 설치·오프라인 셸 |
| `bridge.js` | 정적 서빙 + WebSocket↔TCP 8899 중계 (Node 내장 모듈만 사용) |

## 규격 메모 (bandctl TCP)

한 줄에 명령 하나, 모든 응답은 `OK` 또는 `ERR …` 줄로 끝납니다.
`SET LTE 1,3,7 [PERMANENT] [NOSEARCH]`, `GET`, `STATUS`, `RESET [ALL]`,
`SEARCH`, `MODEM RESET|LOWPOWER|ONLINE`, `AUTH <token>`, `HELP`, `QUIT`.
기본 적용 기간은 power-cycle이라 재부팅하면 원래대로 돌아갑니다.
