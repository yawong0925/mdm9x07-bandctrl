"use strict";
/* MDM9x07 bandctl PWA — 버튼 전용 클라이언트 (한국어/English/中文/日本語).
 * 규격: TCP 8899, 한 줄에 명령 하나, 응답은 OK / ERR ... 줄로 종료.
 * 브라우저는 raw TCP를 열 수 없으므로 bridge.js(WebSocket↔TCP)를 거친다. */

const BANDS = [[1,"2100 FDD"],[2,"1900 FDD"],[3,"1800 FDD"],[4,"AWS FDD"],[5,"850 FDD"],
  [7,"2600 FDD"],[8,"900 FDD"],[12,"700 FDD"],[13,"700 FDD"],[17,"700 FDD"],[18,"800 FDD"],
  [19,"800 FDD"],[20,"800 FDD"],[25,"1900 FDD"],[26,"850 FDD"],[28,"700 APT FDD"],[29,"700 SDL"],
  [30,"2300 WCS FDD"],[32,"1500 SDL"],[34,"2000 TDD"],[38,"2600 TDD"],[39,"1900 TDD"],
  [40,"2300 TDD"],[41,"2500 TDD"],[42,"3400 TDD"],[43,"3600 TDD"],[46,"5200 LAA TDD"],[48,"3500 CBRS TDD"]];
const LANGS = ["ko","en","zh","ja"];
const BW_MHZ = {0:"1.4",1:"3",2:"5",3:"10",4:"15",5:"20"}; // QmiNasDLBandwidth (LTE)

