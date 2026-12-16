/*
 * bandctl - Qualcomm MDM9x07 RF band selection / control tool
 *
 * Talks raw QMI (QMUX) to the modem control channel (e.g. /dev/smdcntl0,
 * /dev/wwan0qmi0) and uses QMI NAS Set System Selection Preference to lock
 * the modem to chosen LTE band(s) only, for RF testing. A built-in TCP
 * server accepts band-selection commands over WiFi/LAN.
 *
 * No external dependencies: libc only. Build static for the target:
 *   arm-linux-gnueabihf-gcc -O2 -static -o bandctl src/bandctl.c
 *
 * QMI message/TLV IDs and enum values verified against libqmi
 * (data/qmi-service-nas.json, qmi-service-dms.json, qmi-service-ctl.json,
 *  qmi-enums-nas.h, qmi-enums-dms.h, qmi-message.h).
 *
 * Copyright: Eric / Dano Technology Group. Internal RF test tool.
 */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define BANDCTL_VERSION "1.0.0"
#define DEFAULT_PORT 8899
#define DEFAULT_STATE_FILE "/tmp/bandctl-orig.state"
#define QMI_TIMEOUT_MS 5000
#define MAX_FRAME 4096

/* ---------------- QMI constants ---------------- */
#define QMI_SERVICE_CTL 0x00
#define QMI_SERVICE_DMS 0x02
#define QMI_SERVICE_NAS 0x03

#define QMI_CTL_MSG_SET_INSTANCE_ID 0x0020
#define QMI_CTL_MSG_GET_VERSION_INFO 0x0021
#define QMI_CTL_MSG_ALLOCATE_CID 0x0022
#define QMI_CTL_MSG_RELEASE_CID 0x0023

#define QMI_NAS_MSG_INITIATE_NETWORK_REGISTER 0x0022
#define QMI_NAS_MSG_GET_SERVING_SYSTEM 0x0024
#define QMI_NAS_MSG_GET_RF_BAND_INFO 0x0031
#define QMI_NAS_MSG_SET_SYS_SEL_PREF 0x0033
#define QMI_NAS_MSG_GET_SYS_SEL_PREF 0x0034

#define QMI_DMS_MSG_GET_OPERATING_MODE 0x002D
#define QMI_DMS_MSG_SET_OPERATING_MODE 0x002E

/* NAS Set/Get System Selection Preference TLVs */
#define NAS_TLV_MODE_PREF 0x11       /* u16 */
#define NAS_TLV_BAND_PREF 0x12       /* u64 (legacy GSM/WCDMA/CDMA) */
#define NAS_TLV_LTE_BAND_PREF 0x15   /* u64, bit (band-1) */
#define NAS_TLV_CHANGE_DURATION 0x17 /* u8: 0=power-cycle, 1=permanent */

#define NAS_MODE_PREF_CDMA 0x01
#define NAS_MODE_PREF_EVDO 0x02
#define NAS_MODE_PREF_GSM 0x04
#define NAS_MODE_PREF_UMTS 0x08
#define NAS_MODE_PREF_LTE 0x10
#define NAS_MODE_PREF_TDSCDMA 0x20
#define NAS_MODE_PREF_ALL_LEGACY 0x1F

#define NAS_CHANGE_POWER_CYCLE 0x00
#define NAS_CHANGE_PERMANENT 0x01

#define DMS_MODE_ONLINE 0
#define DMS_MODE_LOW_POWER 1
#define DMS_MODE_OFFLINE 3
#define DMS_MODE_RESET 4

/* ---------------- utilities ---------------- */
static void log_msg(const char *fmt, ...)
{
    char ts[32];
    time_t t = time(NULL);
    struct tm tmv;
    localtime_r(&t, &tmv);
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tmv);
    fprintf(stderr, "[%s] ", ts);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}
static uint64_t rd64(const uint8_t *p)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--)
        v = (v << 8) | p[i];
    return v;
}
static void wr16(uint8_t *p, uint16_t v)
{
    p[0] = v & 0xFF;
    p[1] = (v >> 8) & 0xFF;
}
static void wr64(uint8_t *p, uint64_t v)
{
    for (int i = 0; i < 8; i++) {
        p[i] = v & 0xFF;
        v >>= 8;
    }
}

static const char *qmi_error_str(uint16_t e)
{
    switch (e) {
    case 0x0000: return "none";
    case 0x0001: return "malformed-message";
    case 0x0002: return "no-memory";
    case 0x0003: return "internal";
    case 0x0004: return "aborted";
    case 0x0005: return "client-ids-exhausted";
    case 0x0007: return "invalid-client-id";
    case 0x000E: return "call-failed";
    case 0x000F: return "out-of-call";
    case 0x0010: return "not-provisioned";
    case 0x0011: return "missing-argument";
    case 0x0012: return "argument-too-long";
    case 0x0013: return "invalid-transaction-id";
    case 0x0014: return "device-in-use";
    case 0x0015: return "network-unsupported";
    case 0x0016: return "device-unsupported";
    case 0x0017: return "no-effect";
    case 0x001A: return "invalid-technology-preference";
    case 0x001C: return "invalid-service-type";
    case 0x001D: return "invalid-register-action";
    case 0x0022: return "sim-not-initialized";
    case 0x002B: return "general";
    case 0x002C: return "unknown";
    case 0x002D: return "invalid-argument";
    case 0x0031: return "device-not-ready";
    case 0x0032: return "network-not-ready";
    default: return "other";
    }
}

/* LTE band mask helpers: bit (band-1), bands 1..64 */
static int bands_to_mask(const char *s, uint64_t *mask_out, char *err, size_t errlen)
{
    uint64_t mask = 0;
    const char *p = s;
    if (!*p) {
        snprintf(err, errlen, "empty band list");
        return -1;
    }
    while (*p) {
        char *end;
        long b = strtol(p, &end, 10);
        if (end == p || b < 1 || b > 64) {
            snprintf(err, errlen, "invalid band '%s' (valid: 1-64)", p);
            return -1;
        }
        mask |= (1ULL << (b - 1));
        p = end;
        if (*p == ',')
            p++;
        else if (*p != '\0') {
            snprintf(err, errlen, "invalid band list '%s'", s);
            return -1;
        }
    }
    *mask_out = mask;
    return 0;
}

static void mask_to_bands(uint64_t mask, char *buf, size_t len)
{
    size_t off = 0;
    buf[0] = '\0';
    if (mask == 0xFFFFFFFFFFFFFFFFULL) {
        snprintf(buf, len, "ALL");
        return;
    }
    for (int b = 1; b <= 64; b++) {
        if (mask & (1ULL << (b - 1))) {
            int n = snprintf(buf + off, len - off, "%s%d", off ? "," : "", b);
            if (n < 0 || (size_t)n >= len - off)
                break;
            off += n;
        }
    }
    if (off == 0)
        snprintf(buf, len, "(none)");
}

