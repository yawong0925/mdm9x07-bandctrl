# MDM9x07 밴드 컨트롤 PWA — 구체적인 사용 설명

버튼만 눌러서 MDM9x07 4G WiFi 라우터의 LTE 밴드를 잠그고, 풀고, 상태를
확인하는 도구입니다. 화면 언어는 한국어 / English / 中文 / 日本語로 전환할 수
있습니다.

## 0. 전체 그림 (먼저 이해하기)

```
[브라우저 PWA] --WebSocket--> [PC의 bridge.js :8898] --TCP 8899--> [라우터 bandctl] --QMI--> [MDM9x07 모뎀]
```

- 브라우저 JavaScript는 raw TCP 소켓을 열 수 없습니다. 그래서 PC에서
  `bridge.js`가 중간 다리 역할을 합니다. **bridge.js가 꺼져 있으면 PWA는
  라우터와 통신할 수 없습니다.**
- 라우터에서는 `bandctl serve --port 8899`가 명령을 받아 QMI로 모뎀을
  제어합니다.
- 명령은 한 줄에 하나씩 보내고, 응답은 `OK` 또는 `ERR ...` 줄로 끝납니다.
  PWA 아래쪽 터미널에서 이 원문을 그대로 볼 수 있습니다.

## 가장 간단한 방법 — 라우터에서 직접 실행 (PC 불필요, 권장)

전용 웹서버 `ctl-web`를 라우터에서 실행하면 PC 없이 폰/PC 브라우저로
라우터에 직접 접속해서 쓸 수 있습니다. PWA 파일이 ctl-web 바이너리 안에
내장되어 있어서, 라우터에 올릴 파일은 `bandctl`과 `ctl-web` 두 개뿐입니다.

```sh
# PC에서 한 번만: 라우터에 올리고 두 서버 켜기
adb push bandctl-arm /data/tools/bandctl
adb push ctl-web-arm /data/tools/ctl-web
adb shell chmod +x /data/tools/bandctl /data/tools/ctl-web
adb shell "mkdir -p /data/tools/logs; /data/tools/bandctl serve --port 8899 --state /data/tools/bandctl-orig.state > /data/tools/logs/bandctl.log 2>&1 &"
adb shell "/data/tools/ctl-web --port 8080 > /data/tools/logs/ctl-web.log 2>&1 &"
```

그다음 폰/PC 브라우저에서 **`http://<라우터IP>:8080/`** 접속 →
**연결하기** 클릭. 라우터 IP와 포트는 자동으로 채워지고 잠깁니다
(대상이 라우터 자신으로 고정). 이후 밴드 선택·적용·복구는 아래
4~6단계와 같습니다.

- 실행이 안 되면 `ctl-web-arm-softfloat` / `bandctl-arm-softfloat`를 쓰세요.
- 기본 웹 UI(GoAhead 등)가 80번 포트를 쓰고 있어서 ctl-web 기본값은
  8080입니다. 80이 비어 있으면 `--port 80`도 가능합니다.
- 토큰을 쓰려면 bandctl 쪽에 `--token`을 거세요. PWA에서 같은 토큰을
  입력하면 됩니다.
- 파일과 로그는 `/data/tools/`에 있어 재부팅해도 남습니다. 다만 서버
  자동실행은 아직 없어서, 재부팅 후에는 두 서버를 다시 켜야 합니다
  (install-router.sh 재실행). 자동실행은 펌웨어의 init 스크립트 위치를
  확인한 뒤 넣을 수 있습니다.
- LAN IP(http) 접속이라 PWA "설치"와 오프라인 캐시는 브라우저 정책상
  제한될 수 있습니다. 홈 화면 바로가기는 만들 수 있고, 제어 기능은
  그대로 동작합니다.

### GoAhead에 파일만 올리면 안 되나요?

정적 파일만으로는 안 됩니다. 브라우저가 raw TCP 8899에 직접 연결할 수
없어서, WebSocket/HTTP를 TCP로 중계하는 프로그램이 반드시 필요합니다.
GoAhead CGI로 중계 프로그램을 붙이는 방법도 있지만 펌웨어의 CGI 설정에
의존합니다. ctl-web는 그 중계와 PWA 서빙을 한 바이너리로 처리하고,
기존 GoAhead 관리 페이지(80번)는 건드리지 않습니다.

