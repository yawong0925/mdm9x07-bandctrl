/*
 * ctl-web — router-resident web server for the bandctl PWA.
 *
 * Serves the embedded PWA (index.html/app.js/styles.css/...) over HTTP and
 * relays WebSocket <-> bandctl TCP (default 127.0.0.1:8899), so a phone or
 * PC browser on the LAN can control the modem with NO PC bridge:
 *
 *   adb push bandctl-arm /data/tools/bandctl
 *   adb push ctl-web-arm /data/tools/ctl-web
 *   adb shell chmod +x /data/tools/bandctl /data/tools/ctl-web
 *   adb shell "mkdir -p /data/tools/logs; /data/tools/bandctl serve --port 8899 > /data/tools/logs/bandctl.log 2>&1 &"
 *   adb shell "/data/tools/ctl-web --port 8080 > /data/tools/logs/ctl-web.log 2>&1 &"
 *   -> browser: http://<router-ip>:8080/
 *
 * Why not just drop the files on the router's GoAhead server? Static files
 * alone cannot talk to bandctl: browsers cannot open raw TCP sockets.
 * Something must relay WebSocket/HTTP to TCP 8899 — that is this program.
 * (GoAhead CGI could do it too, but depends on firmware CGI configuration;
 * ctl-web is self-contained and does not touch the stock web UI on :80.)
 *
 * Security: anyone on the LAN who can reach this port can control the modem
 * unless bandctl runs with --token. Commands are restricted to the bandctl
 * spec allowlist, the WebSocket Origin host must match the Host header, and
 * the relay target is fixed at startup (no open proxy).
 *
 * Single C file, libc only. PWA assets are embedded (tools/embed_pwa.py).
 */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "bandweb_assets.h"

#define BANDWEB_VERSION "1.0.0"
static const char *g_bind = "0.0.0.0";
static int g_port = 8080;
static const char *g_target_host = "127.0.0.1";
static int g_target_port = 8899;

static void log_msg(const char *fmt, ...)
{
    char ts[32];
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    strftime(ts, sizeof(ts), "%H:%M:%S", &tmv);
    fprintf(stderr, "[%s] ", ts);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

static int send_all(int fd, const void *buf, size_t len)
{
    const unsigned char *p = buf;
    while (len > 0) {
        ssize_t n = send(fd, p, len, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

/* ---------------- SHA-1 (for WebSocket handshake) ---------------- */
struct sha1 { uint32_t h[5]; uint64_t len; unsigned char buf[64]; size_t buflen; };
static uint32_t rol32(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }
static void sha1_block(struct sha1 *s, const unsigned char *p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[i*4] << 24 | (uint32_t)p[i*4+1] << 16 |
               (uint32_t)p[i*4+2] << 8 | p[i*4+3];
    for (int i = 16; i < 80; i++)
        w[i] = rol32(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16], 1);
    uint32_t a=s->h[0], b=s->h[1], c=s->h[2], d=s->h[3], e=s->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20)      { f = (b & c) | (~b & d);          k = 0x5a827999; }
        else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ed9eba1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdc; }
        else             { f = b ^ c ^ d;                   k = 0xca62c1d6; }
        uint32_t tmp = rol32(a,5) + f + e + k + w[i];
        e = d; d = c; c = rol32(b,30); b = a; a = tmp;
    }
    s->h[0]+=a; s->h[1]+=b; s->h[2]+=c; s->h[3]+=d; s->h[4]+=e;
}
static void sha1_init(struct sha1 *s)
{
    s->h[0]=0x67452301; s->h[1]=0xefcdab89; s->h[2]=0x98badcfe;
    s->h[3]=0x10325476; s->h[4]=0xc3d2e1f0; s->len=0; s->buflen=0;
}
static void sha1_update(struct sha1 *s, const unsigned char *p, size_t len)
{
    s->len += len;
    while (len > 0) {
        size_t take = 64 - s->buflen;
        if (take > len) take = len;
        memcpy(s->buf + s->buflen, p, take);
        s->buflen += take; p += take; len -= take;
        if (s->buflen == 64) { sha1_block(s, s->buf); s->buflen = 0; }
    }
}
static void sha1_final(struct sha1 *s, unsigned char out[20])
{
    uint64_t bits = s->len * 8;
    unsigned char pad = 0x80;
    sha1_update(s, &pad, 1);
    unsigned char zero = 0;
    while (s->buflen != 56) sha1_update(s, &zero, 1);
    /* append length manually (sha1_update would change s->len) */
    for (int i = 7; i >= 0; i--) s->buf[s->buflen++] = (bits >> (i*8)) & 0xff;
    sha1_block(s, s->buf);
    for (int i = 0; i < 5; i++) {
        out[i*4]   = s->h[i] >> 24; out[i*4+1] = s->h[i] >> 16;
        out[i*4+2] = s->h[i] >> 8;  out[i*4+3] = s->h[i];
    }
}
static void base64_encode(const unsigned char *in, size_t len, char *out)
{
    static const char *T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < len; i += 3) {
        int rem = (int)(len - i);
        uint32_t v = in[i] << 16 | (rem > 1 ? in[i+1] << 8 : 0) | (rem > 2 ? in[i+2] : 0);
        out[o++] = T[(v >> 18) & 63];
        out[o++] = T[(v >> 12) & 63];
        out[o++] = rem > 1 ? T[(v >> 6) & 63] : '=';
        out[o++] = rem > 2 ? T[v & 63] : '=';
    }
    out[o] = '\0';
}