/* QmiNasActiveBand EUTRAN values are irregular; map value -> LTE band. */
static int eutran_band_from_active(uint32_t v)
{
    static const struct { uint32_t val; int band; } map[] = {
        {120,1},{121,2},{122,3},{123,4},{124,5},{125,6},{126,7},{127,8},
        {128,9},{129,10},{130,11},{131,12},{132,13},{133,14},{134,17},
        {143,18},{144,19},{145,20},{146,21},{152,23},{147,24},{148,25},
        {153,26},{164,27},{158,28},{159,29},{160,30},{165,31},{154,32},
        {135,33},{136,34},{137,35},{138,36},{139,37},{140,38},{141,39},
        {142,40},{149,41},{150,42},{151,43},{163,46},{166,47},{167,48},
        {161,66},{168,71},{155,125},{156,126},{157,127},{162,250},
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
        if (map[i].val == v)
            return map[i].band;
    return -1;
}

static const char *rat_name(uint8_t rat)
{
    switch (rat) {
    case 0x00: return "none";
    case 0x01: return "CDMA-1x";
    case 0x02: return "EVDO";
    case 0x03: return "AMPS";
    case 0x04: return "GSM";
    case 0x05: return "UMTS";
    case 0x08: return "LTE";
    case 0x09: return "TD-SCDMA";
    case 0x0C: return "NR5G";
    default: return "unknown";
    }
}

static const char *reg_state_name(uint8_t s)
{
    switch (s) {
    case 0: return "not-registered";
    case 1: return "registered";
    case 2: return "searching";
    case 3: return "registration-denied";
    case 4: return "unknown";
    default: return "unknown";
    }
}

static const char *dms_mode_name(uint8_t m)
{
    switch (m) {
    case 0: return "online";
    case 1: return "low-power";
    case 2: return "factory-test";
    case 3: return "offline";
    case 4: return "resetting";
    case 5: return "shutting-down";
    case 6: return "persistent-low-power";
    case 7: return "mode-only-low-power";
    default: return "unknown";
    }
}

/* ---------------- QMI transport ---------------- */
struct qmi {
    int fd;
    char device[128];
    uint8_t cid_nas;
    uint8_t cid_dms;
    uint16_t txn;      /* service transaction counter */
    uint8_t ctl_txn;   /* CTL transaction counter */
    uint8_t rxbuf[MAX_FRAME * 2];
    size_t rxlen;
};

struct tlv {
    uint8_t type;
    uint16_t len;
    const uint8_t *value;
};

/* Find TLV by type in a TLV blob. Returns 1 if found. */
static int tlv_find(const uint8_t *blob, size_t blob_len, uint8_t type,
                    const uint8_t **value, uint16_t *len)
{
    size_t off = 0;
    while (off + 3 <= blob_len) {
        uint8_t t = blob[off];
        uint16_t l = rd16(blob + off + 1);
        if (off + 3 + l > blob_len)
            break;
        if (t == type) {
            *value = blob + off + 3;
            *len = l;
            return 1;
        }
        off += 3 + l;
    }
    return 0;
}

/* Append a TLV to a buffer; returns new length or -1 on overflow. */
static int tlv_add(uint8_t *buf, size_t cap, size_t len, uint8_t type,
                   const void *value, uint16_t vlen)
{
    if (len + 3 + vlen > cap)
        return -1;
    buf[len] = type;
    wr16(buf + len + 1, vlen);
    memcpy(buf + len + 3, value, vlen);
    return (int)(len + 3 + vlen);
}

/*
 * Send one QMI request and wait for the matching response.
 * service == QMI_SERVICE_CTL uses the 1-byte CTL transaction header.
 * On success returns 0 and copies response TLVs into resp (resp_len set).
 * On QMI-level failure returns 1 and sets *qmi_err.
 * On transport failure returns -1.
 */
static int qmi_transact(struct qmi *q, uint8_t service, uint8_t cid,
                        uint16_t msg_id, const uint8_t *tlvs, size_t tlv_len,
                        uint8_t *resp, size_t resp_cap, size_t *resp_len,
                        uint16_t *qmi_err, int timeout_ms)
{
    uint8_t frame[MAX_FRAME];
    size_t hdr = (service == QMI_SERVICE_CTL) ? 6 + 6 : 6 + 7;
    if (hdr + tlv_len > sizeof(frame))
        return -1;

    uint16_t txn;
    frame[0] = 0x01; /* QMUX marker */
    frame[3] = 0x00; /* QMUX flags: request */
    frame[4] = service;
    frame[5] = cid;
    if (service == QMI_SERVICE_CTL) {
        txn = ++q->ctl_txn;
        frame[6] = 0x00; /* CTL flags: request */
        frame[7] = (uint8_t)txn;
        wr16(frame + 8, msg_id);
        wr16(frame + 10, (uint16_t)tlv_len);
    } else {
        txn = ++q->txn;
        if (txn == 0)
            txn = ++q->txn;
        frame[6] = 0x00; /* service flags: request */
        wr16(frame + 7, txn);
        wr16(frame + 9, msg_id);
        wr16(frame + 11, (uint16_t)tlv_len);
    }
    memcpy(frame + hdr, tlvs, tlv_len);
    size_t frame_len = hdr + tlv_len;
    wr16(frame + 1, (uint16_t)(frame_len - 1)); /* QMUX length excludes marker */

    size_t written = 0;
    while (written < frame_len) {
        ssize_t n = write(q->fd, frame + written, frame_len - written);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            log_msg("qmi: write to %s failed: %s", q->device, strerror(errno));
            return -1;
        }
        written += n;
    }

    /* Wait for matching response; skip indications and other transactions. */
    int waited = 0;
    for (;;) {
        /* Try to extract a complete frame from rxbuf. */
        while (q->rxlen >= 3) {
            if (q->rxbuf[0] != 0x01) { /* resync */
                memmove(q->rxbuf, q->rxbuf + 1, --q->rxlen);
                continue;
            }
            size_t flen = (size_t)rd16(q->rxbuf + 1) + 1;
            if (flen < 6 || flen > MAX_FRAME) {
                memmove(q->rxbuf, q->rxbuf + 1, --q->rxlen);
                continue;
            }
            if (q->rxlen < flen)
                break; /* need more data */

            uint8_t *f = q->rxbuf;
            uint8_t f_service = f[4];
            uint8_t f_cid = f[5];
            size_t f_hdr = (f_service == QMI_SERVICE_CTL) ? 12 : 13;
            int match = 0;
            if (flen >= f_hdr && f_service == service && f_cid == cid) {
                uint16_t f_msg, f_txn;
                if (service == QMI_SERVICE_CTL) {
                    f_txn = f[7];
                    f_msg = rd16(f + 8);
                } else {
                    f_txn = rd16(f + 7);
                    f_msg = rd16(f + 9);
                }
                if (f_msg == msg_id && f_txn == txn)
                    match = 1;
            }
            if (match) {
                size_t body_len = flen - f_hdr;
                if (body_len > resp_cap)
                    body_len = resp_cap;
                memcpy(resp, f + f_hdr, body_len);
                *resp_len = body_len;
                memmove(q->rxbuf, q->rxbuf + flen, q->rxlen - flen);
                q->rxlen -= flen;
                /* Result TLV 0x02: u16 result, u16 error */
                const uint8_t *v;
                uint16_t vl;
                if (tlv_find(resp, *resp_len, 0x02, &v, &vl) && vl >= 4) {
                    uint16_t result = rd16(v);
                    *qmi_err = rd16(v + 2);
                    return result == 0 ? 0 : 1;
                }
                *qmi_err = 0;
                return 0; /* no result TLV: treat as success */
            }
            /* Not ours: drop frame (indication or stale response). */
            memmove(q->rxbuf, q->rxbuf + flen, q->rxlen - flen);
            q->rxlen -= flen;
        }

        if (waited >= timeout_ms) {
            log_msg("qmi: timeout waiting for service=0x%02x msg=0x%04x",
                    service, msg_id);
            return -1;
        }
        struct pollfd pfd = { .fd = q->fd, .events = POLLIN };
        int slice = timeout_ms - waited;
        if (slice > 250)
            slice = 250;
        int r = poll(&pfd, 1, slice);
        waited += slice;
        if (r < 0 && errno != EINTR) {
            log_msg("qmi: poll failed: %s", strerror(errno));
            return -1;
        }
        if (r > 0 && (pfd.revents & POLLIN)) {
            if (q->rxlen >= sizeof(q->rxbuf))
                q->rxlen = 0; /* overflow: drop */
            ssize_t n = read(q->fd, q->rxbuf + q->rxlen,
                             sizeof(q->rxbuf) - q->rxlen);
            if (n < 0) {
                if (errno == EINTR || errno == EAGAIN)
                    continue;
                log_msg("qmi: read failed: %s", strerror(errno));
                return -1;
            }
            if (n == 0) {
                log_msg("qmi: device closed");
                return -1;
            }
            q->rxlen += n;
        }
    }
}