아래 1~3단계는 PC에서 bridge.js를 쓰는 방법입니다. 라우터에 ctl-web를
올릴 수 없을 때의 대안으로 보세요.

## 1. 준비물 (PC bridge 방식)

| 준비물 | 용도 | 확인 방법 |
|---|---|---|
| MDM9x07 라우터 + SIM | 제어 대상 | 전원 켜고 WiFi 접속 가능 상태 |
| adb가 되는 PC | 라우터에 bandctl 올리기 | `adb devices`에 기기가 보임 |
| Node.js 18 이상 (같은 PC) | bridge.js 실행 | `node --version` |
| 브라우저 (Chrome/Edge/Safari 등) | PWA 화면 | PC 또는 같은 WiFi의 폰/태블릿 |
| `bandctl-arm` 파일 | 라우터용 실행 파일 | repo 루트에 있음 (안 되면 `bandctl-arm-softfloat`) |
| `pwa/` 폴더 | PWA + bridge | repo의 `pwa/` 또는 zip 압축 해제 |

PC와 라우터는 **같은 WiFi/LAN**에 있어야 합니다. 라우터 IP는 보통
`192.168.1.1`, `192.168.0.1`, `192.168.8.1` 중 하나이며, PC의 기본
게이트웨이 주소가 곧 라우터 IP인 경우가 많습니다.

- Windows: `ipconfig` → "기본 게이트웨이"
- macOS/Linux: `ip route` 또는 `netstat -rn` → default 게이트웨이

## 2. 1단계 — 라우터에 bandctl 올리고 서버 켜기

PC 터미널에서 (repo 루트 폴더 기준):

```sh
# 1) 라우터에 파일 올리기
adb push bandctl-arm /data/tools/bandctl
adb shell chmod +x /data/tools/bandctl

# 2) QMI 채널이 잡히는지 먼저 확인 (중요)
adb shell /data/tools/bandctl probe
adb shell /data/tools/bandctl get
adb shell /data/tools/bandctl status
```

- `probe`에서 어떤 `/dev/...`가 "QMI OK"로 나오는지 확인하세요.
- `get`/`status`가 현재 밴드 설정과 등록 상태를 보여주면 정상입니다.
- 실행 파일이 안 돌면(Exec format error 등) `bandctl-arm-softfloat`로
  다시 push 해 보세요.

```sh
# 3) TCP 서버를 백그라운드로 켜기
adb shell "mkdir -p /data/tools/logs; /data/tools/bandctl serve --port 8899 --state /data/tools/bandctl-orig.state > /data/tools/logs/bandctl.log 2>&1 &"

# 4) 켜졌는지 확인
adb shell "cat /data/tools/logs/bandctl.log"
```

로그에 `serving on ...:8899` 같은 줄이 있으면 준비 완료입니다.
토큰(비밀번호)을 걸고 싶으면 이렇게 켜세요. 이 경우 PWA에서 토큰을
입력해야 합니다.

```sh
adb shell "/data/tools/bandctl serve --port 8899 --token 원하는토큰 --state /data/tools/bandctl-orig.state > /data/tools/logs/bandctl.log 2>&1 &"
```