/* ---------------- command allowlist (bandctl spec) ---------------- */
static int is_mods(char **tok, int from, int ntok)
{
    for (int i = from; i < ntok; i++)
        if (strcmp(tok[i], "PERMANENT") && strcmp(tok[i], "NOSEARCH"))
            return 0;
    return 1;
}
static int command_allowed(const char *line)
{
    char buf[512];
    if (strlen(line) >= sizeof(buf)) return 0;
    strcpy(buf, line);
    char *tok[10], *save = NULL;
    int n = 0;
    for (char *t = strtok_r(buf, " \t", &save); t && n < 10;
         t = strtok_r(NULL, " \t", &save))
        tok[n++] = t;
    if (n == 0) return 0;
    if (!strcmp(tok[0], "AUTH")) return n == 2;
    if (n == 1)
        return !strcmp(tok[0], "GET") || !strcmp(tok[0], "STATUS") ||
               !strcmp(tok[0], "SEARCH") || !strcmp(tok[0], "HELP") ||
               !strcmp(tok[0], "?") || !strcmp(tok[0], "QUIT") ||
               !strcmp(tok[0], "EXIT");
    if (!strcmp(tok[0], "SET") && n >= 3 && !strcmp(tok[1], "LTE")) {
        /* bands: digits and commas, at least one digit, no leading/trailing comma */
        const char *b = tok[2];
        if (!isdigit((unsigned char)b[0])) return 0;
        for (const char *p = b; *p; p++)
            if (!isdigit((unsigned char)*p) && *p != ',') return 0;
        if (b[strlen(b)-1] == ',') return 0;
        return is_mods(tok, 3, n);
    }
    if (!strcmp(tok[0], "SET") && n >= 3 && !strcmp(tok[1], "MASK")) {
        const char *m = tok[2];
        if (m[0] != '0' || (m[1] != 'x' && m[1] != 'X') || !m[2]) return 0;
        for (const char *p = m + 2; *p; p++)
            if (!isxdigit((unsigned char)*p)) return 0;
        return is_mods(tok, 3, n);
    }
    if (!strcmp(tok[0], "RESET")) {
        int from = (n >= 2 && !strcmp(tok[1], "ALL")) ? 2 : 1;
        return is_mods(tok, from, n);
    }
    if (!strcmp(tok[0], "MODEM") && n == 2)
        return !strcmp(tok[1], "RESET") || !strcmp(tok[1], "LOWPOWER") ||
               !strcmp(tok[1], "ONLINE") || !strcmp(tok[1], "OFFLINE");
    return 0;
}

/* ---------------- WebSocket framing ---------------- */
static int ws_send_frame(int fd, int opcode, const unsigned char *payload, size_t len)
{
    unsigned char hdr[10];
    size_t hlen;
    hdr[0] = 0x80 | opcode;
    if (len < 126) { hdr[1] = (unsigned char)len; hlen = 2; }
    else if (len < 65536) {
        hdr[1] = 126; hdr[2] = len >> 8; hdr[3] = len; hlen = 4;
    } else {
        hdr[1] = 127;
        for (int i = 0; i < 8; i++) hdr[2+i] = (len >> ((7-i)*8)) & 0xff;
        hlen = 10;
    }
    if (send_all(fd, hdr, hlen) < 0) return -1;
    if (len && send_all(fd, payload, len) < 0) return -1;
    return 0;
}
static int ws_send_text(int fd, const char *text)
{
    return ws_send_frame(fd, 0x1, (const unsigned char *)text, strlen(text));
}