const I18N = {
ko:{
  title:"MDM9x07 밴드 컨트롤", subtitle:"bandctl TCP 8899 · 버튼 전용",
  connectTitle:"라우터 연결", routerIp:"라우터 IP", tcpPort:"TCP 포트",
  tokenLabel:"토큰 (설정한 경우만)", tokenPh:"없으면 비워 두세요",
  connect:"연결하기", disconnect:"연결 끊기", install:"앱으로 설치",
  connectHint:"브라우저는 raw TCP를 직접 열 수 없어서, 이 페이지를 띄운 <code>bridge.js</code>가 WebSocket ↔ TCP 8899를 중계합니다. 연결 버튼을 누르면 현재 상태를 자동으로 한 번 읽어 옵니다.",
  statusTitle:"지금 상태", stReg:"망 등록", stRf:"접속 중인 밴드", stPref:"허용된 LTE 밴드",
  stPlmn:"통신사 (PLMN)", stMode:"모뎀 전원 상태", stLast:"마지막 명령 결과",
  btnStatus:"상태 새로고침", btnGet:"밴드 설정 읽기", btnSearch:"망 다시 찾기", btnHelp:"도움말",
  bandTitle:"LTE 밴드 고르기",
  bandHint:"쓸 밴드만 눌러서 켜 주세요. 여러 개를 켜면 그 밴드들만 허용됩니다. 초록 테두리는 지금 허용된 밴드입니다. 기기가 지원하지 않는 밴드는 적용이 거부되거나 무시될 수 있습니다.",
  selCurrent:"현재 설정대로 선택", selClear:"선택 모두 지우기",
  tglPerm:"재부팅 후에도 유지", tglPermDesc:"끄면 재부팅 시 원래대로 돌아갑니다 (권장)",
  tglNosearch:"적용 후 망 재검색 생략", tglNosearchDesc:"끄면 적용 직후 망을 다시 찾습니다",
  apply:"선택한 밴드만 쓰도록 적용",
  recoveryTitle:"복구 · 모뎀 제어", btnReset:"원래 설정으로 복구", btnResetAll:"전 밴드·전 방식 허용",
  btnOnline:"모뎀 켜기 (RF ON)", btnLowpower:"모뎀 끄기 (RF OFF)", btnModemReset:"모뎀 재시작",
  recoveryHint:"밴드를 잘못 잠가 망에 붙지 못하면 <b>원래 설정으로 복구</b>를 누르거나, 유지 옵션을 켜지 않은 경우 라우터를 재부팅하면 돌아옵니다.",
  termTitle:"터미널", termRaw:"(원문 그대로)", copy:"복사", clear:"지우기",
  termHint:"<span class=\"tx-sample\">&gt;</span> 보낸 명령 · <span class=\"rx-sample\">&lt;</span> 라우터 응답 · 응답은 <code>OK</code> 또는 <code>ERR …</code> 줄로 끝납니다.",
  footer:"MDM9x07 bandctl PWA · 명령은 버튼으로만 보냅니다",
  badgeOff:"연결 안 됨", badgeOn:"연결됨", badgeBusy:"명령 실행 중…",
  summaryIdle:"아직 연결되지 않았습니다. 위에서 라우터 IP를 확인하고 연결하기를 눌러 주세요.",
  routerMode:"라우터에서 직접 실행 중입니다 (PC 불필요). 연결하기를 눌러 주세요.",
  running:"실행 중입니다: {cmd}", connecting:"{target} 에 연결 중입니다…", needIp:"라우터 IP를 입력해 주세요.",
  timeoutSummary:"응답이 없어 연결을 끊었습니다. 라우터 상태를 확인하고 다시 연결해 주세요.",
  disconnectedSummary:"연결이 끊겼습니다. 다시 연결하려면 연결하기를 눌러 주세요.",
  connectFailSummary:"연결하지 못했습니다. bridge.js가 실행 중인지, 라우터 IP와 포트(8899), 같은 네트워크인지 확인해 주세요.",
  selNone:"선택 없음", selCount:"{n}개 선택: {list}",
  previewNone:"보낼 명령: — (밴드를 먼저 골라 주세요)", previewCmd:"보낼 명령: {cmd}",
  confirmReset:"처음 밴드를 바꾸기 전의 원래 설정으로 되돌립니다. 계속할까요?",
  confirmResetAll:"모든 밴드와 모든 통신 방식(GSM/UMTS/LTE 등)을 허용합니다. 계속할까요?",
  confirmLowpower:"모뎀 RF를 끕니다. 데이터 연결이 끊깁니다. 계속할까요?",
  confirmModemReset:"모뎀을 재시작합니다. 연결이 잠시 끊깁니다. 계속할까요?",
  confirmApply:"LTE 밴드 {bands}만 쓰도록 적용합니다. 데이터 연결이 잠시 끊길 수 있습니다. 계속할까요?",
  selCurrentFail:"현재 설정이 전부 허용이거나 아직 읽지 못했습니다. 먼저 밴드 설정 읽기를 눌러 주세요.",
  termReady:"준비됐습니다. 라우터 IP를 확인하고 연결하기를 눌러 주세요.",
  termConnecting:"연결 시도: {target} (bridge 경유)", termGreeting:"라우터 bandctl에 연결됐습니다.",
  termTimeout:"응답 시간 초과(30초). 연결을 끊습니다. 다시 연결해 주세요.",
  termClosed:"연결이 끊겼습니다.", termWsError:"WebSocket 오류가 발생했습니다.",
  termUserClose:"사용자가 연결을 끊었습니다.", termCopied:"터미널 내용을 복사했습니다.", termCopyFail:"복사에 실패했습니다.",
  lastOk:"성공 · {cmd}", lastFail:"실패 · {cmd}", lastTimeout:"시간 초과", asOf:"{time} 기준",
  dataAttached:"데이터 붙음", dataNotAttached:"데이터 안 붙음", noService:"접속 없음",
  allAllowed:"전부 허용", none:"없음", channel:"채널 {n}", lteBand:"LTE 밴드 {n}",
  appliedAll:"모든 LTE 밴드만 쓰도록 적용했습니다.", appliedBands:"LTE 밴드 {list}만 쓰도록 적용했습니다.",
  durationPerm:"재부팅 후에도 유지됩니다.", durationCycle:"재부팅하면 원래대로 돌아갑니다.",
  resetSaved:"처음 바꾸기 전의 원래 설정으로 되돌렸습니다.",
  resetAll:"모든 밴드와 모든 통신 방식을 허용하도록 되돌렸습니다.",
  modemReset:"모뎀 재시작을 시작했습니다. 잠시 뒤 상태 새로고침을 눌러 주세요.",
  modemLow:"모뎀 RF를 껐습니다.", modemOnline:"모뎀 RF를 켰습니다.",
  modemOffline:"모뎀을 오프라인으로 전환했습니다.", modemAccepted:"모뎀 명령을 받아들였습니다.",
  searchingNow:"망을 다시 찾고 있습니다. 몇 초 뒤 상태 새로고침을 눌러 주세요.",
  regCamped:"망 등록: {reg}, 지금 LTE 밴드 {band}에 접속 중입니다.",
  regOnly:"망 등록: {reg} 상태입니다.", regSearching:"망 등록: {reg}입니다. 잠시 기다려 주세요.",
  regNoCoverage:"망 등록: {reg} 상태입니다. 허용 밴드에 커버리지가 없을 수 있습니다.",
  prefAll:"지금은 모든 LTE 밴드가 허용되어 있습니다.",
  prefBands:"지금 허용된 LTE 밴드는 {list}입니다.", prefNone:"지금 허용된 LTE 밴드가 없습니다.",
  modes:"허용된 통신 방식: {list}.", helpShown:"도움말을 아래 터미널에 표시했습니다.",
  genericOk:"명령이 정상 처리됐습니다.",
  errAuth:"토큰이 필요합니다. 라우터에 설정한 토큰을 입력하고 다시 연결해 주세요.",
  errTransport:"모뎀이 응답하지 않았습니다. 라우터에서 bandctl이 실행 중인지, QMI 채널이 맞는지 확인해 주세요.",
  errQmi:"모뎀이 명령을 거부했습니다 ({name}, {code}). 지원하지 않는 밴드일 수 있습니다.",
  errGeneric:"오류: {err}", errFailed:"명령이 실패했습니다. 아래 터미널 원문을 확인해 주세요.",
  reg:{registered:"등록됨","not-registered":"등록 안 됨",searching:"망 찾는 중","registration-denied":"등록 거부됨",unknown:"알 수 없음"},
  mode:{online:"켜짐 (RF ON)","low-power":"꺼짐 (RF OFF)",offline:"오프라인","factory-test":"공장 테스트",
    resetting:"재시작 중","shutting-down":"종료 중","persistent-low-power":"꺼짐 유지 (RF OFF)",
    "mode-only-low-power":"꺼짐 (RF OFF)",unknown:"알 수 없음"},
},
en:{
  title:"MDM9x07 Band Control", subtitle:"bandctl TCP 8899 · buttons only",
  connectTitle:"Connect to router", routerIp:"Router IP", tcpPort:"TCP port",
  tokenLabel:"Token (only if set)", tokenPh:"Leave empty if none",
  connect:"Connect", disconnect:"Disconnect", install:"Install app",
  connectHint:"Browsers cannot open raw TCP, so <code>bridge.js</code> (which serves this page) relays WebSocket ↔ TCP 8899. Pressing Connect also reads the current status once.",
  statusTitle:"Current status", stReg:"Network registration", stRf:"Serving band", stPref:"Allowed LTE bands",
  stPlmn:"Operator (PLMN)", stMode:"Modem power state", stLast:"Last command result",
  btnStatus:"Refresh status", btnGet:"Read band settings", btnSearch:"Search network again", btnHelp:"Help",
  bandTitle:"Choose LTE bands",
  bandHint:"Tap the bands you want to allow. Multiple selections allow only those bands. A green outline marks currently allowed bands. Unsupported bands may be rejected or ignored by the device.",
  selCurrent:"Select current settings", selClear:"Clear selection",
  tglPerm:"Keep after reboot", tglPermDesc:"Off: reboot restores the original settings (recommended)",
  tglNosearch:"Skip network search after applying", tglNosearchDesc:"Off: search for the network right after applying",
  apply:"Apply selected bands only",
  recoveryTitle:"Recovery · Modem control", btnReset:"Restore original settings", btnResetAll:"Allow all bands & modes",
  btnOnline:"Modem on (RF ON)", btnLowpower:"Modem off (RF OFF)", btnModemReset:"Restart modem",
  recoveryHint:"If a band lock leaves you with no service, press <b>Restore original settings</b>, or reboot the router if you did not enable “Keep after reboot”.",
  termTitle:"Terminal", termRaw:"(raw text)", copy:"Copy", clear:"Clear",
  termHint:"<span class=\"tx-sample\">&gt;</span> sent command · <span class=\"rx-sample\">&lt;</span> router reply · every reply ends with an <code>OK</code> or <code>ERR …</code> line.",
  footer:"MDM9x07 bandctl PWA · commands are sent by buttons only",
  badgeOff:"Not connected", badgeOn:"Connected", badgeBusy:"Running command…",
  summaryIdle:"Not connected yet. Check the router IP above and press Connect.",
  routerMode:"Running directly on the router (no PC needed). Press Connect.",
  running:"Running: {cmd}", connecting:"Connecting to {target}…", needIp:"Please enter the router IP.",
  timeoutSummary:"No reply, so the connection was closed. Check the router and connect again.",
  disconnectedSummary:"Disconnected. Press Connect to reconnect.",
  connectFailSummary:"Could not connect. Check that bridge.js is running, the router IP and port (8899) are right, and you are on the same network.",
  selNone:"Nothing selected", selCount:"{n} selected: {list}",
  previewNone:"Command to send: — (choose bands first)", previewCmd:"Command to send: {cmd}",
  confirmReset:"Restore the settings from before the first band change. Continue?",
  confirmResetAll:"Allow all bands and all modes (GSM/UMTS/LTE, etc.). Continue?",
  confirmLowpower:"Turn modem RF off. The data connection will drop. Continue?",
  confirmModemReset:"Restart the modem. The connection will drop briefly. Continue?",
  confirmApply:"Apply LTE band(s) {bands} only. The data connection may drop briefly. Continue?",
  selCurrentFail:"Current settings allow everything or have not been read yet. Press “Read band settings” first.",
  termReady:"Ready. Check the router IP and press Connect.",
  termConnecting:"Connecting: {target} (via bridge)", termGreeting:"Connected to bandctl on the router.",
  termTimeout:"Reply timed out (30s). Closing the connection; please reconnect.",
  termClosed:"Connection closed.", termWsError:"A WebSocket error occurred.",
  termUserClose:"Disconnected by user.", termCopied:"Terminal contents copied.", termCopyFail:"Copy failed.",
  lastOk:"OK · {cmd}", lastFail:"Failed · {cmd}", lastTimeout:"Timed out", asOf:"as of {time}",
  dataAttached:"data attached", dataNotAttached:"data not attached", noService:"no service",
  allAllowed:"all allowed", none:"none", channel:"channel {n}", lteBand:"LTE band {n}",
  appliedAll:"Applied: all LTE bands allowed.", appliedBands:"Applied: LTE band(s) {list} only.",
  durationPerm:"This persists across reboots.", durationCycle:"A reboot restores the original settings.",
  resetSaved:"Restored the settings from before the first change.",
  resetAll:"Restored: all bands and all modes allowed.",
  modemReset:"Modem restart started. Press Refresh status in a few seconds.",
  modemLow:"Modem RF turned off.", modemOnline:"Modem RF turned on.",
  modemOffline:"Modem switched to offline.", modemAccepted:"Modem accepted the command.",
  searchingNow:"Searching for the network. Press Refresh status in a few seconds.",
  regCamped:"Registration: {reg}; now camped on LTE band {band}.",
  regOnly:"Registration: {reg}.", regSearching:"Registration: {reg}. Please wait a moment.",
  regNoCoverage:"Registration: {reg}. The allowed bands may have no coverage here.",
  prefAll:"All LTE bands are currently allowed.",
  prefBands:"Currently allowed LTE bands: {list}.", prefNone:"No LTE bands are currently allowed.",
  modes:"Allowed modes: {list}.", helpShown:"Help is shown in the terminal below.",
  genericOk:"Command completed successfully.",
  errAuth:"A token is required. Enter the token set on the router and connect again.",
  errTransport:"The modem did not respond. Check that bandctl is running on the router and the QMI channel is correct.",
  errQmi:"The modem rejected the command ({name}, {code}). The band may be unsupported.",
  errGeneric:"Error: {err}", errFailed:"The command failed. See the raw terminal output below.",
  reg:{registered:"registered","not-registered":"not registered",searching:"searching","registration-denied":"registration denied",unknown:"unknown"},
  mode:{online:"on (RF ON)","low-power":"off (RF OFF)",offline:"offline","factory-test":"factory test",
    resetting:"resetting","shutting-down":"shutting down","persistent-low-power":"off, persistent (RF OFF)",
    "mode-only-low-power":"off (RF OFF)",unknown:"unknown"},
},
zh:{
  title:"MDM9x07 频段控制", subtitle:"bandctl TCP 8899 · 仅按钮操作",
  connectTitle:"连接路由器", routerIp:"路由器 IP", tcpPort:"TCP 端口",
  tokenLabel:"令牌（仅在已设置时）", tokenPh:"没有则留空",
  connect:"连接", disconnect:"断开连接", install:"安装为应用",
  connectHint:"浏览器无法直接打开 raw TCP，因此由提供本页面的 <code>bridge.js</code> 中继 WebSocket ↔ TCP 8899。点击连接后会自动读取一次当前状态。",
  statusTitle:"当前状态", stReg:"网络注册", stRf:"当前驻留频段", stPref:"允许的 LTE 频段",
  stPlmn:"运营商 (PLMN)", stMode:"调制解调器电源状态", stLast:"上一条命令结果",
  btnStatus:"刷新状态", btnGet:"读取频段设置", btnSearch:"重新搜索网络", btnHelp:"帮助",
  bandTitle:"选择 LTE 频段",
  bandHint:"点按要允许的频段。选择多个时仅允许这些频段。绿色边框表示当前已允许的频段。设备不支持的频段可能被拒绝或忽略。",
  selCurrent:"按当前设置选择", selClear:"清除选择",
  tglPerm:"重启后保持", tglPermDesc:"关闭时，重启后恢复原始设置（推荐）",
  tglNosearch:"应用后跳过网络搜索", tglNosearchDesc:"关闭时，应用后立即重新搜索网络",
  apply:"仅应用所选频段",
  recoveryTitle:"恢复 · 调制解调器控制", btnReset:"恢复原始设置", btnResetAll:"允许全部频段与模式",
  btnOnline:"开启调制解调器 (RF ON)", btnLowpower:"关闭调制解调器 (RF OFF)", btnModemReset:"重启调制解调器",
  recoveryHint:"如果锁频后无信号，请点击<b>恢复原始设置</b>；若未开启“重启后保持”，重启路由器也可恢复。",
  termTitle:"终端", termRaw:"（原文）", copy:"复制", clear:"清除",
  termHint:"<span class=\"tx-sample\">&gt;</span> 发送的命令 · <span class=\"rx-sample\">&lt;</span> 路由器回复 · 每条回复以 <code>OK</code> 或 <code>ERR …</code> 行结束。",
  footer:"MDM9x07 bandctl PWA · 命令仅通过按钮发送",
  badgeOff:"未连接", badgeOn:"已连接", badgeBusy:"命令执行中…",
  summaryIdle:"尚未连接。请确认上方路由器 IP，然后点击连接。",
  routerMode:"正在路由器上直接运行（无需 PC）。请点击连接。",
  running:"正在执行：{cmd}", connecting:"正在连接 {target}…", needIp:"请输入路由器 IP。",
  timeoutSummary:"无回复，已断开连接。请检查路由器后重新连接。",
  disconnectedSummary:"连接已断开。点击连接可重新连接。",
  connectFailSummary:"连接失败。请确认 bridge.js 正在运行、路由器 IP 与端口（8899）正确，且在同一网络内。",
  selNone:"未选择", selCount:"已选 {n} 个：{list}",
  previewNone:"将发送的命令：—（请先选择频段）", previewCmd:"将发送的命令：{cmd}",
  confirmReset:"恢复到首次修改频段前的原始设置。继续吗？",
  confirmResetAll:"允许全部频段和全部模式（GSM/UMTS/LTE 等）。继续吗？",
  confirmLowpower:"关闭调制解调器 RF，数据连接将中断。继续吗？",
  confirmModemReset:"重启调制解调器，连接将短暂中断。继续吗？",
  confirmApply:"仅应用 LTE 频段 {bands}。数据连接可能短暂中断。继续吗？",
  selCurrentFail:"当前设置为全部允许，或尚未读取。请先点击“读取频段设置”。",
  termReady:"已就绪。请确认路由器 IP，然后点击连接。",
  termConnecting:"正在连接：{target}（经 bridge）", termGreeting:"已连接到路由器上的 bandctl。",
  termTimeout:"回复超时（30 秒），已断开连接，请重新连接。",
  termClosed:"连接已断开。", termWsError:"WebSocket 发生错误。",
  termUserClose:"用户已断开连接。", termCopied:"终端内容已复制。", termCopyFail:"复制失败。",
  lastOk:"成功 · {cmd}", lastFail:"失败 · {cmd}", lastTimeout:"超时", asOf:"更新于 {time}",
  dataAttached:"数据已附着", dataNotAttached:"数据未附着", noService:"无服务",
  allAllowed:"全部允许", none:"无", channel:"信道 {n}", lteBand:"LTE 频段 {n}",
  appliedAll:"已应用：允许全部 LTE 频段。", appliedBands:"已应用：仅 LTE 频段 {list}。",
  durationPerm:"重启后仍保持。", durationCycle:"重启后恢复原始设置。",
  resetSaved:"已恢复到首次修改前的原始设置。",
  resetAll:"已恢复：允许全部频段和全部模式。",
  modemReset:"调制解调器已开始重启。几秒后请点击刷新状态。",
  modemLow:"调制解调器 RF 已关闭。", modemOnline:"调制解调器 RF 已开启。",
  modemOffline:"调制解调器已切换为离线。", modemAccepted:"调制解调器已接受命令。",
  searchingNow:"正在重新搜索网络。几秒后请点击刷新状态。",
  regCamped:"网络注册：{reg}，当前驻留在 LTE 频段 {band}。",
  regOnly:"网络注册：{reg}。", regSearching:"网络注册：{reg}，请稍候。",
  regNoCoverage:"网络注册：{reg}。允许的频段在此处可能无覆盖。",
  prefAll:"当前允许全部 LTE 频段。",
  prefBands:"当前允许的 LTE 频段：{list}。", prefNone:"当前未允许任何 LTE 频段。",
  modes:"允许的模式：{list}。", helpShown:"帮助已显示在下方终端中。",
  genericOk:"命令执行成功。",
  errAuth:"需要令牌。请输入路由器上设置的令牌后重新连接。",
  errTransport:"调制解调器无响应。请确认路由器上 bandctl 正在运行且 QMI 通道正确。",
  errQmi:"调制解调器拒绝了命令（{name}，{code}）。该频段可能不受支持。",
  errGeneric:"错误：{err}", errFailed:"命令失败。请查看下方终端原文。",
  reg:{registered:"已注册","not-registered":"未注册",searching:"正在搜索网络","registration-denied":"注册被拒绝",unknown:"未知"},
  mode:{online:"开启 (RF ON)","low-power":"关闭 (RF OFF)",offline:"离线","factory-test":"工厂测试",
    resetting:"重启中","shutting-down":"关机中","persistent-low-power":"持续关闭 (RF OFF)",
    "mode-only-low-power":"关闭 (RF OFF)",unknown:"未知"},
},
ja:{
  title:"MDM9x07 バンドコントロール", subtitle:"bandctl TCP 8899 · ボタンのみ",
  connectTitle:"ルーターに接続", routerIp:"ルーター IP", tcpPort:"TCP ポート",
  tokenLabel:"トークン（設定した場合のみ）", tokenPh:"なければ空欄のまま",
  connect:"接続する", disconnect:"切断する", install:"アプリとしてインストール",
  connectHint:"ブラウザは raw TCP を直接開けないため、このページを配信する <code>bridge.js</code> が WebSocket ↔ TCP 8899 を中継します。接続ボタンを押すと現在の状態を自動で一度読み取ります。",
  statusTitle:"現在の状態", stReg:"ネットワーク登録", stRf:"接続中のバンド", stPref:"許可された LTE バンド",
  stPlmn:"通信事業者 (PLMN)", stMode:"モデム電源状態", stLast:"最後のコマンド結果",
  btnStatus:"状態を更新", btnGet:"バンド設定を読む", btnSearch:"ネットワークを再検索", btnHelp:"ヘルプ",
  bandTitle:"LTE バンドを選ぶ",
  bandHint:"使いたいバンドだけをタップして有効にしてください。複数選ぶとそのバンドだけが許可されます。緑の枠は現在許可されているバンドです。端末が対応していないバンドは拒否または無視される場合があります。",
  selCurrent:"現在の設定どおりに選択", selClear:"選択をすべて消す",
  tglPerm:"再起動後も保持", tglPermDesc:"オフの場合、再起動で元の設定に戻ります（推奨）",
  tglNosearch:"適用後のネットワーク再検索を省略", tglNosearchDesc:"オフの場合、適用直後にネットワークを再検索します",
  apply:"選択したバンドのみ適用",
  recoveryTitle:"復旧 · モデム制御", btnReset:"元の設定に戻す", btnResetAll:"全バンド・全方式を許可",
  btnOnline:"モデム ON (RF ON)", btnLowpower:"モデム OFF (RF OFF)", btnModemReset:"モデム再起動",
  recoveryHint:"バンドを誤って固定して接続できなくなった場合は<b>元の設定に戻す</b>を押すか、「再起動後も保持」を有効にしていない場合はルーターを再起動してください。",
  termTitle:"ターミナル", termRaw:"（原文のまま）", copy:"コピー", clear:"消去",
  termHint:"<span class=\"tx-sample\">&gt;</span> 送信コマンド · <span class=\"rx-sample\">&lt;</span> ルーターの応答 · 応答は <code>OK</code> または <code>ERR …</code> 行で終わります。",
  footer:"MDM9x07 bandctl PWA · コマンドはボタンでのみ送信します",
  badgeOff:"未接続", badgeOn:"接続済み", badgeBusy:"コマンド実行中…",
  summaryIdle:"まだ接続されていません。上のルーター IP を確認して接続するを押してください。",
  routerMode:"ルーター上で直接実行中です（PC 不要）。接続するを押してください。",
  running:"実行中です：{cmd}", connecting:"{target} に接続中です…", needIp:"ルーター IP を入力してください。",
  timeoutSummary:"応答がないため接続を切りました。ルーターの状態を確認して再接続してください。",
  disconnectedSummary:"接続が切れました。再接続するには接続するを押してください。",
  connectFailSummary:"接続できませんでした。bridge.js が実行中か、ルーター IP とポート（8899）、同じネットワークかを確認してください。",
  selNone:"選択なし", selCount:"{n} 個選択：{list}",
  previewNone:"送信コマンド：—（先にバンドを選んでください）", previewCmd:"送信コマンド：{cmd}",
  confirmReset:"最初にバンドを変更する前の元の設定に戻します。続けますか？",
  confirmResetAll:"すべてのバンドとすべての方式（GSM/UMTS/LTE など）を許可します。続けますか？",
  confirmLowpower:"モデム RF を切ります。データ接続が切れます。続けますか？",
  confirmModemReset:"モデムを再起動します。接続が一時的に切れます。続けますか？",
  confirmApply:"LTE バンド {bands} のみを適用します。データ接続が一時的に切れる場合があります。続けますか？",
  selCurrentFail:"現在の設定が全許可か、まだ読み取っていません。先にバンド設定を読むを押してください。",
  termReady:"準備ができました。ルーター IP を確認して接続するを押してください。",
  termConnecting:"接続試行：{target}（bridge 経由）", termGreeting:"ルーターの bandctl に接続しました。",
  termTimeout:"応答タイムアウト（30秒）。接続を切ります。再接続してください。",
  termClosed:"接続が切れました。", termWsError:"WebSocket エラーが発生しました。",
  termUserClose:"ユーザーが接続を切りました。", termCopied:"ターミナルの内容をコピーしました。", termCopyFail:"コピーに失敗しました。",
  lastOk:"成功 · {cmd}", lastFail:"失敗 · {cmd}", lastTimeout:"タイムアウト", asOf:"{time} 時点",
  dataAttached:"データ接続済み", dataNotAttached:"データ未接続", noService:"接続なし",
  allAllowed:"すべて許可", none:"なし", channel:"チャネル {n}", lteBand:"LTE バンド {n}",
  appliedAll:"すべての LTE バンドのみを使うよう適用しました。", appliedBands:"LTE バンド {list} のみを使うよう適用しました。",
  durationPerm:"再起動後も保持されます。", durationCycle:"再起動すると元の設定に戻ります。",
  resetSaved:"最初に変更する前の元の設定に戻しました。",
  resetAll:"すべてのバンドとすべての方式を許可するよう戻しました。",
  modemReset:"モデムの再起動を開始しました。しばらくして状態を更新を押してください。",
  modemLow:"モデム RF を切りました。", modemOnline:"モデム RF を入れました。",
  modemOffline:"モデムをオフラインに切り替えました。", modemAccepted:"モデムがコマンドを受け付けました。",
  searchingNow:"ネットワークを再検索しています。数秒後に状態を更新を押してください。",
  regCamped:"ネットワーク登録：{reg}、現在 LTE バンド {band} に接続中です。",
  regOnly:"ネットワーク登録：{reg} の状態です。", regSearching:"ネットワーク登録：{reg}です。しばらくお待ちください。",
  regNoCoverage:"ネットワーク登録：{reg} の状態です。許可バンドにカバレッジがない可能性があります。",
  prefAll:"現在はすべての LTE バンドが許可されています。",
  prefBands:"現在許可されている LTE バンドは {list} です。", prefNone:"現在許可されている LTE バンドはありません。",
  modes:"許可された方式：{list}。", helpShown:"ヘルプを下のターミナルに表示しました。",
  genericOk:"コマンドが正常に処理されました。",
  errAuth:"トークンが必要です。ルーターに設定したトークンを入力して再接続してください。",
  errTransport:"モデムが応答しませんでした。ルーターで bandctl が実行中か、QMI チャネルが正しいか確認してください。",
  errQmi:"モデムがコマンドを拒否しました（{name}、{code}）。対応していないバンドの可能性があります。",
  errGeneric:"エラー：{err}", errFailed:"コマンドが失敗しました。下のターミナル原文を確認してください。",
  reg:{registered:"登録済み","not-registered":"未登録",searching:"ネットワーク検索中","registration-denied":"登録拒否",unknown:"不明"},
  mode:{online:"ON (RF ON)","low-power":"OFF (RF OFF)",offline:"オフライン","factory-test":"工場テスト",
    resetting:"再起動中","shutting-down":"終了中","persistent-low-power":"OFF 維持 (RF OFF)",
    "mode-only-low-power":"OFF (RF OFF)",unknown:"不明"},
}};

