/*
 * mock_modem - fake QMI modem on a PTY, for testing bandctl without hardware.
 *
 * Creates a PTY pair, prints the slave path (point bandctl --device at it),
 * and answers CTL/NAS/DMS requests like an MDM9x07 would. Every request is
 * logged to stdout so test scripts can assert on what bandctl sent.
 *
 * State: starts with mode_pref=0x1f, lte_band_pref=all, operating mode
 * online, registered on LTE band 3. SET updates state; GET reflects it.
 */
#define _XOPEN_SOURCE 600
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

static uint16_t rd16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static uint64_t rd64(const uint8_t *p)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--)
        v = (v << 8) | p[i];
    return v;
}
static void wr16(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = v >> 8; }
static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF;
    p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF;
}
static void wr64(uint8_t *p, uint64_t v)
{
    for (int i = 0; i < 8; i++) { p[i] = v & 0xFF; v >>= 8; }
}

static uint16_t g_mode_pref = 0x001F;
static uint64_t g_lte_mask = 0xFFFFFFFFFFFFFFFFULL;
static uint64_t g_band_pref = 0;
static uint8_t g_op_mode = 0; /* online */

static int tlv_add(uint8_t *buf, int len, uint8_t type, const void *val, uint16_t vlen)
{
    buf[len] = type;
    wr16(buf + len + 1, vlen);
    memcpy(buf + len + 3, val, vlen);
    return len + 3 + vlen;
}

static int tlv_find(const uint8_t *blob, int blob_len, uint8_t type,
                    const uint8_t **value, uint16_t *len)
{
    int off = 0;
    while (off + 3 <= blob_len) {
        uint16_t l = rd16(blob + off + 1);
        if (off + 3 + l > blob_len)
            break;
        if (blob[off] == type) {
            *value = blob + off + 3;
            *len = l;
            return 1;
        }
        off += 3 + l;
    }
    return 0;
}

/* Build a response frame. Returns frame length. */
static int build_response(uint8_t *frame, uint8_t service, uint8_t cid,
                          uint16_t txn, uint16_t msg_id,
                          const uint8_t *tlvs, int tlv_len)
{
    frame[0] = 0x01;
    frame[3] = 0x80; /* QMUX flags: from modem */
    frame[4] = service;
    frame[5] = cid;
    int hdr;
    if (service == 0x00) {
        frame[6] = 0x01; /* CTL response flag */
        frame[7] = (uint8_t)txn;
        wr16(frame + 8, msg_id);
        wr16(frame + 10, tlv_len);
        hdr = 12;
    } else {
        frame[6] = 0x02; /* service response flag */
        wr16(frame + 7, txn);
        wr16(frame + 9, msg_id);
        wr16(frame + 11, tlv_len);
        hdr = 13;
    }
    memcpy(frame + hdr, tlvs, tlv_len);
    int total = hdr + tlv_len;
    wr16(frame + 1, total - 1);
    return total;
}

static int add_result(uint8_t *tlvs, int len, uint16_t result, uint16_t error)
{
    uint8_t v[4];
    wr16(v, result);
    wr16(v + 2, error);
    return tlv_add(tlvs, len, 0x02, v, 4);
}