static int qmi_allocate_cid(struct qmi *q, uint8_t service, uint8_t *cid_out)
{
    uint8_t tlvs[16];
    int len = tlv_add(tlvs, sizeof(tlvs), 0, 0x01, &service, 1);
    uint8_t resp[256];
    size_t resp_len = 0;
    uint16_t err = 0;
    int rc = qmi_transact(q, QMI_SERVICE_CTL, 0, QMI_CTL_MSG_ALLOCATE_CID,
                          tlvs, len, resp, sizeof(resp), &resp_len, &err,
                          QMI_TIMEOUT_MS);
    if (rc != 0) {
        if (rc == 1)
            log_msg("qmi: allocate CID for service 0x%02x failed: %s (0x%04x)",
                    service, qmi_error_str(err), err);
        return -1;
    }
    const uint8_t *v;
    uint16_t vl;
    if (!tlv_find(resp, resp_len, 0x01, &v, &vl) || vl < 2)
        return -1;
    *cid_out = v[1]; /* allocation info: service u8, cid u8 */
    return 0;
}

static void qmi_release_cid(struct qmi *q, uint8_t service, uint8_t cid)
{
    uint8_t info[2] = { service, cid };
    uint8_t tlvs[16];
    int len = tlv_add(tlvs, sizeof(tlvs), 0, 0x01, info, 2);
    uint8_t resp[256];
    size_t resp_len = 0;
    uint16_t err = 0;
    qmi_transact(q, QMI_SERVICE_CTL, 0, QMI_CTL_MSG_RELEASE_CID, tlvs, len,
                 resp, sizeof(resp), &resp_len, &err, 1000);
}

static int qmi_open_device(struct qmi *q, const char *path)
{
    memset(q, 0, sizeof(*q));
    q->fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (q->fd < 0)
        return -1;
    snprintf(q->device, sizeof(q->device), "%s", path);
    /* If it's a tty, set raw mode so binary frames pass through. */
    struct termios tio;
    if (tcgetattr(q->fd, &tio) == 0) {
        cfmakeraw(&tio);
        tcsetattr(q->fd, TCSANOW, &tio);
    }
    return 0;
}

/* Probe a device with CTL Get Version Info. Returns 0 if modem answers. */
static int qmi_probe(const char *path)
{
    struct qmi q;
    if (qmi_open_device(&q, path) < 0)
        return -1;
    uint8_t resp[1024];
    size_t resp_len = 0;
    uint16_t err = 0;
    int rc = qmi_transact(&q, QMI_SERVICE_CTL, 0, QMI_CTL_MSG_GET_VERSION_INFO,
                          NULL, 0, resp, sizeof(resp), &resp_len, &err, 2000);
    close(q.fd);
    return rc == 0 ? 0 : -1;
}

static const char *candidate_devices[] = {
    "/dev/wwan0qmi0", "/dev/qmi0",
    "/dev/smdcntl0", "/dev/smdcntl1", "/dev/smdcntl2", "/dev/smdcntl3",
    "/dev/smdcntl4", "/dev/smdcntl5", "/dev/smdcntl6", "/dev/smdcntl7",
    "/dev/cdc-wdm0", "/dev/cdc-wdm1",
    NULL
};

/* Open QMI device (explicit path or auto-detect) and allocate NAS+DMS CIDs. */
static int qmi_connect(struct qmi *q, const char *path)
{
    if (path) {
        if (qmi_open_device(q, path) < 0) {
            log_msg("cannot open %s: %s", path, strerror(errno));
            return -1;
        }
    } else {
        const char *env = getenv("BANDCTL_DEVICE");
        if (env && *env)
            return qmi_connect(q, env);
        int found = 0;
        for (int i = 0; candidate_devices[i]; i++) {
            if (access(candidate_devices[i], R_OK | W_OK) != 0)
                continue;
            log_msg("probing %s ...", candidate_devices[i]);
            if (qmi_probe(candidate_devices[i]) == 0) {
                log_msg("modem QMI channel: %s", candidate_devices[i]);
                if (qmi_open_device(q, candidate_devices[i]) == 0)
                    found = 1;
                break;
            }
        }
        if (!found) {
            log_msg("no answering QMI device found (tried wwan0qmi0, qmi0, "
                    "smdcntl0-7, cdc-wdm0/1). Use --device PATH. If qmuxd "
                    "owns the channel, stop it or pick another smdcntlN.");
            return -1;
        }
    }
    if (qmi_allocate_cid(q, QMI_SERVICE_NAS, &q->cid_nas) < 0) {
        /* Some firmware wants Set Instance ID first; try once. */
        uint8_t id = 0, tlvs[8], resp[256];
        size_t resp_len = 0;
        uint16_t err = 0;
        int len = tlv_add(tlvs, sizeof(tlvs), 0, 0x01, &id, 1);
        qmi_transact(q, QMI_SERVICE_CTL, 0, QMI_CTL_MSG_SET_INSTANCE_ID,
                     tlvs, len, resp, sizeof(resp), &resp_len, &err, 2000);
        if (qmi_allocate_cid(q, QMI_SERVICE_NAS, &q->cid_nas) < 0) {
            close(q->fd);
            return -1;
        }
    }
    if (qmi_allocate_cid(q, QMI_SERVICE_DMS, &q->cid_dms) < 0)
        q->cid_dms = 0; /* DMS optional; NAS is what matters */
    log_msg("QMI connected: %s (NAS cid=%u, DMS cid=%u)",
            q->device, q->cid_nas, q->cid_dms);
    return 0;
}