function t(lang,key,vars){
  const dict=I18N[lang]||I18N.ko;
  let s=dict[key]!==undefined?dict[key]:(I18N.ko[key]||key);
  if(vars) for(const k of Object.keys(vars)) s=s.split("{"+k+"}").join(String(vars[k]));
  return s;
}

function buildSetCommand(selected, permanent, nosearch){
  const bands=[...selected].sort((a,b)=>a-b);
  if(!bands.length) return null;
  let cmd="SET LTE "+bands.join(",");
  if(permanent) cmd+=" PERMANENT";
  if(nosearch) cmd+=" NOSEARCH";
  return cmd;
}

/* 응답 줄들을 상태 객체로 해석한다. 모르는 줄은 무시(터미널에는 원문 표시). */
function parseReply(lines){
  const s={};
  for(const line of lines){
    let m;
    if((m=line.match(/^PREF mode_pref=0x[0-9a-fA-F]+ \((.*)\)$/))){
      s.modes=m[1].trim().split(/\s+/).filter(Boolean);
    }else if((m=line.match(/^PREF lte_band_pref=(0x[0-9a-fA-F]+) bands=(\S+)$/))){
      s.lteMask=m[1];
      s.prefBands = m[2]==="ALL" ? "ALL" : (m[2]==="(none)" ? [] : m[2].split(",").map(Number));
    }else if((m=line.match(/^STATUS reg=(\S+) cs_attach=(\d+) ps_attach=(\d+) rats=(\S*)$/))){
      s.reg=m[1]; s.csAttach=m[2]==="1"; s.psAttach=m[3]==="1";
      s.rats=m[4]?m[4].split(","):[];
    }else if((m=line.match(/^STATUS plmn=(\S+) name=(.*)$/))){
      s.plmn=m[1]; s.plmnName=m[2].trim();
    }else if((m=line.match(/^STATUS operating_mode=(\S+)$/))){
      s.operatingMode=m[1];
    }else if((m=line.match(/^RF rat=LTE band=(\d+) channel=(\d+)$/))){
      s.rfBand=Number(m[1]); s.rfChannel=Number(m[2]);
    }else if((m=line.match(/^RF rat=(\S+) band_class=(\d+) channel=(\d+)$/))){
      s.rfRat=m[1]; s.rfBandClass=Number(m[2]); s.rfChannel=Number(m[3]);
    }else if((m=line.match(/^RF rat=(\S+) bandwidth=(\d+)$/))){
      s.rfBandwidthRaw=Number(m[2]);
      s.rfBandwidthMHz = (m[1]==="LTE" && BW_MHZ[m[2]]!==undefined) ? BW_MHZ[m[2]] : null;
    }else if((m=line.match(/^SET LTE bands=(\S+) mask=(0x[0-9a-fA-F]+) applied \(duration=(\S+)\)$/))){
      s.appliedBands=m[1]==="ALL"?"ALL":m[1].split(",").map(Number);
      s.appliedMask=m[2]; s.duration=m[3];
    }else if((m=line.match(/^RESET \((.+)\) applied \(duration=(\S+)\)$/))){
      s.resetKind=m[1]; s.duration=m[2];
    }else if(/^SEARCH triggered/.test(line)){ s.search="triggered"; }
    else if(/^SEARCH low-power cycle done/.test(line)){ s.search="low-power-cycle"; }
    else if((m=line.match(/^MODEM (\S+) accepted$/))){ s.modemAction=m[1]; }
    else if((m=line.match(/^ERR (.+)$/))){ s.error=m[1]; }
  }
  return s;
}