/* Relay loop: browser WebSocket <-> bandctl TCP. Returns when either closes. */
static void relay(int ws_fd, int tcp_fd)
{
    unsigned char cbuf[65536]; size_t clen = 0;      /* raw client bytes */
    unsigned char msg[65536];  size_t msglen = 0;    /* fragmented message */
    for (;;) {
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(ws_fd, &rf);
        FD_SET(tcp_fd, &rf);
        int maxfd = (ws_fd > tcp_fd ? ws_fd : tcp_fd) + 1;
        if (select(maxfd, &rf, NULL, NULL, NULL) < 0) {
            if (errno == EINTR) continue;
            return;
        }
        if (FD_ISSET(tcp_fd, &rf)) {
            unsigned char buf[16384];
            ssize_t n = recv(tcp_fd, buf, sizeof(buf), 0);
            if (n <= 0) { ws_send_frame(ws_fd, 0x8, NULL, 0); return; }
            if (ws_send_frame(ws_fd, 0x1, buf, (size_t)n) < 0) return;
        }
        if (FD_ISSET(ws_fd, &rf)) {
            if (clen == sizeof(cbuf)) return; /* oversized frame */
            ssize_t n = recv(ws_fd, cbuf + clen, sizeof(cbuf) - clen, 0);
            if (n <= 0) return;
            clen += (size_t)n;
            /* consume complete frames */
            for (;;) {
                if (clen < 2) break;
                int fin = (cbuf[0] & 0x80) != 0;
                int opcode = cbuf[0] & 0x0f;
                int masked = (cbuf[1] & 0x80) != 0;
                uint64_t plen = cbuf[1] & 0x7f;
                size_t off = 2;
                if (plen == 126) {
                    if (clen < 4) break;
                    plen = (cbuf[2] << 8) | cbuf[3]; off = 4;
                } else if (plen == 127) {
                    if (clen < 10) break;
                    plen = 0;
                    for (int i = 0; i < 8; i++) plen = (plen << 8) | cbuf[2+i];
                    off = 10;
                }
                if (plen > 60000) return;
                size_t masklen = masked ? 4 : 0;
                if (clen < off + masklen + plen) break;
                unsigned char payload[65536];
                memcpy(payload, cbuf + off + masklen, (size_t)plen);
                if (masked)
                    for (uint64_t i = 0; i < plen; i++)
                        payload[i] ^= cbuf[off + (i % 4)];
                size_t used = off + masklen + (size_t)plen;
                memmove(cbuf, cbuf + used, clen - used);
                clen -= used;

                if (opcode == 0x8) { ws_send_frame(ws_fd, 0x8, NULL, 0); return; }
                if (opcode == 0x9) { ws_send_frame(ws_fd, 0xA, payload, (size_t)plen); continue; }
                if (opcode == 0xA) continue;
                if (msglen + plen >= sizeof(msg)) return;
                memcpy(msg + msglen, payload, (size_t)plen);
                msglen += (size_t)plen;
                if (!fin) continue;
                msg[msglen] = '\0';
                msglen = 0;
                /* split into command lines, enforce allowlist */
                char *save = NULL;
                for (char *line = strtok_r((char *)msg, "\n", &save); line;
                     line = strtok_r(NULL, "\n", &save)) {
                    size_t L = strlen(line);
                    while (L && (line[L-1] == '\r' || line[L-1] == ' ')) line[--L] = '\0';
                    while (*line == ' ') line++;
                    if (!*line) continue;
                    if (!command_allowed(line)) {
                        char err[600];
                        snprintf(err, sizeof(err),
                                 "ERR ctl-web blocked command not in bandctl spec: %s\n", line);
                        if (ws_send_text(ws_fd, err) < 0) return;
                        continue;
                    }
                    if (send_all(tcp_fd, line, strlen(line)) < 0 ||
                        send_all(tcp_fd, "\n", 1) < 0)
                        return;
                }
            }
        }
    }
}