static void qmi_disconnect(struct qmi *q)
{
    if (q->cid_nas)
        qmi_release_cid(q, QMI_SERVICE_NAS, q->cid_nas);
    if (q->cid_dms)
        qmi_release_cid(q, QMI_SERVICE_DMS, q->cid_dms);
    close(q->fd);
}

/* ---------------- NAS / DMS operations ---------------- */
struct sys_sel_pref {
    int has_mode;
    uint16_t mode_pref;
    int has_band;
    uint64_t band_pref;
    int has_lte;
    uint64_t lte_band_pref;
};

static int nas_get_pref(struct qmi *q, struct sys_sel_pref *out, uint16_t *err)
{
    uint8_t resp[1024];
    size_t resp_len = 0;
    int rc = qmi_transact(q, QMI_SERVICE_NAS, q->cid_nas,
                          QMI_NAS_MSG_GET_SYS_SEL_PREF, NULL, 0,
                          resp, sizeof(resp), &resp_len, err, QMI_TIMEOUT_MS);
    if (rc != 0)
        return rc;
    memset(out, 0, sizeof(*out));
    const uint8_t *v;
    uint16_t vl;
    if (tlv_find(resp, resp_len, NAS_TLV_MODE_PREF, &v, &vl) && vl >= 2) {
        out->has_mode = 1;
        out->mode_pref = rd16(v);
    }
    if (tlv_find(resp, resp_len, NAS_TLV_BAND_PREF, &v, &vl) && vl >= 8) {
        out->has_band = 1;
        out->band_pref = rd64(v);
    } else if (tlv_find(resp, resp_len, NAS_TLV_BAND_PREF, &v, &vl) && vl >= 2) {
        out->has_band = 1; /* old firmware: u16 band pref */
        out->band_pref = rd16(v);
    }
    if (tlv_find(resp, resp_len, NAS_TLV_LTE_BAND_PREF, &v, &vl) && vl >= 8) {
        out->has_lte = 1;
        out->lte_band_pref = rd64(v);
    }
    return 0;
}

static int nas_set_pref(struct qmi *q, const struct sys_sel_pref *pref,
                        uint8_t change_duration, uint16_t *err)
{
    uint8_t tlvs[128];
    size_t len = 0;
    if (pref->has_mode) {
        uint8_t b[2];
        wr16(b, pref->mode_pref);
        len = tlv_add(tlvs, sizeof(tlvs), len, NAS_TLV_MODE_PREF, b, 2);
    }
    if (pref->has_band) {
        uint8_t b[8];
        wr64(b, pref->band_pref);
        len = tlv_add(tlvs, sizeof(tlvs), len, NAS_TLV_BAND_PREF, b, 8);
    }
    if (pref->has_lte) {
        uint8_t b[8];
        wr64(b, pref->lte_band_pref);
        len = tlv_add(tlvs, sizeof(tlvs), len, NAS_TLV_LTE_BAND_PREF, b, 8);
    }
    len = tlv_add(tlvs, sizeof(tlvs), len, NAS_TLV_CHANGE_DURATION,
                  &change_duration, 1);
    uint8_t resp[256];
    size_t resp_len = 0;
    return qmi_transact(q, QMI_SERVICE_NAS, q->cid_nas,
                        QMI_NAS_MSG_SET_SYS_SEL_PREF, tlvs, len,
                        resp, sizeof(resp), &resp_len, err, QMI_TIMEOUT_MS);
}

/* Force network re-search: automatic registration. */
static int nas_force_search(struct qmi *q, uint16_t *err)
{
    uint8_t action = 0; /* 0 = automatic */
    uint8_t tlvs[16];
    int len = tlv_add(tlvs, sizeof(tlvs), 0, 0x01, &action, 1);
    uint8_t resp[256];
    size_t resp_len = 0;
    return qmi_transact(q, QMI_SERVICE_NAS, q->cid_nas,
                        QMI_NAS_MSG_INITIATE_NETWORK_REGISTER, tlvs, len,
                        resp, sizeof(resp), &resp_len, err, QMI_TIMEOUT_MS);
}

static int dms_set_mode(struct qmi *q, uint8_t mode, uint16_t *err)
{
    if (!q->cid_dms) {
        *err = 0x0016; /* device-unsupported */
        return 1;
    }
    uint8_t tlvs[16];
    int len = tlv_add(tlvs, sizeof(tlvs), 0, 0x01, &mode, 1);
    uint8_t resp[256];
    size_t resp_len = 0;
    return qmi_transact(q, QMI_SERVICE_DMS, q->cid_dms,
                        QMI_DMS_MSG_SET_OPERATING_MODE, tlvs, len,
                        resp, sizeof(resp), &resp_len, err, QMI_TIMEOUT_MS);
}

static int dms_get_mode(struct qmi *q, uint8_t *mode, uint16_t *err)
{
    if (!q->cid_dms) {
        *err = 0x0016;
        return 1;
    }
    uint8_t resp[256];
    size_t resp_len = 0;
    int rc = qmi_transact(q, QMI_SERVICE_DMS, q->cid_dms,
                          QMI_DMS_MSG_GET_OPERATING_MODE, NULL, 0,
                          resp, sizeof(resp), &resp_len, err, QMI_TIMEOUT_MS);
    if (rc != 0)
        return rc;
    const uint8_t *v;
    uint16_t vl;
    if (tlv_find(resp, resp_len, 0x01, &v, &vl) && vl >= 1) {
        *mode = v[0];
        return 0;
    }
    *err = 0x002C; /* unknown */
    return 1;
}

/* ---------------- saved original state ---------------- */
static const char *g_state_file = DEFAULT_STATE_FILE;