function friendlyError(lang,err){
  if(!err) return "";
  if(/authentication required/.test(err)) return t(lang,"errAuth");
  if(/transport failure/.test(err)) return t(lang,"errTransport");
  const q=err.match(/qmi-error=(\S+) \((0x[0-9a-fA-F]+)\)/);
  if(q) return t(lang,"errQmi",{name:q[1],code:q[2]});
  return t(lang,"errGeneric",{err});
}

function summarize(lang,cmd,s,ok){
  if(!ok) return friendlyError(lang,s.error) || t(lang,"errFailed");
  const parts=[];
  if(s.appliedBands!==undefined){
    parts.push(s.appliedBands==="ALL"?t(lang,"appliedAll")
      :t(lang,"appliedBands",{list:s.appliedBands.join(", ")}));
    parts.push(t(lang,s.duration==="permanent"?"durationPerm":"durationCycle"));
  }
  if(s.resetKind!==undefined){
    parts.push(t(lang,s.resetKind.includes("saved")?"resetSaved":"resetAll"));
    parts.push(t(lang,s.duration==="permanent"?"durationPerm":"durationCycle"));
  }
  if(s.modemAction){
    parts.push(t(lang,{"reset":"modemReset","low-power":"modemLow","online":"modemOnline",
      "offline":"modemOffline"}[s.modemAction]||"modemAccepted"));
  }
  if(s.search) parts.push(t(lang,"searchingNow"));
  if(s.reg){
    const reg=(I18N[lang].reg[s.reg]||s.reg);
    if(s.rfBand) parts.push(t(lang,"regCamped",{reg,band:s.rfBand}));
    else if(s.reg==="registered") parts.push(t(lang,"regOnly",{reg}));
    else if(s.reg==="searching") parts.push(t(lang,"regSearching",{reg}));
    else parts.push(t(lang,"regNoCoverage",{reg}));
  }
  if(cmd==="GET" && s.prefBands!==undefined){
    parts.push(s.prefBands==="ALL"?t(lang,"prefAll")
      :s.prefBands.length?t(lang,"prefBands",{list:s.prefBands.join(", ")})
      :t(lang,"prefNone"));
    if(s.modes && s.modes.length) parts.push(t(lang,"modes",{list:s.modes.join(", ")}));
  }
  if(cmd==="HELP") parts.push(t(lang,"helpShown"));
  return parts.length?parts.join(" "):t(lang,"genericOk");
}