> 주의: 파일은 `/data/tools/`에 남아 있지만, 라우터를 재부팅하면 서버는
> 꺼진 상태가 됩니다. 다시 쓰려면 서버 켜기 명령을 다시 실행하세요. (밴드 설정 자체는 아래 "재부팅 후에도
> 유지"를 켜지 않은 한 재부팅 시 원래대로 돌아갑니다.)

선택 확인: PC에서 `nc <라우터IP> 8899`로 접속해 `STATUS`라고 치면
응답이 오고 `OK`로 끝나야 합니다. `QUIT`으로 빠져나오세요.

## 3. 2단계 — PC에서 bridge 켜기

```sh
cd pwa
node bridge.js
```

```
bandctl PWA bridge: http://127.0.0.1:8898/
라우터에서는 먼저:  /data/tools/bandctl serve --port 8899
```

이 터미널 창은 **켜 둔 채로** 두세요. 끄려면 Ctrl+C.

폰/태블릿 브라우저로도 접속하려면:

```sh
node bridge.js --listen 0.0.0.0
```

이 경우 폰에서 `http://<PC의 IP>:8898`로 접속합니다. 단, 같은 네트워크의
누구나 이 페이지를 통해 모뎀을 제어할 수 있게 되므로, 이때는 라우터
bandctl에 `--token`을 거는 것을 권장합니다. PC 방화벽이 Node.js 수신
연결을 막으면 허용해 주세요.

8898 포트가 이미 쓰이고 있으면 `node bridge.js --port 9000`처럼 바꾸세요.

## 4. 3단계 — 브라우저에서 연결하기

1. 브라우저에서 `http://127.0.0.1:8898` 접속
   (폰이면 `http://<PC의 IP>:8898`)
2. 오른쪽 위에서 언어 선택 (한국어/English/中文/日本語). 선택은 저장됩니다.
3. **라우터 IP** 입력 (예: `192.168.1.1`), **TCP 포트**는 `8899` 그대로.
4. 토큰을 설정한 경우에만 토큰 입력 (저장되지 않습니다).
5. **연결하기** 버튼 클릭.

연결되면 오른쪽 위 배지가 "연결됨"으로 바뀌고, 현재 상태를 자동으로 한 번
읽어 옵니다. 위쪽 카드에서 다음을 확인하세요.

- **망 등록**: 등록됨/망 찾는 중/등록 안 됨, 데이터 붙음 여부
- **접속 중인 밴드**: 지금 실제로 붙어 있는 LTE 밴드와 채널(EARFCN), 대역폭
- **허용된 LTE 밴드**: 지금 모뎀이 쓰도록 허용된 밴드 목록
- **통신사 (PLMN)**, **모뎀 전원 상태**, **마지막 명령 결과**

아래 터미널에는 이런 원문이 찍힙니다.

```
> STATUS
< STATUS reg=registered cs_attach=1 ps_attach=1 rats=LTE
< STATUS plmn=450-05 name=SKTelecom
< RF rat=LTE band=3 channel=1650
< RF rat=LTE bandwidth=5
< STATUS operating_mode=online
< OK
> GET
< PREF mode_pref=0x0010 (LTE )
< PREF lte_band_pref=0x0000000000000045 bands=1,3,7
< OK
```

`>`가 보낸 명령, `<`가 라우터 응답입니다. 문제가 생기면 이 터미널 내용을
**복사** 버튼으로 복사해 공유하면 원인 파악이 빠릅니다.

## 5. 4단계 — 밴드 잠그기 (예: Band 3만 쓰기)

1. "LTE 밴드 고르기"에서 **B3** 버튼을 눌러 켭니다.
   (여러 개 켜면 그 밴드들만 허용됩니다. 초록 테두리는 지금 허용된 밴드,
   파란색이 이번에 선택한 밴드입니다.)
2. 옵션 확인:
   - **재부팅 후에도 유지**: 기본 꺼짐 권장. 꺼져 있으면 라우터 재부팅 시
     원래 설정으로 돌아가므로, 잘못 잠가도 재부팅으로 복구됩니다.
   - **적용 후 망 재검색 생략**: 기본 꺼짐. 켜면 적용 후 망을 다시 찾지
     않습니다 (보통은 꺼 두세요).
3. 버튼 아래 "보낼 명령: `SET LTE 3`" 미리보기를 확인합니다.
4. **선택한 밴드만 쓰도록 적용** 클릭 → 확인 창에서 확인.
5. 결과 문장과 카드를 확인합니다. 예: "LTE 밴드 3만 쓰도록 적용했습니다.
   재부팅하면 원래대로 돌아갑니다. 망을 다시 찾고 있습니다…"
6. 몇 초 뒤 **상태 새로고침**을 눌러, 접속 중인 밴드가 B3인지, 망 등록이
   "등록됨"인지 확인합니다.

적용 직후 데이터 연결이 잠시 끊기는 것은 정상입니다. 선택한 밴드에
커버리지가 없으면 "등록 안 됨" 상태가 됩니다. 그럴 때는 아래 복구를
쓰세요.

## 6. 복구와 모뎀 제어

| 버튼 | 보내는 명령 | 하는 일 |
|---|---|---|
| 상태 새로고침 | `STATUS` | 등록 상태·접속 밴드·통신사 다시 읽기 |
| 밴드 설정 읽기 | `GET` | 허용 밴드/방식 다시 읽기 |
| 망 다시 찾기 | `SEARCH` | 셀 재검색 강제 |
| 원래 설정으로 복구 | `RESET` | 처음 밴드를 바꾸기 전 설정으로 되돌리기 |
| 전 밴드·전 방식 허용 | `RESET ALL` | 모든 밴드와 GSM/UMTS/LTE 등 전부 허용 |
| 모뎀 켜기 (RF ON) | `MODEM ONLINE` | RF 켜기 |
| 모뎀 끄기 (RF OFF) | `MODEM LOWPOWER` | RF 끄기 (데이터 끊김) |
| 모뎀 재시작 | `MODEM RESET` | 모뎀 리셋 (잠시 끊김) |
| 도움말 | `HELP` | 명령 목록을 터미널에 표시 |

망에 붙지 못하게 됐을 때 복구 순서:

1. **원래 설정으로 복구** 클릭 → 몇 초 뒤 상태 새로고침.
2. 그래도 안 되면 **전 밴드·전 방식 허용** 클릭.
3. 그래도 안 되면 라우터 재부팅 ("재부팅 후에도 유지"를 켜지 않았다면
   설정이 원래대로 돌아갑니다). 재부팅 후에는 2단계(bandctl 서버 켜기)를
   다시 해야 PWA가 연결됩니다.

## 7. 앱으로 설치하기 (선택)

PC 브라우저에서 `http://127.0.0.1:8898`로 접속하면 "앱으로 설치" 버튼이
나타날 수 있습니다. 설치하면 바탕화면/시작 메뉴에서 앱처럼 열 수 있고,
화면 자체는 오프라인에서도 열립니다. 단, 실제 제어는 bridge.js와 라우터
bandctl이 켜져 있을 때만 됩니다.

폰에서 LAN IP(http)로 접속한 경우 브라우저 정책상 설치/오프라인 기능이
제한될 수 있지만, 화면과 제어는 그대로 동작합니다.

## 8. 자주 생기는 문제

| 증상 | 확인할 것 |
|---|---|
| "연결하지 못했습니다" | bridge.js가 켜져 있는지, 라우터에서 `bandctl serve`가 돌고 있는지(`adb shell cat /data/tools/logs/bandctl.log`), 라우터 IP/포트 8899가 맞는지, PC가 라우터 WiFi에 붙어 있는지 |
| 터미널에 `ERR bridge cannot connect to ...` | bridge는 떴지만 라우터 TCP 8899에 못 닿은 경우. 위와 동일하게 확인 |
| `ERR authentication required` | 라우터에 `--token`이 걸려 있음. PWA 토큰 칸에 같은 토큰 입력 후 다시 연결 |
| `ERR ... transport failure` | 모뎀이 QMI 응답을 안 함. `adb shell /data/tools/bandctl probe`로 채널 확인. 펌웨어의 qmuxd가 채널을 잡고 있으면 다른 `smdcntlN`을 쓰거나 RF 테스트 중 qmuxd/데이터 스택을 멈춰야 할 수 있음 |
| `ERR ... qmi-error=...` | 모뎀이 거부함. 지원하지 않는 밴드일 가능성이 큼. 허용 밴드 카드와 터미널 원문 확인 |
| 적용했는데 허용 밴드가 다르게 보임 | 펌웨어가 지원 안 하는 밴드를 조용히 제외한 경우. **밴드 설정 읽기**로 실제 적용값 확인 |
| 적용 후 "등록 안 됨" | 그 밴드에 커버리지 없음. 복구 버튼 사용 (6번) |
| 폰에서 페이지가 안 열림 | bridge를 `--listen 0.0.0.0`으로 켰는지, PC IP가 맞는지, PC 방화벽에서 Node 허용했는지, 폰이 같은 WiFi인지 |
| bridge 실행 시 포트 오류 | 8898 사용 중. `node bridge.js --port 9000`으로 변경하고 그 포트로 접속 |
| `node: command not found` | Node.js 설치 필요 (https://nodejs.org, LTS 권장) |
| 응답 시간 초과(30초) | 연결이 자동으로 끊김. 라우터 상태 확인 후 다시 연결 |

## 9. 안전 메모

- 밴드 잠금은 RF 테스트용입니다. 잘못 잠그면 데이터가 끊길 수 있으니,
  처음에는 "재부팅 후에도 유지"를 끈 상태로 테스트하세요.
- bridge를 `--listen 0.0.0.0`으로 열면 LAN의 누구나 제어할 수 있습니다.
  bandctl `--token`을 함께 쓰세요. 토큰은 PWA에 저장되지 않습니다.
- bridge는 bandctl 규격 명령만 통과시키고, 다른 웹사이트가 몰래 쓰는 것을
  Origin 검사로 막습니다.