static int state_save_if_absent(const struct sys_sel_pref *p)
{
    if (access(g_state_file, F_OK) == 0)
        return 0; /* keep the first-saved original */
    FILE *f = fopen(g_state_file, "w");
    if (!f)
        return -1;
    fprintf(f, "mode_pref=0x%04x\n", p->has_mode ? p->mode_pref : NAS_MODE_PREF_ALL_LEGACY);
    fprintf(f, "lte_band_pref=0x%016" PRIx64 "\n",
            p->has_lte ? p->lte_band_pref : (uint64_t)0xFFFFFFFFFFFFFFFFULL);
    fprintf(f, "band_pref=0x%016" PRIx64 "\n", p->has_band ? p->band_pref : 0);
    fclose(f);
    log_msg("saved original band settings to %s", g_state_file);
    return 0;
}

static int state_load(struct sys_sel_pref *p)
{
    FILE *f = fopen(g_state_file, "r");
    if (!f)
        return -1;
    memset(p, 0, sizeof(*p));
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        unsigned long long v;
        if (sscanf(line, "mode_pref=%llx", &v) == 1) {
            p->has_mode = 1;
            p->mode_pref = (uint16_t)v;
        } else if (sscanf(line, "lte_band_pref=%llx", &v) == 1) {
            p->has_lte = 1;
            p->lte_band_pref = v;
        } else if (sscanf(line, "band_pref=%llx", &v) == 1 && v != 0) {
            p->has_band = 1;
            p->band_pref = v;
        }
    }
    fclose(f);
    return (p->has_mode || p->has_lte) ? 0 : -1;
}

/* ---------------- command execution ---------------- */
/* Output sink: either stdout (CLI) or a socket fd (TCP server). */
struct out {
    int fd; /* -1 = stdout */
};