if(typeof module!=="undefined" && module.exports){
  module.exports={BANDS,LANGS,I18N,t,buildSetCommand,parseReply,friendlyError,summarize};
}

/* ---------------- 브라우저 UI ---------------- */
if(typeof document!=="undefined"){
const $=id=>document.getElementById(id);
const els={host:$("host"),port:$("port"),token:$("token"),connect:$("btnConnect"),
  disconnect:$("btnDisconnect"),install:$("btnInstall"),badge:$("connBadge"),
  badgeText:$("connBadgeText"),summary:$("summary"),updated:$("updatedAt"),
  stReg:$("stReg"),stRf:$("stRf"),stPref:$("stPref"),stPlmn:$("stPlmn"),
  stMode:$("stMode"),stLast:$("stLast"),bandGrid:$("bandGrid"),selCount:$("selCount"),
  apply:$("btnApply"),preview:$("applyPreview"),term:$("terminal"),
  tglPerm:$("tglPermanent"),tglNosearch:$("tglNosearch")};

let lang="ko";
let ws=null, connected=false, busy=false, rxBuf="", waiter=null, queue=Promise.resolve();
let selected=new Set(), mergedState={}, lastResult=null, summaryView={kind:"idle",key:"summaryIdle"};
let deferredInstall=null;

function saveSettings(){
  try{ localStorage.setItem("bandctl-pwa",JSON.stringify({
    host:els.host.value,port:els.port.value,selected:[...selected],lang,
    permanent:els.tglPerm.getAttribute("aria-pressed")==="true",
    nosearch:els.tglNosearch.getAttribute("aria-pressed")==="true"})); }catch(e){}
}
function loadSettings(){
  let s=null;
  try{ s=JSON.parse(localStorage.getItem("bandctl-pwa")||"null"); }catch(e){}
  if(s){
    if(s.host) els.host.value=s.host;
    if(s.port) els.port.value=s.port;
    if(Array.isArray(s.selected)) selected=new Set(s.selected.filter(n=>BANDS.some(b=>b[0]===n)));
    els.tglPerm.setAttribute("aria-pressed",String(!!s.permanent));
    els.tglNosearch.setAttribute("aria-pressed",String(!!s.nosearch));
    if(LANGS.includes(s.lang)) lang=s.lang;
  }
  if(!s || !LANGS.includes(s.lang)){
    const nav=(navigator.language||"ko").slice(0,2).toLowerCase();
    lang=LANGS.includes(nav)?nav:"ko";
  }
}

/* 터미널 */
function termLine(cls,prefix,text){
  const now=new Date(), p=n=>String(n).padStart(2,"0");
  const div=document.createElement("div");
  const tm=document.createElement("span"); tm.className="time";
  tm.textContent=p(now.getHours())+":"+p(now.getMinutes())+":"+p(now.getSeconds())+" ";
  const body=document.createElement("span"); body.className=cls; body.textContent=prefix+text;
  div.append(tm,body); els.term.appendChild(div);
  while(els.term.childNodes.length>600) els.term.removeChild(els.term.firstChild);
  els.term.scrollTop=els.term.scrollHeight;
}
const termTx=cmd=>termLine("tx","> ",cmd);
const termRx=line=>termLine(line==="OK"||line.startsWith("OK ")?"ok":line.startsWith("ERR")?"err":"rx","< ",line);
const termSys=(key,vars)=>termLine("sys","* ",t(lang,key,vars));

function renderSummary(){
  els.summary.className="summary "+summaryView.kind;
  els.summary.textContent=summaryView.result
    ? summarize(lang,summaryView.result.cmd,summaryView.result.state,summaryView.result.ok)
    : t(lang,summaryView.key,summaryView.vars);
}
function setSummary(kind,key,vars){ summaryView={kind,key,vars}; renderSummary(); }

function renderStats(){
  const s=mergedState;
  if(s.reg) els.stReg.textContent=(I18N[lang].reg[s.reg]||s.reg)+
    (s.rats&&s.rats.length?" · "+s.rats.join(","):"")+
    (s.psAttach?" · "+t(lang,"dataAttached"):s.reg==="registered"?" · "+t(lang,"dataNotAttached"):"");
  if(s.rfBand) els.stRf.textContent=t(lang,"lteBand",{n:s.rfBand})+" · "+t(lang,"channel",{n:s.rfChannel})+
    (s.rfBandwidthMHz?" · "+s.rfBandwidthMHz+" MHz":"");
  else if(s.rfRat) els.stRf.textContent=s.rfRat+" · "+t(lang,"channel",{n:s.rfChannel});
  else if(s.reg && s.reg!=="registered") els.stRf.textContent=t(lang,"noService");
  if(s.prefBands!==undefined)
    els.stPref.textContent=s.prefBands==="ALL"?t(lang,"allAllowed"):
      s.prefBands.length?s.prefBands.join(", "):t(lang,"none");
  if(s.plmn) els.stPlmn.textContent=(s.plmnName?s.plmnName+" · ":"")+s.plmn;
  if(s.operatingMode) els.stMode.textContent=I18N[lang].mode[s.operatingMode]||s.operatingMode;
  if(lastResult) els.stLast.textContent=lastResult.timeout?t(lang,"lastTimeout")
    :t(lang,lastResult.ok?"lastOk":"lastFail",{cmd:lastResult.cmd});
  if(s.updatedAt) els.updated.textContent=t(lang,"asOf",{time:s.updatedAt});
}

function refreshButtons(){
  document.querySelectorAll("button.cmd").forEach(b=>b.disabled=!connected||busy);
  els.apply.disabled=!connected||busy||selected.size===0;
  els.connect.disabled=connected||busy;
  els.disconnect.disabled=!connected;
  els.badge.className="badge "+(busy?"busy":connected?"on":"off");
  els.badgeText.textContent=t(lang,busy?"badgeBusy":connected?"badgeOn":"badgeOff");
}
function refreshSelection(){
  const pref=mergedState.prefBands;
  els.bandGrid.querySelectorAll(".band").forEach(btn=>{
    const b=Number(btn.dataset.band);
    btn.setAttribute("aria-pressed",String(selected.has(b)));
    btn.classList.toggle("current",Array.isArray(pref)&&pref.includes(b));
  });
  els.selCount.textContent=selected.size
    ? t(lang,"selCount",{n:selected.size,list:[...selected].sort((a,b)=>a-b).join(", ")})
    : t(lang,"selNone");
  const cmd=buildSetCommand(selected,
    els.tglPerm.getAttribute("aria-pressed")==="true",
    els.tglNosearch.getAttribute("aria-pressed")==="true");
  els.preview.textContent=cmd?t(lang,"previewCmd",{cmd}):t(lang,"previewNone");
  refreshButtons(); saveSettings();
}

function applyLang(next){
  lang=LANGS.includes(next)?next:"ko";
  document.documentElement.lang=lang==="zh"?"zh-CN":lang;
  document.title=t(lang,"title");
  document.querySelectorAll("[data-i18n]").forEach(el=>{ el.textContent=t(lang,el.dataset.i18n); });
  document.querySelectorAll("[data-i18n-html]").forEach(el=>{ el.innerHTML=t(lang,el.dataset.i18nHtml); });
  document.querySelectorAll("[data-i18n-ph]").forEach(el=>{ el.placeholder=t(lang,el.dataset.i18nPh); });
  document.querySelectorAll(".lang-switch button").forEach(btn=>
    btn.setAttribute("aria-pressed",String(btn.dataset.lang===lang)));
  renderSummary(); renderStats(); refreshSelection(); saveSettings();
}
document.querySelectorAll(".lang-switch button").forEach(btn=>
  btn.addEventListener("click",()=>applyLang(btn.dataset.lang)));

/* 명령 1개 전송 → OK/ERR/BYE 줄까지 수집. 큐로 직렬화해 응답이 섞이지 않게 한다. */
function sendCommand(cmd){
  const run=()=>new Promise(resolve=>{
    if(!connected||!ws||ws.readyState!==WebSocket.OPEN){
      resolve({cmd,lines:[],ok:false}); return;
    }
    busy=true; refreshButtons();
    setSummary("busy","running",{cmd:cmd.startsWith("AUTH ")?"AUTH":cmd});
    const lines=[];
    const done=(ok,timeout)=>{
      if(!waiter) return;
      clearTimeout(waiter.timer); waiter=null; busy=false;
      const state=parseReply(lines);
      Object.assign(mergedState,state);
      mergedState.updatedAt=new Date().toLocaleTimeString(
        lang==="zh"?"zh-CN":lang,{hour12:false});
      lastResult={cmd:cmd.startsWith("AUTH ")?"AUTH":cmd,ok,timeout:!!timeout};
      summaryView={kind:ok?"ok":"err",result:{cmd,state,ok}};
      renderSummary(); renderStats(); refreshSelection();
      resolve({cmd,lines,ok,state});
    };
    const timer=setTimeout(()=>{
      termSys("termTimeout");
      summaryView={kind:"err",key:"timeoutSummary"};
      done(false,true);
      if(ws) ws.close();
    },30000);
    waiter={lines,timer,finish:ok=>done(ok,false),abort:()=>done(false,false)};
    termTx(cmd.startsWith("AUTH ")?"AUTH ••••":cmd);
    ws.send(cmd+"\n");
  });
  queue=queue.then(run,run);
  return queue;
}

function onRxData(text){
  rxBuf+=text;
  let idx;
  while((idx=rxBuf.indexOf("\n"))>=0){
    const line=rxBuf.slice(0,idx).replace(/\r$/,"");
    rxBuf=rxBuf.slice(idx+1);
    if(line==="") continue;
    termRx(line);
    if(waiter){
      waiter.lines.push(line);
      if(line==="OK"||line.startsWith("OK ")||line==="BYE") waiter.finish(true);
      else if(line.startsWith("ERR")) waiter.finish(false);
    }else if(/^bandctl .* ready/.test(line)){
      termSys("termGreeting");
    }
  }
}

async function connect(){
  const host=els.host.value.trim(), port=els.port.value.trim()||"8899";
  if(!host){ setSummary("err","needIp"); els.host.focus(); return; }
  saveSettings();
  const proto=location.protocol==="https:"?"wss:":"ws:";
  const url=proto+"//"+location.host+"/ws?host="+encodeURIComponent(host)+"&port="+encodeURIComponent(port);
  busy=true; refreshButtons();
  setSummary("busy","connecting",{target:host+":"+port});
  termSys("termConnecting",{target:host+":"+port});
  ws=new WebSocket(url);
  ws.onmessage=ev=>onRxData(typeof ev.data==="string"?ev.data:"");
  ws.onerror=()=>termSys("termWsError");
  ws.onclose=()=>{
    const was=connected;
    connected=false; busy=false; ws=null; rxBuf="";
    if(waiter) waiter.abort();
    termSys("termClosed");
    if(summaryView.key!=="timeoutSummary")
      setSummary(was?"idle":"err",was?"disconnectedSummary":"connectFailSummary");
    refreshButtons();
  };
  ws.onopen=async()=>{
    connected=true; busy=false; refreshButtons();
    if(els.token.value){
      const r=await sendCommand("AUTH "+els.token.value);
      if(!r.ok) return;
    }
    await sendCommand("STATUS");
    await sendCommand("GET");
  };
}

/* 밴드 버튼 생성 */
for(const [num,desc] of BANDS){
  const btn=document.createElement("button");
  btn.type="button"; btn.className="band"; btn.dataset.band=num;
  btn.setAttribute("aria-pressed","false");
  btn.innerHTML='<span class="b-num">B'+num+'</span><span class="b-desc"></span>';
  btn.querySelector(".b-desc").textContent=desc;
  btn.addEventListener("click",()=>{
    selected.has(num)?selected.delete(num):selected.add(num);
    refreshSelection();
  });
  els.bandGrid.appendChild(btn);
}

document.querySelectorAll("button.cmd").forEach(btn=>{
  btn.addEventListener("click",()=>{
    if(btn.dataset.confirmKey && !confirm(t(lang,btn.dataset.confirmKey))) return;
    let full=btn.dataset.cmd;
    if(full.startsWith("RESET")){
      if(els.tglPerm.getAttribute("aria-pressed")==="true") full+=" PERMANENT";
      if(els.tglNosearch.getAttribute("aria-pressed")==="true") full+=" NOSEARCH";
    }
    sendCommand(full);
  });
});
els.apply.addEventListener("click",()=>{
  const cmd=buildSetCommand(selected,
    els.tglPerm.getAttribute("aria-pressed")==="true",
    els.tglNosearch.getAttribute("aria-pressed")==="true");
  if(!cmd) return;
  const bands=[...selected].sort((a,b)=>a-b).join(", ");
  if(!confirm(t(lang,"confirmApply",{bands}))) return;
  sendCommand(cmd);
});
for(const tgl of [els.tglPerm,els.tglNosearch]){
  tgl.addEventListener("click",()=>{
    tgl.setAttribute("aria-pressed",String(tgl.getAttribute("aria-pressed")!=="true"));
    refreshSelection();
  });
}
$("btnSelClear").addEventListener("click",()=>{ selected.clear(); refreshSelection(); });
$("btnSelCurrent").addEventListener("click",()=>{
  const pref=mergedState.prefBands;
  if(Array.isArray(pref)&&pref.length){
    selected=new Set(pref.filter(n=>BANDS.some(b=>b[0]===n)));
    refreshSelection();
  }else setSummary("idle","selCurrentFail");
});
els.connect.addEventListener("click",connect);
els.disconnect.addEventListener("click",()=>{ if(ws){ termSys("termUserClose"); ws.close(); } });
$("btnClearTerm").addEventListener("click",()=>{ els.term.textContent=""; });
$("btnCopyTerm").addEventListener("click",async()=>{
  try{ await navigator.clipboard.writeText(els.term.innerText); termSys("termCopied"); }
  catch(e){ termSys("termCopyFail"); }
});
for(const inp of [els.host,els.port]) inp.addEventListener("change",saveSettings);

/* PWA 설치 + 서비스 워커 (localhost/HTTPS에서만 동작) */
window.addEventListener("beforeinstallprompt",e=>{
  e.preventDefault(); deferredInstall=e; els.install.hidden=false;
});
els.install.addEventListener("click",async()=>{
  if(!deferredInstall) return;
  deferredInstall.prompt();
  await deferredInstall.userChoice;
  deferredInstall=null; els.install.hidden=true;
});
if("serviceWorker" in navigator && window.isSecureContext){
  navigator.serviceWorker.register("sw.js").catch(()=>{});
}

loadSettings();
applyLang(lang);
termSys("termReady");
/* 라우터 bandweb에서 서빙 중이면 대상은 라우터 자신으로 고정된다. */
fetch("bandweb.json",{cache:"no-store"}).then(r=>r.ok?r.json():null).then(info=>{
  if(info && info.mode==="router"){
    els.host.value=location.hostname;
    els.port.value=String(info.targetPort||8899);
    els.host.disabled=true; els.port.disabled=true;
    setSummary("idle","routerMode");
  }
}).catch(()=>{});
}