int main(void)
{
    int master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0 || grantpt(master) < 0 || unlockpt(master) < 0) {
        perror("openpty");
        return 1;
    }
    char *slave = ptsname(master);
    printf("PTY %s\n", slave);
    fflush(stdout);

    uint8_t buf[8192];
    size_t buflen = 0;
    for (;;) {
        ssize_t n = read(master, buf + buflen, sizeof(buf) - buflen);
        if (n <= 0) {
            /* slave closed; wait briefly and continue (bandctl may reopen) */
            usleep(100000);
            continue;
        }
        buflen += n;
        while (buflen >= 3) {
            if (buf[0] != 0x01) {
                memmove(buf, buf + 1, --buflen);
                continue;
            }
            size_t flen = (size_t)rd16(buf + 1) + 1;
            if (buflen < flen)
                break;
            uint8_t *f = buf;
            uint8_t service = f[4], cid = f[5];
            uint16_t txn, msg_id;
            const uint8_t *tlvs;
            int tlv_len;
            if (service == 0x00) {
                txn = f[7];
                msg_id = rd16(f + 8);
                tlvs = f + 12;
                tlv_len = flen - 12;
            } else {
                txn = rd16(f + 7);
                msg_id = rd16(f + 9);
                tlvs = f + 13;
                tlv_len = flen - 13;
            }

            uint8_t resp_tlvs[1024];
            int rlen = 0;
            uint8_t resp_cid = cid;

            if (service == 0x00 && msg_id == 0x0021) { /* CTL get version */
                printf("REQ CTL GET_VERSION_INFO\n");
                uint8_t list[1 + 3 * 4];
                list[0] = 3;
                /* entries: service u8, major u16, minor u16 (5 bytes each
                   in real spec; bandctl does not parse this) */
                memset(list + 1, 0, sizeof(list) - 1);
                list[1] = 0x02; list[6] = 0x03; list[11] = 0x01;
                rlen = add_result(resp_tlvs, rlen, 0, 0);
                rlen = tlv_add(resp_tlvs, rlen, 0x01, list, sizeof(list));
            } else if (service == 0x00 && msg_id == 0x0022) { /* allocate CID */
                const uint8_t *v; uint16_t vl;
                uint8_t svc = 0;
                if (tlv_find(tlvs, tlv_len, 0x01, &v, &vl) && vl >= 1)
                    svc = v[0];
                uint8_t new_cid = (svc == 0x03) ? 1 : 2;
                printf("REQ CTL ALLOCATE_CID service=0x%02x -> cid=%u\n", svc, new_cid);
                uint8_t info[2] = { svc, new_cid };
                rlen = add_result(resp_tlvs, rlen, 0, 0);
                rlen = tlv_add(resp_tlvs, rlen, 0x01, info, 2);
                resp_cid = 0;
            } else if (service == 0x00 && msg_id == 0x0023) { /* release CID */
                printf("REQ CTL RELEASE_CID\n");
                rlen = add_result(resp_tlvs, rlen, 0, 0);
                resp_cid = 0;
            } else if (service == 0x00 && msg_id == 0x0020) { /* set instance */
                printf("REQ CTL SET_INSTANCE_ID\n");
                rlen = add_result(resp_tlvs, rlen, 0, 0);
                resp_cid = 0;
            } else if (service == 0x03 && msg_id == 0x0034) { /* NAS get pref */
                printf("REQ NAS GET_SYS_SEL_PREF\n");
                rlen = add_result(resp_tlvs, rlen, 0, 0);
                uint8_t b[8];
                wr16(b, g_mode_pref);
                rlen = tlv_add(resp_tlvs, rlen, 0x11, b, 2);
                wr64(b, g_band_pref);
                rlen = tlv_add(resp_tlvs, rlen, 0x12, b, 8);
                wr64(b, g_lte_mask);
                rlen = tlv_add(resp_tlvs, rlen, 0x15, b, 8);
            } else if (service == 0x03 && msg_id == 0x0033) { /* NAS set pref */
                const uint8_t *v; uint16_t vl;
                int duration = -1;
                if (tlv_find(tlvs, tlv_len, 0x11, &v, &vl) && vl >= 2)
                    g_mode_pref = rd16(v);
                if (tlv_find(tlvs, tlv_len, 0x12, &v, &vl) && vl >= 8)
                    g_band_pref = rd64(v);
                if (tlv_find(tlvs, tlv_len, 0x15, &v, &vl) && vl >= 8)
                    g_lte_mask = rd64(v);
                if (tlv_find(tlvs, tlv_len, 0x17, &v, &vl) && vl >= 1)
                    duration = v[0];
                printf("REQ NAS SET_SYS_SEL_PREF mode_pref=0x%04x "
                       "lte_band_pref=0x%016" PRIx64 " band_pref=0x%016" PRIx64
                       " duration=%d\n",
                       g_mode_pref, g_lte_mask, g_band_pref, duration);
                rlen = add_result(resp_tlvs, rlen, 0, 0);
            } else if (service == 0x03 && msg_id == 0x0022) { /* initiate register */
                printf("REQ NAS INITIATE_NETWORK_REGISTER\n");
                rlen = add_result(resp_tlvs, rlen, 0, 0);
            } else if (service == 0x03 && msg_id == 0x0024) { /* serving system */
                printf("REQ NAS GET_SERVING_SYSTEM\n");
                rlen = add_result(resp_tlvs, rlen, 0, 0);
                uint8_t ss[6] = { 1, 2, 1, 1, 1, 8 }; /* reg, cs, ps, net, nrat, LTE */
                rlen = tlv_add(resp_tlvs, rlen, 0x01, ss, 6);
                uint8_t plmn[4 + 8];
                wr16(plmn, 310);
                wr16(plmn + 2, 260);
                memcpy(plmn + 4, "MockNet", 8);
                rlen = tlv_add(resp_tlvs, rlen, 0x12, plmn, 4 + 8);
            } else if (service == 0x03 && msg_id == 0x0031) { /* RF band info */
                printf("REQ NAS GET_RF_BAND_INFO\n");
                rlen = add_result(resp_tlvs, rlen, 0, 0);
                /* extended list: count, {rat u8, band u32, chan u32}
                   LTE band 3 = active band 122, EARFCN 1650 */
                uint8_t ext[1 + 9];
                ext[0] = 1;
                ext[1] = 0x08;
                wr32(ext + 2, 122);
                wr32(ext + 6, 1650);
                rlen = tlv_add(resp_tlvs, rlen, 0x11, ext, sizeof(ext));
                uint8_t bw[1 + 5];
                bw[0] = 1;
                bw[1] = 0x08;
                wr32(bw + 2, 20);
                rlen = tlv_add(resp_tlvs, rlen, 0x12, bw, sizeof(bw));
            } else if (service == 0x02 && msg_id == 0x002E) { /* DMS set mode */
                const uint8_t *v; uint16_t vl;
                if (tlv_find(tlvs, tlv_len, 0x01, &v, &vl) && vl >= 1)
                    g_op_mode = v[0];
                printf("REQ DMS SET_OPERATING_MODE mode=%u\n", g_op_mode);
                rlen = add_result(resp_tlvs, rlen, 0, 0);
                if (g_op_mode == 4)
                    g_op_mode = 0; /* reset completes -> online */
            } else if (service == 0x02 && msg_id == 0x002D) { /* DMS get mode */
                printf("REQ DMS GET_OPERATING_MODE\n");
                rlen = add_result(resp_tlvs, rlen, 0, 0);
                rlen = tlv_add(resp_tlvs, rlen, 0x01, &g_op_mode, 1);
            } else {
                printf("REQ UNKNOWN service=0x%02x msg=0x%04x\n", service, msg_id);
                rlen = add_result(resp_tlvs, rlen, 1, 0x002D); /* invalid-argument */
            }
            fflush(stdout);

            uint8_t frame[2048];
            int fl = build_response(frame, service, resp_cid, txn, msg_id,
                                    resp_tlvs, rlen);
            ssize_t off = 0;
            while (off < fl) {
                ssize_t w = write(master, frame + off, fl - off);
                if (w < 0)
                    break;
                off += w;
            }
            memmove(buf, buf + flen, buflen - flen);
            buflen -= flen;
        }
    }
    return 0;
}
