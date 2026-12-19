#!/usr/bin/env node
"use strict";
/* bandctl PWA bridge — 의존성 없는 Node.js 서버.
 *
 * 브라우저 JavaScript는 raw TCP 소켓을 열 수 없으므로, 이 브리지가
 *   PWA (WebSocket)  <->  라우터 bandctl (TCP 8899, 줄 단위 명령)
 * 를 중계하고 PWA 파일도 함께 서빙한다.
 *
 * 사용법:
 *   node bridge.js                       # http://127.0.0.1:8898
 *   node bridge.js --listen 0.0.0.0      # 같은 LAN의 폰/태블릿에서도 접속
 *   node bridge.js --port 9000
 *
 * 보안: 기본은 127.0.0.1에만 바인딩한다. --listen 0.0.0.0으로 열면
 * 같은 네트워크의 누구나 이 페이지를 통해 모뎀을 제어할 수 있으므로
 * bandctl 쪽 토큰(--token) 사용을 권장한다. 명령은 규격 allowlist만 통과한다.
 */
const http = require("http");
const net = require("net");
const fs = require("fs");
const path = require("path");
const crypto = require("crypto");

const args = process.argv.slice(2);
function argVal(name, dflt) {
  const i = args.indexOf(name);
  return i >= 0 && args[i + 1] ? args[i + 1] : dflt;
}
const LISTEN = argVal("--listen", "127.0.0.1");
const PORT = parseInt(argVal("--port", "8898"), 10);
const ROOT = __dirname;

/* bandctl TCP 규격에 맞는 명령만 통과시킨다. */
const MODS = "(?: (?:PERMANENT|NOSEARCH))*";
const ALLOWED = [
  /^AUTH \S+$/,
  /^GET$/, /^STATUS$/, /^SEARCH$/, /^HELP$/, /^\?$/, /^QUIT$/, /^EXIT$/,
  new RegExp("^SET LTE \\d+(?:,\\d+)*" + MODS + "$"),
  new RegExp("^SET MASK 0x[0-9a-fA-F]+" + MODS + "$"),
  new RegExp("^RESET(?: ALL)?" + MODS + "$"),
  /^MODEM (?:RESET|LOWPOWER|ONLINE|OFFLINE)$/,
];
const isAllowed = line => ALLOWED.some(re => re.test(line));

const MIME = { ".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8",
  ".css": "text/css; charset=utf-8", ".webmanifest": "application/manifest+json",
  ".svg": "image/svg+xml", ".json": "application/json", ".png": "image/png" };

const server = http.createServer((req, res) => {
  let urlPath;
  try { urlPath = decodeURIComponent(new URL(req.url, "http://x").pathname); }
  catch (e) { res.writeHead(400); return res.end("bad request"); }
  if (urlPath === "/") urlPath = "/index.html";
  const file = path.normalize(path.join(ROOT, urlPath));
  if (!file.startsWith(ROOT + path.sep)) { res.writeHead(403); return res.end("forbidden"); }
  fs.readFile(file, (err, data) => {
    if (err) { res.writeHead(404); return res.end("not found"); }
    res.writeHead(200, {
      "Content-Type": MIME[path.extname(file)] || "application/octet-stream",
      "Cache-Control": path.basename(file) === "sw.js" ? "no-cache" : "no-store",
    });
    res.end(data);
  });
});