static int connect_target(void)
{
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char port[16];
    snprintf(port, sizeof(port), "%d", g_target_port);
    if (getaddrinfo(g_target_host, port, &hints, &res) != 0 || !res) return -1;
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd >= 0 && connect(fd, res->ai_addr, res->ai_addrlen) < 0) {
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

/* ---------------- HTTP ---------------- */
static const char *header_value(const char *req, const char *name)
{
    static char value[1024];
    size_t nlen = strlen(name);
    for (const char *p = req; *p; p++) {
        if ((p == req || p[-1] == '\n') &&
            strncasecmp(p, name, nlen) == 0 && p[nlen] == ':') {
            p += nlen + 1;
            while (*p == ' ' || *p == '\t') p++;
            size_t i = 0;
            while (p[i] && p[i] != '\r' && p[i] != '\n' && i < sizeof(value)-1) {
                value[i] = p[i];
                i++;
            }
            value[i] = '\0';
            return value;
        }
    }
    return NULL;
}

static void http_reply(int fd, int code, const char *reason,
                       const char *mime, const unsigned char *body, size_t len,
                       int head_only)
{
    char hdr[512];
    int n = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
        code, reason, mime, len);
    send_all(fd, hdr, (size_t)n);
    if (!head_only && len) send_all(fd, body, len);
}