static void out_printf(struct out *o, const char *fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if (n >= (int)sizeof(buf))
        n = sizeof(buf) - 1;
    if (o->fd < 0) {
        fwrite(buf, 1, n, stdout);
        fflush(stdout);
    } else {
        size_t off = 0;
        while (off < (size_t)n) {
            ssize_t w = write(o->fd, buf + off, n - off);
            if (w < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            off += w;
        }
    }
}

static void print_pref(struct out *o, const char *label,
                       const struct sys_sel_pref *p)
{
    char bands[512];
    if (p->has_mode)
        out_printf(o, "%s mode_pref=0x%04x (%s%s%s%s%s%s)\n", label,
                   p->mode_pref,
                   (p->mode_pref & NAS_MODE_PREF_CDMA) ? "CDMA " : "",
                   (p->mode_pref & NAS_MODE_PREF_EVDO) ? "EVDO " : "",
                   (p->mode_pref & NAS_MODE_PREF_GSM) ? "GSM " : "",
                   (p->mode_pref & NAS_MODE_PREF_UMTS) ? "UMTS " : "",
                   (p->mode_pref & NAS_MODE_PREF_LTE) ? "LTE " : "",
                   (p->mode_pref & NAS_MODE_PREF_TDSCDMA) ? "TD-SCDMA" : "");
    if (p->has_lte) {
        mask_to_bands(p->lte_band_pref, bands, sizeof(bands));
        out_printf(o, "%s lte_band_pref=0x%016" PRIx64 " bands=%s\n",
                   label, p->lte_band_pref, bands);
    }
    if (p->has_band)
        out_printf(o, "%s band_pref=0x%016" PRIx64 "\n", label, p->band_pref);
}

static int cmd_get(struct qmi *q, struct out *o)
{
    struct sys_sel_pref p;
    uint16_t err = 0;
    int rc = nas_get_pref(q, &p, &err);
    if (rc == 1) {
        out_printf(o, "ERR get-pref qmi-error=%s (0x%04x)\n",
                   qmi_error_str(err), err);
        return -1;
    }
    if (rc != 0) {
        out_printf(o, "ERR get-pref transport failure (timeout/no response)\n");
        return -1;
    }
    print_pref(o, "PREF", &p);
    out_printf(o, "OK\n");
    return 0;
}

static int cmd_status(struct qmi *q, struct out *o)
{
    uint8_t resp[2048];
    size_t resp_len = 0;
    uint16_t err = 0;
    const uint8_t *v;
    uint16_t vl;

    int rc = qmi_transact(q, QMI_SERVICE_NAS, q->cid_nas,
                          QMI_NAS_MSG_GET_SERVING_SYSTEM, NULL, 0,
                          resp, sizeof(resp), &resp_len, &err, QMI_TIMEOUT_MS);
    if (rc == 0) {
        if (tlv_find(resp, resp_len, 0x01, &v, &vl) && vl >= 5) {
            /* serving system: reg u8, cs u8, ps u8, network u8,
               rat count u8, rats[] */
            out_printf(o, "STATUS reg=%s cs_attach=%u ps_attach=%u rats=",
                       reg_state_name(v[0]), v[1], v[2]);
            uint8_t nrat = v[4];
            for (int i = 0; i < nrat && 5 + i < vl; i++)
                out_printf(o, "%s%s", i ? "," : "", rat_name(v[5 + i]));
            out_printf(o, "\n");
        }
        if (tlv_find(resp, resp_len, 0x12, &v, &vl) && vl >= 4) {
            /* current PLMN: mcc u16, mnc u16, name string */
            char name[64] = "";
            if (vl > 4) {
                size_t nl = vl - 4;
                if (nl >= sizeof(name))
                    nl = sizeof(name) - 1;
                memcpy(name, v + 4, nl);
            }
            out_printf(o, "STATUS plmn=%03u-%02u name=%s\n",
                       rd16(v), rd16(v + 2), name);
        }
    } else if (rc == 1) {
        out_printf(o, "STATUS serving-system qmi-error=%s (0x%04x)\n",
                   qmi_error_str(err), err);
    }

    rc = qmi_transact(q, QMI_SERVICE_NAS, q->cid_nas,
                      QMI_NAS_MSG_GET_RF_BAND_INFO, NULL, 0,
                      resp, sizeof(resp), &resp_len, &err, QMI_TIMEOUT_MS);
    if (rc == 0) {
        /* Extended list 0x11: count u8, entries {rat u8, band u32, chan u32} */
        if (tlv_find(resp, resp_len, 0x11, &v, &vl) && vl >= 1) {
            uint8_t count = v[0];
            const uint8_t *e = v + 1;
            for (int i = 0; i < count && (e - v) + 9 <= vl; i++, e += 9) {
                uint32_t band = rd32(e + 1);
                uint32_t chan = rd32(e + 5);
                int lte = eutran_band_from_active(band);
                if (e[0] == 0x08 && lte > 0)
                    out_printf(o, "RF rat=LTE band=%d channel=%u\n", lte, chan);
                else
                    out_printf(o, "RF rat=%s band_class=%u channel=%u\n",
                               rat_name(e[0]), band, chan);
            }
        } else if (tlv_find(resp, resp_len, 0x01, &v, &vl) && vl >= 1) {
            /* List 0x01: count u8, entries {rat u8, band u16, chan u16} */
            uint8_t count = v[0];
            const uint8_t *e = v + 1;
            for (int i = 0; i < count && (e - v) + 5 <= vl; i++, e += 5) {
                uint16_t band = rd16(e + 1);
                uint16_t chan = rd16(e + 3);
                int lte = eutran_band_from_active(band);
                if (e[0] == 0x08 && lte > 0)
                    out_printf(o, "RF rat=LTE band=%d channel=%u\n", lte, chan);
                else
                    out_printf(o, "RF rat=%s band_class=%u channel=%u\n",
                               rat_name(e[0]), band, chan);
            }
        }
        /* Bandwidth list 0x12: count u8, entries {rat u8, bandwidth u32} */
        if (tlv_find(resp, resp_len, 0x12, &v, &vl) && vl >= 1) {
            uint8_t count = v[0];
            const uint8_t *e = v + 1;
            for (int i = 0; i < count && (e - v) + 5 <= vl; i++, e += 5)
                out_printf(o, "RF rat=%s bandwidth=%u\n",
                           rat_name(e[0]), rd32(e + 1));
        }
    } else if (rc == 1) {
        out_printf(o, "RF qmi-error=%s (0x%04x)\n", qmi_error_str(err), err);
    }

    uint8_t mode = 0xFF;
    if (dms_get_mode(q, &mode, &err) == 0)
        out_printf(o, "STATUS operating_mode=%s\n", dms_mode_name(mode));

    out_printf(o, "OK\n");
    return 0;
}

/* Shared SET logic: save original, apply pref, verify, re-search. */
static int apply_pref(struct qmi *q, struct out *o,
                      const struct sys_sel_pref *target,
                      int permanent, int do_search, const char *what)
{
    struct sys_sel_pref cur;
    uint16_t err = 0;
    if (nas_get_pref(q, &cur, &err) == 0)
        state_save_if_absent(&cur);

    uint8_t duration = permanent ? NAS_CHANGE_PERMANENT : NAS_CHANGE_POWER_CYCLE;
    int rc = nas_set_pref(q, target, duration, &err);
    if (rc == 1) {
        out_printf(o, "ERR %s qmi-error=%s (0x%04x)\n",
                   what, qmi_error_str(err), err);
        return -1;
    }
    if (rc != 0) {
        out_printf(o, "ERR %s transport failure (timeout/no response)\n", what);
        return -1;
    }
    out_printf(o, "%s applied (duration=%s)\n", what,
               permanent ? "permanent" : "power-cycle");

    struct sys_sel_pref now;
    if (nas_get_pref(q, &now, &err) == 0)
        print_pref(o, "PREF", &now);

    if (do_search) {
        rc = nas_force_search(q, &err);
        if (rc == 0)
            out_printf(o, "SEARCH triggered (automatic registration)\n");
        else if (rc == 1)
            out_printf(o, "SEARCH qmi-error=%s (0x%04x); modem may still "
                          "re-search on its own\n", qmi_error_str(err), err);
        else
            out_printf(o, "SEARCH transport failure\n");
    }
    out_printf(o, "OK\n");
    return 0;
}

static int cmd_set_lte(struct qmi *q, struct out *o, uint64_t mask,
                       int permanent, int do_search)
{
    struct sys_sel_pref target = {
        .has_mode = 1, .mode_pref = NAS_MODE_PREF_LTE,
        .has_lte = 1, .lte_band_pref = mask,
    };
    char bands[512], what[600];
    mask_to_bands(mask, bands, sizeof(bands));
    snprintf(what, sizeof(what), "SET LTE bands=%s mask=0x%016" PRIx64,
             bands, mask);
    log_msg("%s permanent=%d search=%d", what, permanent, do_search);
    return apply_pref(q, o, &target, permanent, do_search, what);
}

static int cmd_reset(struct qmi *q, struct out *o, int permanent,
                     int do_search, int force_all)
{
    struct sys_sel_pref target;
    const char *what;
    if (!force_all && state_load(&target) == 0) {
        what = "RESET (restore saved original)";
    } else {
        memset(&target, 0, sizeof(target));
        target.has_mode = 1;
        target.mode_pref = NAS_MODE_PREF_ALL_LEGACY;
        target.has_lte = 1;
        target.lte_band_pref = 0xFFFFFFFFFFFFFFFFULL;
        what = "RESET (all bands, all RATs)";
    }
    log_msg("%s permanent=%d search=%d", what, permanent, do_search);
    return apply_pref(q, o, &target, permanent, do_search, what);
}

static int cmd_search(struct qmi *q, struct out *o)
{
    uint16_t err = 0;
    int rc = nas_force_search(q, &err);
    if (rc == 0) {
        out_printf(o, "SEARCH triggered (automatic registration)\nOK\n");
        return 0;
    }
    if (rc == 1) {
        /* Fallback: low-power -> online cycle forces a fresh search. */
        out_printf(o, "SEARCH register qmi-error=%s (0x%04x); trying "
                      "low-power cycle\n", qmi_error_str(err), err);
        if (dms_set_mode(q, DMS_MODE_LOW_POWER, &err) == 0) {
            sleep(2);
            if (dms_set_mode(q, DMS_MODE_ONLINE, &err) == 0) {
                out_printf(o, "SEARCH low-power cycle done\nOK\n");
                return 0;
            }
        }
        out_printf(o, "ERR search qmi-error=%s (0x%04x)\n",
                   qmi_error_str(err), err);
        return -1;
    }
    out_printf(o, "ERR search transport failure\n");
    return -1;
}

static int cmd_modem_mode(struct qmi *q, struct out *o, uint8_t mode,
                          const char *what)
{
    uint16_t err = 0;
    log_msg("MODEM %s", what);
    int rc = dms_set_mode(q, mode, &err);
    if (rc == 0) {
        out_printf(o, "MODEM %s accepted\nOK\n", what);
        return 0;
    }
    if (rc == 1)
        out_printf(o, "ERR modem %s qmi-error=%s (0x%04x)\n",
                   what, qmi_error_str(err), err);
    else
        out_printf(o, "ERR modem %s transport failure\n", what);
    return -1;
}

static void print_help(struct out *o)
{
    out_printf(o,
        "bandctl %s - MDM9x07 RF band control\n"
        "Commands:\n"
        "  GET                          current band/mode preference\n"
        "  STATUS                       registration, PLMN, active RF band\n"
        "  SET LTE <b>[,<b>...] [PERMANENT] [NOSEARCH]\n"
        "                               lock to LTE band(s) only, then re-search\n"
        "                               e.g. SET LTE 3   /   SET LTE 1,3,7\n"
        "  SET MASK 0x<hex> [PERMANENT] [NOSEARCH]\n"
        "                               lock by raw LTE band mask (bit band-1)\n"
        "  RESET [ALL] [PERMANENT] [NOSEARCH]\n"
        "                               restore saved original (or ALL bands)\n"
        "  SEARCH                       force network re-search\n"
        "  MODEM RESET                  reset modem (DMS operating mode)\n"
        "  MODEM LOWPOWER | MODEM ONLINE\n"
        "  HELP | QUIT\n"
        "Default change duration is power-cycle (reboot restores defaults);\n"
        "add PERMANENT to persist across reboots.\n",
        BANDCTL_VERSION);
}

/* Execute one text command line. Returns 0 normally, 1 if client said QUIT. */
static int exec_command(struct qmi *q, struct out *o, char *line)
{
    /* tokenize (max 8 tokens) */
    char *tok[8];
    int ntok = 0;
    char *save = NULL;
    for (char *t = strtok_r(line, " \t\r\n", &save);
         t && ntok < 8;
         t = strtok_r(NULL, " \t\r\n", &save))
        tok[ntok++] = t;
    if (ntok == 0)
        return 0;

    int permanent = 0, do_search = 1, force_all = 0;
    for (int i = 1; i < ntok; i++) {
        if (!strcasecmp(tok[i], "PERMANENT"))
            permanent = 1;
        else if (!strcasecmp(tok[i], "NOSEARCH"))
            do_search = 0;
        else if (!strcasecmp(tok[i], "ALL"))
            force_all = 1;
    }

    if (!strcasecmp(tok[0], "HELP") || !strcasecmp(tok[0], "?")) {
        print_help(o);
        out_printf(o, "OK\n");
    } else if (!strcasecmp(tok[0], "QUIT") || !strcasecmp(tok[0], "EXIT")) {
        out_printf(o, "BYE\n");
        return 1;
    } else if (!strcasecmp(tok[0], "GET")) {
        cmd_get(q, o);
    } else if (!strcasecmp(tok[0], "STATUS")) {
        cmd_status(q, o);
    } else if (!strcasecmp(tok[0], "SET") && ntok >= 3 &&
               !strcasecmp(tok[1], "LTE")) {
        uint64_t mask;
        char err[128];
        if (bands_to_mask(tok[2], &mask, err, sizeof(err)) < 0)
            out_printf(o, "ERR %s\n", err);
        else
            cmd_set_lte(q, o, mask, permanent, do_search);
    } else if (!strcasecmp(tok[0], "SET") && ntok >= 3 &&
               !strcasecmp(tok[1], "MASK")) {
        char *end;
        uint64_t mask = strtoull(tok[2], &end, 0);
        if (end == tok[2] || mask == 0)
            out_printf(o, "ERR invalid mask '%s'\n", tok[2]);
        else
            cmd_set_lte(q, o, mask, permanent, do_search);
    } else if (!strcasecmp(tok[0], "RESET")) {
        cmd_reset(q, o, permanent, do_search, force_all);
    } else if (!strcasecmp(tok[0], "SEARCH")) {
        cmd_search(q, o);
    } else if (!strcasecmp(tok[0], "MODEM") && ntok >= 2) {
        if (!strcasecmp(tok[1], "RESET"))
            cmd_modem_mode(q, o, DMS_MODE_RESET, "reset");
        else if (!strcasecmp(tok[1], "LOWPOWER"))
            cmd_modem_mode(q, o, DMS_MODE_LOW_POWER, "low-power");
        else if (!strcasecmp(tok[1], "ONLINE"))
            cmd_modem_mode(q, o, DMS_MODE_ONLINE, "online");
        else if (!strcasecmp(tok[1], "OFFLINE"))
            cmd_modem_mode(q, o, DMS_MODE_OFFLINE, "offline");
        else
            out_printf(o, "ERR unknown MODEM subcommand '%s'\n", tok[1]);
    } else {
        out_printf(o, "ERR unknown command '%s' (try HELP)\n", tok[0]);
    }
    return 0;
}

/* ---------------- TCP server ---------------- */
#define MAX_CLIENTS 8

struct client {
    int fd;
    char buf[1024];
    size_t len;
    int authed;
};

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

static int run_server(struct qmi *q, const char *bind_addr, int port,
                      const char *token)
{
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) {
        log_msg("socket: %s", strerror(errno));
        return -1;
    }
    int one = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (!bind_addr || !strcmp(bind_addr, "0.0.0.0"))
        addr.sin_addr.s_addr = INADDR_ANY;
    else if (inet_pton(AF_INET, bind_addr, &addr.sin_addr) != 1) {
        log_msg("invalid bind address %s", bind_addr);
        close(srv);
        return -1;
    }
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        log_msg("bind %s:%d: %s", bind_addr ? bind_addr : "0.0.0.0", port,
                strerror(errno));
        close(srv);
        return -1;
    }
    if (listen(srv, 8) < 0) {
        log_msg("listen: %s", strerror(errno));
        close(srv);
        return -1;
    }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);
    log_msg("bandctl %s serving on %s:%d (QMI %s)%s", BANDCTL_VERSION,
            bind_addr ? bind_addr : "0.0.0.0", port, q->device,
            token ? " [token auth]" : " [no auth]");

    struct client clients[MAX_CLIENTS];
    for (int i = 0; i < MAX_CLIENTS; i++)
        clients[i].fd = -1;

    while (!g_stop) {
        struct pollfd pfds[MAX_CLIENTS + 1];
        pfds[0].fd = srv;
        pfds[0].events = POLLIN;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            pfds[i + 1].fd = clients[i].fd;
            pfds[i + 1].events = POLLIN;
        }
        int r = poll(pfds, MAX_CLIENTS + 1, 1000);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            log_msg("poll: %s", strerror(errno));
            break;
        }
        if (pfds[0].revents & POLLIN) {
            struct sockaddr_in ca;
            socklen_t calen = sizeof(ca);
            int cfd = accept(srv, (struct sockaddr *)&ca, &calen);
            if (cfd >= 0) {
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++)
                    if (clients[i].fd < 0) { slot = i; break; }
                if (slot < 0) {
                    const char *msg = "ERR too many clients\n";
                    (void)!write(cfd, msg, strlen(msg));
                    close(cfd);
                } else {
                    clients[slot].fd = cfd;
                    clients[slot].len = 0;
                    clients[slot].authed = token ? 0 : 1;
                    char ip[INET_ADDRSTRLEN];
                    inet_ntop(AF_INET, &ca.sin_addr, ip, sizeof(ip));
                    log_msg("client connected: %s:%d", ip, ntohs(ca.sin_port));
                    struct out o = { .fd = cfd };
                    out_printf(&o, "bandctl %s ready (HELP for commands)%s\n",
                               BANDCTL_VERSION,
                               token ? "; AUTH <token> first" : "");
                }
            }
        }
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd < 0 || !(pfds[i + 1].revents & (POLLIN | POLLHUP | POLLERR)))
                continue;
            struct client *c = &clients[i];
            ssize_t n = read(c->fd, c->buf + c->len, sizeof(c->buf) - 1 - c->len);
            if (n <= 0) {
                log_msg("client disconnected");
                close(c->fd);
                c->fd = -1;
                continue;
            }
            c->len += n;
            c->buf[c->len] = '\0';
            char *nl;
            while ((nl = strchr(c->buf, '\n')) != NULL) {
                *nl = '\0';
                char line[1024];
                snprintf(line, sizeof(line), "%s", c->buf);
                size_t used = (nl - c->buf) + 1;
                memmove(c->buf, c->buf + used, c->len - used);
                c->len -= used;
                c->buf[c->len] = '\0';

                struct out o = { .fd = c->fd };
                if (!c->authed) {
                    if (!strncasecmp(line, "AUTH ", 5) &&
                        token && !strcmp(line + 5, token)) {
                        c->authed = 1;
                        out_printf(&o, "OK authenticated\n");
                    } else {
                        out_printf(&o, "ERR authentication required\n");
                    }
                    continue;
                }
                log_msg("cmd: %s", line);
                if (exec_command(q, &o, line) == 1) {
                    close(c->fd);
                    c->fd = -1;
                    break;
                }
            }
            if (c->fd >= 0 && c->len >= sizeof(c->buf) - 1)
                c->len = 0; /* overlong line: drop */
        }
    }
    for (int i = 0; i < MAX_CLIENTS; i++)
        if (clients[i].fd >= 0)
            close(clients[i].fd);
    close(srv);
    log_msg("server stopped");
    return 0;
}