/* ---- WebSocket (RFC 6455) 최소 구현 ---- */
function wsAcceptKey(key) {
  return crypto.createHash("sha1")
    .update(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest("base64");
}
function wsFrame(opcode, payload) {
  const len = payload.length;
  let header;
  if (len < 126) { header = Buffer.from([0x80 | opcode, len]); }
  else if (len < 65536) {
    header = Buffer.alloc(4); header[0] = 0x80 | opcode; header[1] = 126;
    header.writeUInt16BE(len, 2);
  } else {
    header = Buffer.alloc(10); header[0] = 0x80 | opcode; header[1] = 127;
    header.writeBigUInt64BE(BigInt(len), 2);
  }
  return Buffer.concat([header, payload]);
}

server.on("upgrade", (req, socket) => {
  const fail = (code, msg) => { socket.write(`HTTP/1.1 ${code} ${msg}\r\n\r\n`); socket.destroy(); };
  let url;
  try { url = new URL(req.url, "http://x"); } catch (e) { return fail(400, "Bad Request"); }
  if (url.pathname !== "/ws") return fail(404, "Not Found");

  /* 다른 웹사이트가 이 브리지를 몰래 쓰지 못하게 Origin 호스트를 대조한다. */
  const origin = req.headers.origin;
  if (origin) {
    let originHost = "";
    try { originHost = new URL(origin).host; } catch (e) { /* 아래에서 거부 */ }
    if (originHost !== req.headers.host) return fail(403, "Forbidden");
  }
  const key = req.headers["sec-websocket-key"];
  if (!key) return fail(400, "Bad Request");

  const host = url.searchParams.get("host") || "";
  const port = parseInt(url.searchParams.get("port") || "8899", 10);
  if (!/^[A-Za-z0-9._-]+$/.test(host) || !(port >= 1 && port <= 65535))
    return fail(400, "Bad Target");

  socket.write(
    "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n" +
    "Connection: Upgrade\r\nSec-WebSocket-Accept: " + wsAcceptKey(key) + "\r\n\r\n");

  const sendText = text => { if (!socket.destroyed) socket.write(wsFrame(0x1, Buffer.from(text, "utf8"))); };
  const closeWs = () => { if (!socket.destroyed) { socket.write(wsFrame(0x8, Buffer.alloc(0))); socket.end(); } };

  const tcp = net.connect(port, host);
  tcp.setEncoding("utf8");
  tcp.on("data", chunk => sendText(chunk));
  tcp.on("error", err => {
    sendText(`ERR bridge cannot connect to ${host}:${port} (${err.code || err.message})\n`);
    closeWs();
  });
  tcp.on("close", closeWs);
  socket.on("close", () => tcp.destroy());
  socket.on("error", () => tcp.destroy());

  /* 클라이언트 프레임 파싱 (마스킹 필수, 단편화 누적) */
  let buf = Buffer.alloc(0), fragments = [];
  socket.on("data", chunk => {
    buf = Buffer.concat([buf, chunk]);
    for (;;) {
      if (buf.length < 2) return;
      const fin = (buf[0] & 0x80) !== 0, opcode = buf[0] & 0x0f;
      const masked = (buf[1] & 0x80) !== 0;
      let len = buf[1] & 0x7f, off = 2;
      if (len === 126) { if (buf.length < 4) return; len = buf.readUInt16BE(2); off = 4; }
      else if (len === 127) {
        if (buf.length < 10) return;
        len = Number(buf.readBigUInt64BE(2)); off = 10;
      }
      if (len > 65536) { closeWs(); return; }
      const maskLen = masked ? 4 : 0;
      if (buf.length < off + maskLen + len) return;
      let payload = buf.subarray(off + maskLen, off + maskLen + len);
      if (masked) {
        const mask = buf.subarray(off, off + 4);
        payload = Buffer.from(payload.map((b, i) => b ^ mask[i % 4]));
      }
      buf = buf.subarray(off + maskLen + len);

      if (opcode === 0x8) { closeWs(); tcp.destroy(); return; }
      if (opcode === 0x9) { socket.write(wsFrame(0xA, payload)); continue; }
      if (opcode === 0xA) continue;
      fragments.push(payload);
      if (!fin) continue;
      const message = Buffer.concat(fragments).toString("utf8");
      fragments = [];
      for (const rawLine of message.split("\n")) {
        const line = rawLine.replace(/\r$/, "").trim();
        if (!line) continue;
        if (!isAllowed(line)) {
          sendText(`ERR bridge blocked command not in bandctl spec: ${line}\n`);
          continue;
        }
        tcp.write(line + "\n");
      }
    }
  });
});

server.listen(PORT, LISTEN, () => {
  console.log(`bandctl PWA bridge: http://${LISTEN}:${PORT}/`);
  console.log("라우터에서는 먼저:  /tmp/bandctl serve --port 8899");
  if (LISTEN === "0.0.0.0")
    console.log("주의: LAN 전체에 열렸습니다. bandctl --token 사용을 권장합니다.");
});