static void handle_client(int fd, const char *peer)
{
    struct timeval tv = { .tv_sec = 10, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    char req[16384];
    size_t len = 0;
    while (len < sizeof(req) - 1) {
        ssize_t n = recv(fd, req + len, sizeof(req) - 1 - len, 0);
        if (n <= 0) return;
        len += (size_t)n;
        req[len] = '\0';
        if (strstr(req, "\r\n\r\n") || strstr(req, "\n\n")) break;
    }
    req[len] = '\0';

    char method[16] = "", path[1024] = "";
    if (sscanf(req, "%15s %1023s", method, path) != 2) return;
    char *query = strchr(path, '?');
    if (query) *query = '\0';

    const char *upgrade = header_value(req, "Upgrade");
    int is_ws = upgrade && !strcasecmp(upgrade, "websocket") && !strcmp(path, "/ws");

    if (is_ws) {
        const char *key = header_value(req, "Sec-WebSocket-Key");
        char key_copy[256] = "";
        if (key) snprintf(key_copy, sizeof(key_copy), "%s", key);
        const char *host = header_value(req, "Host");
        char host_copy[512] = "";
        if (host) snprintf(host_copy, sizeof(host_copy), "%s", host);
        const char *origin = header_value(req, "Origin");
        if (!key_copy[0]) {
            http_reply(fd, 400, "Bad Request", "text/plain",
                       (const unsigned char *)"missing websocket key\n", 22, 0);
            return;
        }
        if (origin && origin[0]) {
            /* Origin host must match Host: blocks other sites using this relay. */
            const char *oh = strstr(origin, "://");
            oh = oh ? oh + 3 : origin;
            size_t olen = strcspn(oh, "/");
            if (strlen(host_copy) != olen || strncasecmp(oh, host_copy, olen)) {
                log_msg("%s websocket origin rejected (%s vs %s)", peer, origin, host_copy);
                http_reply(fd, 403, "Forbidden", "text/plain",
                           (const unsigned char *)"origin mismatch\n", 16, 0);
                return;
            }
        }
        char accept_src[512];
        snprintf(accept_src, sizeof(accept_src), "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key_copy);
        struct sha1 s;
        unsigned char digest[20];
        char accept[64];
        sha1_init(&s);
        sha1_update(&s, (const unsigned char *)accept_src, strlen(accept_src));
        sha1_final(&s, digest);
        base64_encode(digest, 20, accept);
        char resp[512];
        int n = snprintf(resp, sizeof(resp),
            "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
            "Connection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n", accept);
        if (send_all(fd, resp, (size_t)n) < 0) return;

        tv.tv_sec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        int tcp = connect_target();
        if (tcp < 0) {
            char err[256];
            snprintf(err, sizeof(err),
                     "ERR ctl-web cannot connect to bandctl at %s:%d "
                     "(is 'bandctl serve --port %d' running?)\n",
                     g_target_host, g_target_port, g_target_port);
            ws_send_text(fd, err);
            ws_send_frame(fd, 0x8, NULL, 0);
            log_msg("%s websocket: bandctl %s:%d unreachable", peer,
                    g_target_host, g_target_port);
            return;
        }
        log_msg("%s websocket relay -> %s:%d", peer, g_target_host, g_target_port);
        relay(fd, tcp);
        close(tcp);
        log_msg("%s websocket closed", peer);
        return;
    }

    if (strcmp(method, "GET") && strcmp(method, "HEAD")) {
        http_reply(fd, 405, "Method Not Allowed", "text/plain",
                   (const unsigned char *)"method not allowed\n", 19, 0);
        return;
    }
    int head_only = !strcmp(method, "HEAD");
    if (!strcmp(path, "/bandweb.json")) {
        char body[256];
        int n = snprintf(body, sizeof(body),
            "{\"mode\":\"router\",\"version\":\"%s\",\"targetPort\":%d}\n",
            BANDWEB_VERSION, g_target_port);
        http_reply(fd, 200, "OK", "application/json",
                   (const unsigned char *)body, (size_t)n, head_only);
        return;
    }
    const char *want = !strcmp(path, "/") ? "/index.html" : path;
    for (size_t i = 0; i < N_ASSETS; i++) {
        if (!strcmp(want, ASSETS[i].path)) {
            http_reply(fd, 200, "OK", ASSETS[i].mime,
                       ASSETS[i].data, ASSETS[i].len, head_only);
            return;
        }
    }
    http_reply(fd, 404, "Not Found", "text/plain",
               (const unsigned char *)"not found\n", 10, head_only);
}

static void usage(void)
{
    fprintf(stderr,
        "ctl-web %s — PWA web server + WebSocket<->TCP relay for bandctl\n"
        "usage: ctl-web [--port 8080] [--bind 0.0.0.0]\n"
        "               [--target-host 127.0.0.1] [--target-port 8899] [--daemon]\n"
        "then open http://<router-ip>:<port>/ in a browser on the LAN.\n",
        BANDWEB_VERSION);
}

int main(int argc, char **argv)
{
    int daemonize = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--port") && i + 1 < argc) g_port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--bind") && i + 1 < argc) g_bind = argv[++i];
        else if (!strcmp(argv[i], "--target-host") && i + 1 < argc) g_target_host = argv[++i];
        else if (!strcmp(argv[i], "--target-port") && i + 1 < argc) g_target_port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--daemon")) daemonize = 1;
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(); return 0; }
        else { usage(); return 2; }
    }
    if (g_port < 1 || g_port > 65535 || g_target_port < 1 || g_target_port > 65535) {
        fprintf(stderr, "invalid port\n");
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);
    signal(SIGCHLD, SIG_IGN);

    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) { perror("socket"); return 1; }
    int one = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)g_port);
    if (inet_pton(AF_INET, g_bind, &addr.sin_addr) != 1) {
        fprintf(stderr, "invalid --bind address: %s\n", g_bind);
        return 2;
    }
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        fprintf(stderr, "port %d may be in use (stock GoAhead UI uses 80); "
                        "try --port 8080 or another free port\n", g_port);
        return 1;
    }
    if (listen(srv, 16) < 0) { perror("listen"); return 1; }
    log_msg("ctl-web %s serving PWA on http://%s:%d/ relay -> bandctl %s:%d",
            BANDWEB_VERSION, g_bind, g_port, g_target_host, g_target_port);

    if (daemonize) {
        pid_t pid = fork();
        if (pid < 0) { perror("fork"); return 1; }
        if (pid > 0) return 0;
        setsid();
    }

    for (;;) {
        struct sockaddr_in peer_addr;
        socklen_t plen = sizeof(peer_addr);
        int fd = accept(srv, (struct sockaddr *)&peer_addr, &plen);
        if (fd < 0) {
            if (errno == EINTR) continue;
            perror("accept");
            continue;
        }
        char peer[64];
        snprintf(peer, sizeof(peer), "%s:%d",
                 inet_ntoa(peer_addr.sin_addr), ntohs(peer_addr.sin_port));
        pid_t pid = fork();
        if (pid == 0) {
            close(srv);
            handle_client(fd, peer);
            close(fd);
            _exit(0);
        }
        close(fd);
        if (pid < 0) log_msg("fork failed: %s", strerror(errno));
    }
}