/* ---------------- main ---------------- */
static void usage(void)
{
    printf(
        "bandctl %s - Qualcomm MDM9x07 RF band selection/control tool\n"
        "\n"
        "Usage:\n"
        "  bandctl serve [--port %d] [--bind ADDR] [--token TOKEN] [--device PATH]\n"
        "  bandctl get|status|search|modem-reset [--device PATH]\n"
        "  bandctl set lte <b>[,<b>...] [--permanent] [--nosearch] [--device PATH]\n"
        "  bandctl set mask 0x<hex> [--permanent] [--nosearch] [--device PATH]\n"
        "  bandctl reset [--all] [--permanent] [--nosearch] [--device PATH]\n"
        "  bandctl probe [--device PATH]   test QMI channel(s)\n"
        "\n"
        "Options:\n"
        "  --device PATH   QMI control device (default: auto-detect\n"
        "                  wwan0qmi0, qmi0, smdcntl0-7, cdc-wdm0/1;\n"
        "                  or $BANDCTL_DEVICE)\n"
        "  --state FILE    saved-original state file (default %s)\n"
        "\n"
        "TCP protocol (serve mode, one command per line):\n"
        "  GET | STATUS | SET LTE 3 | SET LTE 1,3,7 PERMANENT |\n"
        "  SET MASK 0x4 | RESET | RESET ALL | SEARCH |\n"
        "  MODEM RESET | MODEM LOWPOWER | MODEM ONLINE | HELP | QUIT\n",
        BANDCTL_VERSION, DEFAULT_PORT, DEFAULT_STATE_FILE);
}

int main(int argc, char **argv)
{
    const char *device = NULL;
    const char *bind_addr = NULL;
    const char *token = NULL;
    int port = DEFAULT_PORT;
    int permanent = 0, do_search = 1, force_all = 0;

    /* Extract options anywhere; remaining positionals form the command. */
    char *pos[16];
    int npos = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--device") && i + 1 < argc)
            device = argv[++i];
        else if (!strcmp(argv[i], "--port") && i + 1 < argc)
            port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--bind") && i + 1 < argc)
            bind_addr = argv[++i];
        else if (!strcmp(argv[i], "--token") && i + 1 < argc)
            token = argv[++i];
        else if (!strcmp(argv[i], "--state") && i + 1 < argc)
            g_state_file = argv[++i];
        else if (!strcmp(argv[i], "--permanent"))
            permanent = 1;
        else if (!strcmp(argv[i], "--nosearch"))
            do_search = 0;
        else if (!strcmp(argv[i], "--all"))
            force_all = 1;
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage();
            return 0;
        } else if (npos < 16)
            pos[npos++] = argv[i];
    }
    if (npos == 0) {
        usage();
        return 1;
    }

    if (!strcasecmp(pos[0], "probe")) {
        if (device) {
            int ok = qmi_probe(device) == 0;
            printf("%s: %s\n", device, ok ? "QMI OK" : "no response");
            return ok ? 0 : 1;
        }
        int any = 0;
        for (int i = 0; candidate_devices[i]; i++) {
            if (access(candidate_devices[i], F_OK) != 0)
                continue;
            int ok = qmi_probe(candidate_devices[i]) == 0;
            printf("%s: %s\n", candidate_devices[i],
                   ok ? "QMI OK" : "exists, no QMI response");
            any |= ok;
        }
        if (!any)
            printf("no QMI device answered\n");
        return any ? 0 : 1;
    }

    struct qmi q;
    if (qmi_connect(&q, device) < 0)
        return 1;

    struct out o = { .fd = -1 };
    int rc = 0;
    if (!strcasecmp(pos[0], "serve")) {
        rc = run_server(&q, bind_addr, port, token);
    } else if (!strcasecmp(pos[0], "get")) {
        rc = cmd_get(&q, &o);
    } else if (!strcasecmp(pos[0], "status")) {
        rc = cmd_status(&q, &o);
    } else if (!strcasecmp(pos[0], "search")) {
        rc = cmd_search(&q, &o);
    } else if (!strcasecmp(pos[0], "modem-reset")) {
        rc = cmd_modem_mode(&q, &o, DMS_MODE_RESET, "reset");
    } else if (!strcasecmp(pos[0], "reset")) {
        rc = cmd_reset(&q, &o, permanent, do_search, force_all);
    } else if (!strcasecmp(pos[0], "set") && npos >= 3 &&
               !strcasecmp(pos[1], "lte")) {
        uint64_t mask;
        char err[128];
        if (bands_to_mask(pos[2], &mask, err, sizeof(err)) < 0) {
            fprintf(stderr, "ERR %s\n", err);
            rc = -1;
        } else
            rc = cmd_set_lte(&q, &o, mask, permanent, do_search);
    } else if (!strcasecmp(pos[0], "set") && npos >= 3 &&
               !strcasecmp(pos[1], "mask")) {
        uint64_t mask = strtoull(pos[2], NULL, 0);
        if (mask == 0) {
            fprintf(stderr, "ERR invalid mask '%s'\n", pos[2]);
            rc = -1;
        } else
            rc = cmd_set_lte(&q, &o, mask, permanent, do_search);
    } else {
        usage();
        rc = 1;
    }

    qmi_disconnect(&q);
    return rc == 0 ? 0 : 1;
}
