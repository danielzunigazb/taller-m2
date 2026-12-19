#define _GNU_SOURCE
#include "xtool.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define HEARTBEAT_MS 3000
#define PING_TID 65500
#define PONG_TID 65510
#define MAX_MSG (64u << 20)

struct xt {
    int fd;
    SSL_CTX *ctx;
    SSL *ssl;
    char ip[64];
    int port;
    char conn_id[40];
    xt *file;              // canal file_stream (lazy), mismo conn_id
    xt *media;             // canal media_stream (lazy), mismo conn_id
    int next_channel;
    long long last_file_ping_ms;
    char token[80];
    char session[160];   // sessionToken del parity: por WiFi cada petición debe llevarlo (por USB llega vacío)
    char auth_state[48];
    int need_button;
    int ev_vib;
    char ev_json[320];      // carga del último aviso de medición/vibración
    int ev_move, ev_home, ev_measure;   // eventos de fin recibidos (movimiento, origen, medición)
    signed char fin[256];   // confirmaciones /v1/filetransfer/finish por canal: 0 ninguna, 1 ok, 2 error
    uint32_t next_tid;
    long long last_send_ms;
    xt_event_cb cb;
    void *cb_user;
};

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void seterr(char *err, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void seterr(char *err, const char *fmt, ...) {
    if (!err) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, XT_ERRLEN, fmt, ap);
    va_end(ap);
}

// ============================ trama xTool ============================
uint16_t xt_crc16(const uint8_t *p, size_t n) {
    uint16_t c = 0;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1);
    }
    return c;
}

size_t xt_frame_encode(uint8_t *out, const uint8_t *pl, size_t len, int type, int with_crc) {
    out[0] = 0xBA; out[1] = 0xBE;
    out[2] = (uint8_t)(len >> 16); out[3] = (uint8_t)(len >> 8); out[4] = (uint8_t)len;
    out[5] = (uint8_t)((type & 0x7F) | (with_crc ? 0 : 0x80));
    uint16_t c = with_crc ? xt_crc16(pl, len) : 0;
    out[6] = (uint8_t)(c >> 8); out[7] = (uint8_t)c;
    uint16_t h = xt_crc16(out, 8);
    out[8] = (uint8_t)(h >> 8); out[9] = (uint8_t)h;
    if (len) memcpy(out + 10, pl, len);
    return 10 + len;
}

int xt_frame_decode(const uint8_t *in, size_t n, int *type, size_t *len, size_t *off) {
    if (n < 10) return -4;
    if (in[0] != 0xBA || in[1] != 0xBE) return -1;
    if (xt_crc16(in, 8) != (uint16_t)((in[8] << 8) | in[9])) return -2;
    size_t l = ((size_t)in[2] << 16) | ((size_t)in[3] << 8) | in[4];
    if (n < 10 + l) return -4;
    if (!(in[5] & 0x80)) {
        if (xt_crc16(in + 10, l) != (uint16_t)((in[6] << 8) | in[7])) return -3;
    }
    if (type) *type = in[5] & 0x7F;
    if (len) *len = l;
    if (off) *off = 10;
    return 0;
}

// ============================ TLS / WebSocket ============================
static int tls_write_all(xt *x, const void *b, size_t n) {
    const uint8_t *p = b;
    while (n) {
        int w = SSL_write(x->ssl, p, (int)n);
        if (w <= 0) return -1;
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static int tls_read_exact(xt *x, void *b, size_t n) {
    uint8_t *p = b;
    while (n) {
        int r = SSL_read(x->ssl, p, (int)n);
        if (r <= 0) return -1;
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static int ws_send(xt *x, int opcode, const uint8_t *pl, size_t len) {
    uint8_t hdr[14];
    size_t h = 0;
    hdr[h++] = (uint8_t)(0x80 | opcode);
    if (len < 126) hdr[h++] = (uint8_t)(0x80 | len);
    else if (len < 65536) { hdr[h++] = 0x80 | 126; hdr[h++] = (uint8_t)(len >> 8); hdr[h++] = (uint8_t)len; }
    else { hdr[h++] = 0x80 | 127; for (int i = 7; i >= 0; i--) hdr[h++] = (uint8_t)((uint64_t)len >> (8 * i)); }
    uint8_t mask[4];
    RAND_bytes(mask, 4);
    memcpy(hdr + h, mask, 4);
    h += 4;
    uint8_t *m = malloc(len ? len : 1);
    if (!m) return -1;
    for (size_t i = 0; i < len; i++) m[i] = pl[i] ^ mask[i & 3];
    int r = tls_write_all(x, hdr, h) || tls_write_all(x, m, len);
    free(m);
    x->last_send_ms = now_ms();
    return r ? -1 : 0;
}

// Lee un mensaje WS completo. 1 = datos, 0 = timeout sin datos, <0 = error/cierre.
static int ws_recv(xt *x, int timeout_ms, uint8_t **out, size_t *outlen) {
    uint8_t *msg = NULL;
    size_t mlen = 0;
    for (;;) {
        if (!SSL_pending(x->ssl)) {
            struct pollfd p = {.fd = x->fd, .events = POLLIN};
            int pr = poll(&p, 1, mlen ? 5000 : timeout_ms);
            if (pr == 0) { free(msg); return mlen ? -1 : 0; }
            if (pr < 0) { free(msg); return -1; }
        }
        uint8_t h[2];
        if (tls_read_exact(x, h, 2)) { free(msg); return -1; }
        int fin = h[0] & 0x80, op = h[0] & 0x0F;
        uint64_t len = h[1] & 0x7F;
        if (len == 126) { uint8_t e[2]; if (tls_read_exact(x, e, 2)) { free(msg); return -1; } len = (uint64_t)((e[0] << 8) | e[1]); }
        else if (len == 127) { uint8_t e[8]; if (tls_read_exact(x, e, 8)) { free(msg); return -1; } len = 0; for (int i = 0; i < 8; i++) len = (len << 8) | e[i]; }
        if (len > MAX_MSG || mlen + len > MAX_MSG) { free(msg); return -1; }
        uint8_t *pl = malloc(len ? (size_t)len : 1);
        if (!pl) { free(msg); return -1; }
        if (tls_read_exact(x, pl, (size_t)len)) { free(pl); free(msg); return -1; }
        if (op == 0x9) { ws_send(x, 0xA, pl, (size_t)len); free(pl); continue; }
        if (op == 0xA) { free(pl); continue; }
        if (op == 0x8) { free(pl); free(msg); return -1; }
        uint8_t *nm = realloc(msg, mlen + (size_t)len + 1);
        if (!nm) { free(pl); free(msg); return -1; }
        msg = nm;
        memcpy(msg + mlen, pl, (size_t)len);
        mlen += (size_t)len;
        free(pl);
        if (fin) { *out = msg; *outlen = mlen; return 1; }
    }
}

static void uuid4(char *o) {
    uint8_t b[16];
    RAND_bytes(b, 16);
    b[6] = (b[6] & 0x0F) | 0x40;
    b[8] = (b[8] & 0x3F) | 0x80;
    snprintf(o, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

static xt *open_ws(const char *ip, int port, const char *function, const char *conn_id, char *err) {
    xt *x = calloc(1, sizeof *x);
    if (!x) { seterr(err, "sin memoria"); return NULL; }
    x->fd = -1;
    x->next_tid = 1000;
    snprintf(x->ip, sizeof x->ip, "%s", ip);
    x->port = port ? port : XT_DEFAULT_PORT;
    x->next_channel = 1;

    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)(port ? port : XT_DEFAULT_PORT))};
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1) { seterr(err, "IP inválida: %s", ip); goto fail; }
    x->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (x->fd < 0) { seterr(err, "socket: %s", strerror(errno)); goto fail; }
    struct timeval tv = {.tv_sec = 5};
    setsockopt(x->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(x->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    int one = 1;
    setsockopt(x->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    if (connect(x->fd, (struct sockaddr *)&a, sizeof a) < 0) { seterr(err, "connect %s: %s", ip, strerror(errno)); goto fail; }

    x->ctx = SSL_CTX_new(TLS_client_method());
    if (!x->ctx) { seterr(err, "SSL_CTX_new falló"); goto fail; }
    // La CA de xTool es privada. TODO(seguridad): fijar "xTool Trust Root" en vez de no verificar.
    SSL_CTX_set_verify(x->ctx, SSL_VERIFY_NONE, NULL);
    x->ssl = SSL_new(x->ctx);
    if (!x->ssl) { seterr(err, "SSL_new falló"); goto fail; }
    SSL_set_fd(x->ssl, x->fd);
    if (SSL_connect(x->ssl) != 1) { seterr(err, "handshake TLS falló"); goto fail; }

    char id[40];
    if (conn_id && *conn_id) snprintf(id, sizeof id, "%s", conn_id); else uuid4(id);
    snprintf(x->conn_id, sizeof x->conn_id, "%s", id);
    uint8_t kraw[16];
    RAND_bytes(kraw, 16);
    char key[40] = {0};
    EVP_EncodeBlock((unsigned char *)key, kraw, 16);
    char req[512];
    int rl = snprintf(req, sizeof req,
        "GET /websocket?id=%s&function=%s HTTP/1.1\r\nHost: %s:%d\r\n"
        "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n",
        id, function ? function : "instruction", ip, port ? port : XT_DEFAULT_PORT, key);
    if (tls_write_all(x, req, (size_t)rl)) { seterr(err, "fallo enviando upgrade"); goto fail; }
    char resp[2048];
    size_t rn = 0;
    while (rn < sizeof resp - 1) {
        if (SSL_read(x->ssl, resp + rn, 1) <= 0) break;
        rn++;
        if (rn >= 4 && !memcmp(resp + rn - 4, "\r\n\r\n", 4)) break;
    }
    resp[rn] = 0;
    if (!strstr(resp, " 101")) { seterr(err, "la máquina no aceptó WebSocket"); goto fail; }
    x->last_send_ms = now_ms();
    return x;
fail:
    xt_close(x);
    return NULL;
}

xt *xt_open(const char *ip, int port, const char *function, char *err) {
    return open_ws(ip, port, function, NULL, err);
}

void xt_close(xt *x) {
    if (!x) return;
    if (x->file) xt_close(x->file);
    if (x->media) xt_close(x->media);
    if (x->ssl) {
        ws_send(x, 0x8, (const uint8_t *)"\x03\xe8", 2);
        SSL_shutdown(x->ssl);
        SSL_free(x->ssl);
    }
    if (x->ctx) SSL_CTX_free(x->ctx);
    if (x->fd >= 0) close(x->fd);
    free(x);
}

void xt_set_event_cb(xt *x, xt_event_cb cb, void *user) { x->cb = cb; x->cb_user = user; }
const char *xt_auth_state(const xt *x) { return x->auth_state; }
const char *xt_token(const xt *x) { return x->token; }

// ============================ capa de mensajes ============================
int xt_send_frame(xt *x, int type, const uint8_t *pl, size_t len, int with_crc) {
    uint8_t *buf = malloc(len + 10);
    if (!buf) return -1;
    size_t n = xt_frame_encode(buf, pl, len, type, with_crc);
    int r = ws_send(x, 0x2, buf, n);
    free(buf);
    return r;
}

int xt_recv_frame(xt *x, int timeout_ms, int *type, uint8_t **payload, size_t *len) {
    uint8_t *m = NULL;
    size_t ml = 0;
    int r = ws_recv(x, timeout_ms, &m, &ml);
    if (r <= 0) return r;
    int t;
    size_t l, off;
    int d = xt_frame_decode(m, ml, &t, &l, &off);
    if (d) { free(m); return -2; }
    uint8_t *p = malloc(l + 1);
    if (!p) { free(m); return -1; }
    memcpy(p, m + off, l);
    p[l] = 0;
    free(m);
    *type = t; *payload = p; *len = l;
    return 1;
}

static int send_json(xt *x, const cJSON *obj) {
    char *s = cJSON_PrintUnformatted(obj);
    if (!s) return -1;
    int r = xt_send_frame(x, XT_T_JSON, (const uint8_t *)s, strlen(s), 1);
    free(s);
    return r;
}

static void heartbeat(xt *x) {
    if (now_ms() - x->last_send_ms < HEARTBEAT_MS) return;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "request");
    cJSON_AddStringToObject(o, "method", "GET");
    cJSON_AddStringToObject(o, "url", "/v1/user/ping");
    cJSON_AddNumberToObject(o, "transactionId", PING_TID);
    cJSON_AddItemToObject(o, "data", cJSON_CreateObject());
    cJSON_AddItemToObject(o, "params", cJSON_CreateObject());
    send_json(x, o);
    cJSON_Delete(o);
}

// Procesa un mensaje JSON entrante. Si es la respuesta a `want_tid`, la devuelve en *resp y retorna 1.
static int dispatch(xt *x, cJSON *msg, uint32_t want_tid, cJSON **resp) {
    if (getenv("XT_DEBUG_EV")) { char *dbg = cJSON_PrintUnformatted(msg); fprintf(stderr, "[msg] %.300s\n", dbg ? dbg : ""); free(dbg); }
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(msg, "type");
    const cJSON *tid = cJSON_GetObjectItemCaseSensitive(msg, "transactionId");
    if (cJSON_IsString(type) && !strcmp(type->valuestring, "response")) {
        if (want_tid && cJSON_IsNumber(tid) && (uint32_t)tid->valuedouble == want_tid) { *resp = msg; return 1; }
    } else {
        const cJSON *url = cJSON_GetObjectItemCaseSensitive(msg, "url");
        {   // los avisos de la máquina llegan como REPORT con la ruta como clave dentro de data
            const cJSON *dd = cJSON_GetObjectItemCaseSensitive(msg, "data");
            if (cJSON_IsArray(dd)) {
                const cJSON *it;
                cJSON_ArrayForEach(it, dd) {
                    const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
                    if (!cJSON_IsString(nm)) continue;
                    if (!strcmp(nm->valuestring, "/v1/project/device/move/finish")) x->ev_move = 1;
                    else if (!strcmp(nm->valuestring, "/v1/project/device/go-home/result")) x->ev_home = 1;
                    else if (!strcmp(nm->valuestring, "/v1/project/device/measure")) { x->ev_measure = 1; char *j = cJSON_PrintUnformatted(it); if (j) { snprintf(x->ev_json, sizeof x->ev_json, "%s", j); free(j); } }
                    else if (!strcmp(nm->valuestring, "/v1/project/vibration/result")) { x->ev_vib = 1; char *j = cJSON_PrintUnformatted(it); if (j) { snprintf(x->ev_json, sizeof x->ev_json, "%s", j); free(j); } }
                }
            }
            if (cJSON_IsObject(dd)) {
                if (cJSON_GetObjectItemCaseSensitive(dd, "/v1/project/device/move/finish")) x->ev_move = 1;
                if (cJSON_GetObjectItemCaseSensitive(dd, "/v1/project/device/go-home/result")) x->ev_home = 1;
                const cJSON *me = cJSON_GetObjectItemCaseSensitive(dd, "/v1/project/device/measure");
                if (me) { x->ev_measure = 1; char *j = cJSON_PrintUnformatted(me); if (j) { snprintf(x->ev_json, sizeof x->ev_json, "%s", j); free(j); } }
                const cJSON *vi = cJSON_GetObjectItemCaseSensitive(dd, "/v1/project/vibration/result");
                if (vi) { x->ev_vib = 1; char *j = cJSON_PrintUnformatted(vi); if (j) { snprintf(x->ev_json, sizeof x->ev_json, "%s", j); free(j); } }
            }
        }
        if (cJSON_IsString(url)) {
            if (!strcmp(url->valuestring, "/v1/project/device/move/finish")) x->ev_move = 1;
            else if (!strcmp(url->valuestring, "/v1/project/device/go-home/result")) x->ev_home = 1;
            else if (!strcmp(url->valuestring, "/v1/project/device/measure")) { x->ev_measure = 1; char *j = cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(msg, "data")); if (j) { snprintf(x->ev_json, sizeof x->ev_json, "%s", j); free(j); } }
            else if (!strcmp(url->valuestring, "/v1/project/vibration/result")) { x->ev_vib = 1; char *j = cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(msg, "data")); if (j) { snprintf(x->ev_json, sizeof x->ev_json, "%s", j); free(j); } }
        }
        if (cJSON_IsString(url) && !strcmp(url->valuestring, "/v1/filetransfer/finish")) {
            const cJSON *dd = cJSON_GetObjectItemCaseSensitive(msg, "data");
            const cJSON *ch = cJSON_GetObjectItemCaseSensitive(dd, "channel");
            const cJSON *cd = cJSON_GetObjectItemCaseSensitive(dd, "code");
            if (cJSON_IsNumber(ch) && ch->valuedouble >= 0 && ch->valuedouble < 256)
                x->fin[(int)ch->valuedouble] = (cJSON_IsNumber(cd) && (int)cd->valuedouble == 0) ? 1 : 2;
        }
        if (x->cb) x->cb(msg, x->cb_user);
    }
    cJSON_Delete(msg);
    return 0;
}

int xt_pump(xt *x, int ms) {
    long long end = now_ms() + ms;
    while (now_ms() < end) {
        heartbeat(x);
        long long left = end - now_ms();
        int t; uint8_t *p; size_t l;
        int r = xt_recv_frame(x, left > 500 ? 500 : (int)left, &t, &p, &l);
        if (r < 0) return -1;
        if (r == 0) continue;
        if (t == XT_T_JSON) {
            cJSON *m = cJSON_ParseWithLength((const char *)p, l);
            if (m) { cJSON *dummy = NULL; if (dispatch(x, m, 0, &dummy)) cJSON_Delete(dummy); }
        }
        free(p);
    }
    return 0;
}

int xt_request(xt *x, const char *method, const char *url, const cJSON *params, const cJSON *data,
               int timeout_ms, cJSON **resp, char *err) {
    uint32_t tid = x->next_tid++;
    if (x->next_tid == PING_TID) x->next_tid = PONG_TID + 1;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "type", "request");
    cJSON_AddStringToObject(o, "method", method);
    cJSON_AddStringToObject(o, "url", url);
    cJSON_AddItemToObject(o, "params", params ? cJSON_Duplicate(params, 1) : cJSON_CreateObject());
    cJSON_AddItemToObject(o, "data", data ? cJSON_Duplicate(data, 1) : cJSON_CreateObject());
    cJSON_AddNumberToObject(o, "timestamp", (double)time(NULL) * 1000.0);
    cJSON_AddNumberToObject(o, "transactionId", tid);
    if (x->session[0]) cJSON_AddStringToObject(o, "sessionToken", x->session);
    int sr = send_json(x, o);
    cJSON_Delete(o);
    if (sr) { seterr(err, "fallo enviando %s", url); return -1; }

    long long end = now_ms() + timeout_ms;
    while (now_ms() < end) {
        heartbeat(x);
        long long left = end - now_ms();
        int t; uint8_t *p; size_t l;
        int r = xt_recv_frame(x, left > 500 ? 500 : (int)left, &t, &p, &l);
        if (r < 0) { seterr(err, "conexión perdida esperando %s", url); return -1; }
        if (r == 0) continue;
        if (t != XT_T_JSON) { free(p); continue; }
        cJSON *m = cJSON_ParseWithLength((const char *)p, l);
        free(p);
        if (!m) continue;
        cJSON *got = NULL;
        if (dispatch(x, m, tid, &got)) {
            const cJSON *code = cJSON_GetObjectItemCaseSensitive(got, "code");
            int c = cJSON_IsNumber(code) ? (int)code->valuedouble : 0;
            if (c) {
                const cJSON *msg = cJSON_GetObjectItemCaseSensitive(got, "message");
                seterr(err, "%s -> code %d%s%s", url, c, cJSON_IsString(msg) ? ": " : "", cJSON_IsString(msg) ? msg->valuestring : "");
            }
            if (resp) *resp = got; else cJSON_Delete(got);
            return c;
        }
    }
    seterr(err, "timeout (%d ms) esperando %s", timeout_ms, url);
    return -2;
}

static void take_auth(xt *x, const cJSON *resp) {
    const cJSON *dat = cJSON_GetObjectItemCaseSensitive(resp, "data");
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(dat, "authState");
    const cJSON *tk = cJSON_GetObjectItemCaseSensitive(dat, "token");
    snprintf(x->auth_state, sizeof x->auth_state, "%s", cJSON_IsString(st) ? st->valuestring : "");
    const cJSON *session = cJSON_GetObjectItemCaseSensitive(dat, "sessionToken");
    if (cJSON_IsString(tk)) snprintf(x->token, sizeof x->token, "%s", tk->valuestring);
    snprintf(x->session, sizeof x->session, "%s", cJSON_IsString(session) ? session->valuestring : "");
}

int xt_login_needed_button(const xt *x) { return x->need_button; }

int xt_login_ex(xt *x, const char *token, int timeout_ms, int button_timeout_ms,
                xt_login_cb cb, void *user, char *err) {
    x->need_button = 0;
    x->session[0] = 0;
    const char *tz = getenv("TZ");
    if (!tz || !*tz) tz = "UTC";
    cJSON *d = cJSON_CreateObject();
    cJSON_AddStringToObject(d, "userID", "mk-guest");
    cJSON_AddStringToObject(d, "userKey", "bWFrZWJsb2NrLXh0b29s");
    cJSON_AddStringToObject(d, "timezone", tz);
    cJSON_AddStringToObject(d, "token", token ? token : "");
    cJSON_AddBoolToObject(d, "manualConnect", 1);
    cJSON *resp = NULL;
    int r = xt_request(x, "GET", "/v1/user/parity", NULL, d, timeout_ms, &resp, err);
    cJSON_Delete(d);

    if (r == 406 && button_timeout_ms > 0) {
        // La máquina pide confirmación física. Replica el flujo de la app original:
        // avisar y consultar /v1/user/auth-status cada segundo.
        cJSON_Delete(resp);
        resp = NULL;
        x->need_button = 1;
        if (cb) cb(XT_LOGIN_NEED_BUTTON, user);
        long long end = now_ms() + button_timeout_ms;
        r = 406;
        while (now_ms() < end) {
            // /v1/user/auth-status es una espera larga: la máquina contesta cuando se pulsa el botón
            // (la app original usa 20 s por consulta). Si vence sin respuesta, se repite mientras quede plazo.
            long long left = end - now_ms();
            int to = left > 20000 ? 20000 : (int)left;
            cJSON *ar = NULL;
            char e2[XT_ERRLEN] = "";
            int rr = xt_request(x, "GET", "/v1/user/auth-status", NULL, NULL, to, &ar, e2);
            if (rr == 0) { resp = ar; r = 0; x->need_button = 0; break; }
            cJSON_Delete(ar);
            if (rr == -2) continue;                                   // sin respuesta aún: seguir esperando
            if (rr < 0) { seterr(err, "%s", e2); r = rr; break; }     // conexión perdida
            if (rr == 406) { if (xt_pump(x, 1000) < 0) { seterr(err, "conexión perdida esperando el botón"); r = -1; break; } continue; }
            if (rr == 410) seterr(err, "no se pulsó el botón de la máquina a tiempo");
            else seterr(err, "autorización rechazada (código %d)", rr);
            r = rr;
            break;
        }
        if (r == 406) seterr(err, "no se pulsó el botón de la máquina a tiempo");
    }
    if (r == 0 && resp) {
        take_auth(x, resp);
        if (strcmp(x->auth_state, "TOKEN_AUTHORIZED") != 0 && !x->token[0]) {
            seterr(err, "emparejamiento no autorizado: authState=%s", x->auth_state);
            r = 1;
        }
    }
    cJSON_Delete(resp);
    return r;
}

int xt_login(xt *x, const char *token, int timeout_ms, char *err) {
    return xt_login_ex(x, token, timeout_ms, 0, NULL, NULL, err);
}

// ============================ transferencia de ficheros ============================
#define FILE_REQUEST 1
#define FILE_DATA 129
#define FILE_WINDOW (5u * 1024 * 1024)
#define FILE_PACKET (1024u * 1024)
#define FILE_PING_MS 5000

// Vacía lo pendiente del canal principal (eventos + heartbeat) sin bloquear.
static void drain_main(xt *x) {
    heartbeat(x);
    for (int guard = 0; guard < 64; guard++) {
        int t; uint8_t *p; size_t l;
        int r = xt_recv_frame(x, 0, &t, &p, &l);
        if (r <= 0) return;
        if (getenv("XT_DEBUG")) fprintf(stderr, "[main ch] type=%d len=%zu  %.*s\n", t, l, (int)(l > 160 ? 160 : l), t == XT_T_JSON ? (const char *)p : "");
        if (t == XT_T_JSON) {
            cJSON *m = cJSON_ParseWithLength((const char *)p, l);
            if (m) { cJSON *d = NULL; if (dispatch(x, m, 0, &d)) cJSON_Delete(d); }
        }
        free(p);
    }
}

static xt *open_file_channel(xt *x, char *err) {
    if (!x->file) x->file = open_ws(x->ip, x->port, "file_stream", x->conn_id, err);
    return x->file;
}

static int md5_hex_matches(const uint8_t *d, size_t n, const char *hex) {
    uint8_t h[EVP_MAX_MD_SIZE];
    unsigned hl = 0;
    if (!EVP_Digest(d, n, h, &hl, EVP_md5(), NULL) || hl != 16) return 0;
    char got[33];
    for (unsigned i = 0; i < 16; i++) snprintf(got + 2 * i, 3, "%02x", h[i]);
    return hex && strcasecmp(got, hex) == 0;
}

static void put_be(uint8_t *o, uint64_t v, int n) {
    for (int i = 0; i < n; i++) o[i] = (uint8_t)(v >> (8 * (n - 1 - i)));
}

static int send_file_request(xt *f, int channel, uint64_t off, uint32_t window) {
    uint8_t pk[10] = {FILE_REQUEST, (uint8_t)channel};
    put_be(pk + 2, off, 5);
    put_be(pk + 7, window, 3);
    return xt_send_frame(f, XT_T_FILE, pk, sizeof pk, 1);
}

int xt_download(xt *x, int filetype, const char *filename, uint8_t **out, size_t *outlen,
                xt_progress_cb prog, void *user, char *err) {
    xt *f = open_file_channel(x, err);
    if (!f) return -1;
    int channel = x->next_channel;
    x->next_channel = x->next_channel >= 255 ? 1 : x->next_channel + 1;

    cJSON *d = cJSON_CreateObject();
    cJSON_AddNumberToObject(d, "filetype", filetype);
    cJSON_AddStringToObject(d, "filename", filename);
    cJSON_AddNumberToObject(d, "digesttype", 1);   // MD5
    cJSON_AddNumberToObject(d, "channel", channel);
    cJSON_AddNumberToObject(d, "packetsize", FILE_PACKET);
    cJSON *resp = NULL;
    int r = xt_request(x, "PUT", "/v1/filetransfer/download", NULL, d, 15000, &resp, err);
    cJSON_Delete(d);
    if (r) { cJSON_Delete(resp); return r < 0 ? r : -3; }
    const cJSON *rd = cJSON_GetObjectItemCaseSensitive(resp, "data");
    const cJSON *fs = cJSON_GetObjectItemCaseSensitive(rd, "filesize");
    const cJSON *dg = cJSON_GetObjectItemCaseSensitive(rd, "digestdata");
    if (!cJSON_IsNumber(fs) || fs->valuedouble < 0 || fs->valuedouble > (double)MAX_MSG * 4) {
        seterr(err, "respuesta de descarga sin filesize válido");
        cJSON_Delete(resp);
        return -3;
    }
    size_t size = (size_t)fs->valuedouble;
    char digest[80] = "";
    if (cJSON_IsString(dg)) snprintf(digest, sizeof digest, "%s", dg->valuestring);
    cJSON_Delete(resp);

    uint8_t *buf = calloc(size ? size : 1, 1);
    if (!buf) { seterr(err, "sin memoria para %zu bytes", size); return -1; }
    size_t got = 0, win_req = 0, win_got = 0;
    int status = 0;
    long long deadline = now_ms() + 30000;
    if (size) {
        win_req = size < FILE_WINDOW ? size : FILE_WINDOW;
        if (send_file_request(f, channel, 0, (uint32_t)win_req)) { seterr(err, "fallo pidiendo datos"); free(buf); return -1; }
    }
    while (got < size) {
        if (now_ms() > deadline) { seterr(err, "timeout de descarga (%zu/%zu bytes)", got, size); status = -2; break; }
        drain_main(x);
        if (now_ms() - f->last_file_ping_ms > FILE_PING_MS) {
            uint8_t ping = 0x02;
            xt_send_frame(f, XT_T_FILE, &ping, 1, 1);
            f->last_file_ping_ms = now_ms();
        }
        int t; uint8_t *p; size_t l;
        int rr = xt_recv_frame(f, 200, &t, &p, &l);
        if (rr < 0) { seterr(err, "canal de ficheros cerrado (%zu/%zu bytes)", got, size); status = -1; break; }
        if (rr == 0) continue;
        if (t == XT_T_FILE && l >= 7 && p[0] == FILE_DATA && p[1] == channel) {
            uint64_t off = 0;
            for (int i = 0; i < 5; i++) off = (off << 8) | p[2 + i];
            size_t n = l - 7;
            if (off + n > size) { seterr(err, "paquete fuera de rango (off=%llu n=%zu)", (unsigned long long)off, n); free(p); status = -3; break; }
            memcpy(buf + off, p + 7, n);
            got += n;
            win_got += n;
            deadline = now_ms() + 30000;
            if (prog) prog(got, size, user);
            if (win_got >= win_req && got < size) {
                size_t rem = size - got;
                win_req = rem < FILE_WINDOW ? rem : FILE_WINDOW;
                win_got = 0;
                if (send_file_request(f, channel, got, (uint32_t)win_req)) { seterr(err, "fallo pidiendo ventana"); free(p); status = -1; break; }
            }
        }
        free(p);
    }
    if (status == 0 && digest[0] && !md5_hex_matches(buf, size, digest)) {
        seterr(err, "MD5 no coincide (esperado %s)", digest);
        status = -4;
    }
    cJSON *fin = cJSON_CreateObject();
    cJSON_AddNumberToObject(fin, "code", status == 0 ? 0 : -1);
    cJSON_AddStringToObject(fin, "message", status == 0 ? "ok" : "error");
    cJSON_AddNumberToObject(fin, "channel", channel);
    char ferr[XT_ERRLEN];
    cJSON *fr = NULL;
    xt_request(x, "PUT", "/v1/filetransfer/finish", NULL, fin, 8000, &fr, ferr);
    cJSON_Delete(fin);
    cJSON_Delete(fr);
    if (status) { free(buf); return status; }
    *out = buf;
    *outlen = size;
    return 0;
}

static void md5_hex(const uint8_t *d, size_t n, char out[33]) {
    uint8_t h[EVP_MAX_MD_SIZE];
    unsigned hl = 0;
    EVP_Digest(d, n, h, &hl, EVP_md5(), NULL);
    for (unsigned i = 0; i < 16; i++) snprintf(out + 2 * i, 3, "%02x", h[i]);
}

// Sube un fichero a la máquina (espejo de la descarga): PUT /v1/filetransfer/upload, la máquina pide
// ventanas (FILE_REQUEST) y se responde con FILE_DATA; al terminar envía un JSON con code 0.
int xt_upload(xt *x, int filetype, const char *filename, const uint8_t *data, size_t len,
              xt_progress_cb prog, void *user, char *err) {
    xt *f = open_file_channel(x, err);
    if (!f) return -1;
    int channel = x->next_channel;
    x->next_channel = x->next_channel >= 255 ? 1 : x->next_channel + 1;

    x->fin[channel] = 0;
    char digest[33];
    md5_hex(data, len, digest);
    cJSON *d = cJSON_CreateObject();
    cJSON_AddNumberToObject(d, "filetype", filetype);
    cJSON_AddStringToObject(d, "filename", filename);
    cJSON_AddNumberToObject(d, "filesize", (double)len);
    cJSON_AddNumberToObject(d, "digesttype", 1);
    cJSON_AddStringToObject(d, "digestdata", digest);
    cJSON_AddNumberToObject(d, "channel", channel);
    cJSON_AddNumberToObject(d, "packetsize", FILE_PACKET);
    cJSON *resp = NULL;
    int r = xt_request(x, "PUT", "/v1/filetransfer/upload", NULL, d, 15000, &resp, err);
    cJSON_Delete(d);
    if (r) { cJSON_Delete(resp); return r < 0 ? r : -3; }
    const cJSON *ps = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(resp, "data"), "packetsize");
    size_t packet = FILE_PACKET;
    if (cJSON_IsNumber(ps) && ps->valuedouble >= 64 && (size_t)ps->valuedouble < packet) packet = (size_t)ps->valuedouble;
    cJSON_Delete(resp);

    size_t sent_max = 0;
    int status = 1;   // 1 = en curso, 0 = confirmado, <0 = error
    long long deadline = now_ms() + 30000;
    while (status == 1) {
        if (now_ms() > deadline) { seterr(err, "timeout subiendo %s", filename); status = -2; break; }
        drain_main(x);
        if (x->fin[channel]) {
            if (x->fin[channel] == 1) status = 0;
            else { seterr(err, "la máquina rechazó el fichero"); status = -4; }
            x->fin[channel] = 0;
            break;
        }
        if (now_ms() - f->last_file_ping_ms > FILE_PING_MS) {
            uint8_t ping = 0x02;
            xt_send_frame(f, XT_T_FILE, &ping, 1, 1);
            f->last_file_ping_ms = now_ms();
        }
        int t; uint8_t *p; size_t l;
        int rr = xt_recv_frame(f, 200, &t, &p, &l);
        if (rr < 0) { seterr(err, "canal de ficheros cerrado subiendo %s", filename); status = -1; break; }
        if (rr == 0) continue;
        if (getenv("XT_DEBUG")) {
            fprintf(stderr, "[file ch] type=%d len=%zu:", t, l);
            for (size_t k = 0; k < l && k < 24; k++) fprintf(stderr, " %02x", p[k]);
            if (t == XT_T_JSON) fprintf(stderr, "  %.*s", (int)(l > 200 ? 200 : l), p);
            fprintf(stderr, "\n");
        }
        if (t == XT_T_FILE && l >= 10 && p[0] == FILE_REQUEST && p[1] == channel) {
            uint64_t off = 0, win = 0;
            for (int i = 0; i < 5; i++) off = (off << 8) | p[2 + i];
            for (int i = 0; i < 3; i++) win = (win << 8) | p[7 + i];
            if (off >= len) { seterr(err, "la máquina pidió offset fuera de rango (%llu)", (unsigned long long)off); status = -3; free(p); break; }
            size_t end = off + win;
            if (end > len) end = len;
            for (size_t pos = off; pos < end; ) {
                size_t n = end - pos < packet ? end - pos : packet;
                uint8_t *pk = malloc(7 + n);
                if (!pk) { status = -1; break; }
                pk[0] = FILE_DATA; pk[1] = (uint8_t)channel;
                put_be(pk + 2, pos, 5);
                memcpy(pk + 7, data + pos, n);
                int sr = xt_send_frame(f, XT_T_FILE, pk, 7 + n, 1);
                free(pk);
                if (sr) { seterr(err, "fallo enviando datos"); status = -1; break; }
                pos += n;
                if (pos > sent_max) sent_max = pos;
                if (prog) prog(sent_max, len, user);
            }
            deadline = now_ms() + 30000;
        } else if (t == XT_T_JSON) {
            cJSON *m = cJSON_ParseWithLength((const char *)p, l);
            const cJSON *code = m ? cJSON_GetObjectItemCaseSensitive(m, "code") : NULL;
            if (cJSON_IsNumber(code)) {
                if ((int)code->valuedouble == 0) status = 0;
                else { seterr(err, "la máquina rechazó el fichero (código %d)", (int)code->valuedouble); status = -4; }
            }
            cJSON_Delete(m);
        }
        free(p);
    }
    return status;
}

// ============================ almacén de tokens ============================
// Tras la primera autorización la máquina entrega un token; guardarlo evita pedir el botón cada vez.
// Fichero: $XDG_CONFIG_HOME/xtool-studio/tokens (o ~/.config/...), modo 0600, líneas "ip token".
#include <sys/stat.h>

static int token_path(char *out, size_t n) {
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    if (xdg && *xdg) snprintf(out, n, "%s/xtool-studio", xdg);
    else if (home && *home) snprintf(out, n, "%s/.config/xtool-studio", home);
    else return -1;
    return 0;
}

int xt_token_load(const char *ip, char *out, size_t n) {
    char dir[300], path[320];
    if (token_path(dir, sizeof dir)) return 0;
    snprintf(path, sizeof path, "%s/tokens", dir);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[256];
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        char a[64], t[96];
        if (sscanf(line, "%63s %95s", a, t) == 2 && !strcmp(a, ip)) { snprintf(out, n, "%s", t); found = 1; }
    }
    fclose(f);
    return found;
}

int xt_token_save(const char *ip, const char *token) {
    char dir[300], path[320], tmp[330];
    if (token_path(dir, sizeof dir) || !token || !*token) return -1;
    char parent[300];
    snprintf(parent, sizeof parent, "%s", dir);
    char *slash = strrchr(parent, '/');
    if (slash) { *slash = 0; mkdir(parent, 0700); }
    mkdir(dir, 0700);
    snprintf(path, sizeof path, "%s/tokens", dir);
    snprintf(tmp, sizeof tmp, "%s/tokens.tmp", dir);
    FILE *out = fopen(tmp, "w");
    if (!out) return -1;
    fchmod(fileno(out), 0600);
    FILE *in = fopen(path, "r");
    char line[256];
    if (in) {
        while (fgets(line, sizeof line, in)) {
            char a[64], t[96];
            if (sscanf(line, "%63s %95s", a, t) == 2 && strcmp(a, ip) != 0) fputs(line, out);
        }
        fclose(in);
    }
    fprintf(out, "%s %s\n", ip, token);
    if (fclose(out) != 0) return -1;
    return rename(tmp, path);
}

// ============================ movimiento y periféricos ============================
static int *ev_flag(xt *x, const char *w) { return !strcmp(w, "move") ? &x->ev_move : !strcmp(w, "home") ? &x->ev_home : !strcmp(w, "vib") ? &x->ev_vib : &x->ev_measure; }

static int wait_event(xt *x, const char *w, int ms) {
    int *f = ev_flag(x, w);
    long long end = now_ms() + ms;
    while (!*f && now_ms() < end) { if (xt_pump(x, 200) < 0) return -1; }
    return *f ? 0 : -2;
}

int xt_goto(xt *x, double px, double py, double speed_mm_min, int wait_ms, char *err) {
    if (px < 0 || px > 432 || py < 0 || py > 339) { seterr(err, "destino fuera de la mesa (%.1f, %.1f)", px, py); return -3; }
    if (speed_mm_min < 600) speed_mm_min = 600;
    if (speed_mm_min > 12000) speed_mm_min = 12000;
    cJSON *d = cJSON_CreateObject(), *co = cJSON_CreateObject();
    cJSON_AddNumberToObject(co, "x", px); cJSON_AddNumberToObject(co, "y", py); cJSON_AddNumberToObject(co, "z", 0);
    cJSON_AddItemToObject(d, "coor", co);
    cJSON_AddNumberToObject(d, "speed", speed_mm_min);
    x->ev_move = 0;
    int r = xt_request(x, "POST", "/v1/project/control/absolute-move", NULL, d, 10000, NULL, err);
    cJSON_Delete(d);
    if (r) return r < 0 ? r : -3;
    if (wait_ms > 0) { int w = wait_event(x, "move", wait_ms); if (w) { seterr(err, "la máquina no avisó del fin del movimiento"); return w; } }
    return 0;
}

int xt_home(xt *x, const char *axis, int wait_ms, char *err) {
    if (strcmp(axis, "ALL") && strcmp(axis, "Z")) { seterr(err, "eje inválido"); return -3; }
    cJSON *pa = cJSON_CreateObject();
    cJSON_AddStringToObject(pa, "axis", axis);
    x->ev_home = 0;
    int r = xt_request(x, "POST", "/v1/project/control/home", pa, NULL, 10000, NULL, err);
    cJSON_Delete(pa);
    if (r) return r < 0 ? r : -3;
    if (wait_ms > 0) { int w = wait_event(x, "home", wait_ms); if (w) { seterr(err, "la máquina no avisó del fin del origen"); return w; } }
    return 0;
}

int xt_position(xt *x, double *px, double *py, double *pz, char *err) {
    cJSON *r = NULL;
    int rc = xt_request(x, "GET", "/v1/project/device/coordinate", NULL, NULL, 5000, &r, err);
    if (rc == 0) {
        const cJSON *d = cJSON_GetObjectItemCaseSensitive(r, "data");
        const cJSON *a = cJSON_GetObjectItemCaseSensitive(d, "x"), *b = cJSON_GetObjectItemCaseSensitive(d, "y"), *c2 = cJSON_GetObjectItemCaseSensitive(d, "z");
        *px = cJSON_IsNumber(a) ? a->valuedouble : 0; *py = cJSON_IsNumber(b) ? b->valuedouble : 0; *pz = cJSON_IsNumber(c2) ? c2->valuedouble : 0;
    }
    cJSON_Delete(r);
    return rc;
}

static int post_data(xt *x, const char *url, const char *key, cJSON *val, char *err) {
    cJSON *d = cJSON_CreateObject();
    cJSON_AddItemToObject(d, key, val);
    int r = xt_request(x, "POST", url, NULL, d, 8000, NULL, err);
    cJSON_Delete(d);
    return r;
}
int xt_air_pump(xt *x, int speed, char *err) { if (speed < 0 || speed > 100) { seterr(err, "velocidad 0-100"); return -3; } return post_data(x, "/v1/project/peripheral/airPump-control", "speed", cJSON_CreateNumber(speed), err); }
int xt_smoke_fan(xt *x, int speed, char *err) { if (speed < 0 || speed > 100) { seterr(err, "velocidad 0-100"); return -3; } return post_data(x, "/v1/project/peripheral/smokeFan-control", "speed", cJSON_CreateNumber(speed), err); }
int xt_head_fan(xt *x, int on, char *err) { return post_data(x, "/v1/project/laser-head/fan-control", "open", cJSON_CreateBool(on), err); }
int xt_set_config(xt *x, const char *key, const cJSON *val, char *err) {
    cJSON *d = cJSON_CreateObject();
    cJSON_AddItemToObject(d, key, cJSON_Duplicate(val, 1));
    int r = xt_request(x, "PUT", "/v1/platform/device/config", NULL, d, 8000, NULL, err);
    cJSON_Delete(d);
    return r;
}

// ============================ vídeo ============================
xt *xt_media_channel(xt *x, char *err) {
    if (!x->media) x->media = open_ws(x->ip, x->port, "media_stream", x->conn_id, err);
    return x->media;
}

int xt_media_recv(xt *x, int timeout_ms, uint8_t **payload, size_t *len, int *type) {
    xt *m = x->media;
    if (!m) return -1;
    drain_main(x);
    if (now_ms() - m->last_file_ping_ms > 5000) {
        uint8_t ping = 0x02;
        xt_send_frame(m, XT_T_MEDIA, &ping, 1, 1);
        m->last_file_ping_ms = now_ms();
    }
    return xt_recv_frame(m, timeout_ms, type, payload, len);
}

int xt_camera_live(xt *x, const char *name, int start, char *err) {
    cJSON *pa = cJSON_CreateObject();
    cJSON_AddStringToObject(pa, "name", name);
    cJSON_AddStringToObject(pa, "action", start ? "start" : "stop");
    int r = xt_request(x, "POST", "/v1/platform/camera/live", pa, NULL, 8000, NULL, err);
    cJSON_Delete(pa);
    return r;
}

// ============================ funciones de hardware adicionales ============================
static int post_plain(xt *x, const char *url, const cJSON *params, cJSON *data, int ms, char *err) {
    int r = xt_request(x, "POST", url, params, data, ms, NULL, err);
    cJSON_Delete(data);
    return r;
}
static int dev_action(xt *x, const char *action, char *err) {
    cJSON *pa = cJSON_CreateObject();
    cJSON_AddStringToObject(pa, "action", action);
    int r = xt_request(x, "POST", "/v1/project/device/control", pa, NULL, 8000, NULL, err);
    cJSON_Delete(pa);
    return r;
}
int xt_job_pause(xt *x, char *err) { return dev_action(x, "PAUSE", err); }
int xt_job_resume(xt *x, char *err) { return dev_action(x, "RESUME", err); }
int xt_job_cancel(xt *x, char *err) { return dev_action(x, "CANCEL", err); }

static int enable_flag(xt *x, const char *url, int on, char *err) {
    cJSON *d = cJSON_CreateObject();
    cJSON_AddBoolToObject(d, "enable", on ? 1 : 0);
    return post_plain(x, url, NULL, d, 8000, err);
}
int xt_weak_laser(xt *x, int on, char *err) { return enable_flag(x, "/v1/project/laser-head/weak-laser", on, err); }
int xt_calibration_mode(xt *x, int on, char *err) { return enable_flag(x, "/v1/project/calibration/control", on, err); }

// Medir la altura del material (mueve Z hasta tocar; sin láser). json = carga del aviso de fin.
int xt_measure_height(xt *x, int wait_ms, char *json, size_t jn, char *err) {
    int r = enable_flag(x, "/v1/project/measure/control", 1, err);
    if (r) return r < 0 ? r : -3;
    x->ev_measure = 0; x->ev_json[0] = 0;
    cJSON *d = cJSON_CreateObject(), *m = cJSON_CreateObject(), *f = cJSON_CreateObject();
    cJSON_AddStringToObject(m, "axis", "Z"); cJSON_AddNumberToObject(m, "retPos", 0); cJSON_AddNumberToObject(m, "retSpeed", 0);
    cJSON_AddStringToObject(f, "action", "NONE");
    cJSON_AddItemToObject(d, "measurement", m); cJSON_AddItemToObject(d, "finish", f);
    r = post_plain(x, "/v1/project/measure/execute", NULL, d, 10000, err);
    int w = 0;
    if (!r && wait_ms > 0) { w = wait_event(x, "measure", wait_ms); if (w) seterr(err, "la máquina no avisó del fin de la medición"); }
    if (json && jn) snprintf(json, jn, "%s", x->ev_json);
    char e2[XT_ERRLEN]; enable_flag(x, "/v1/project/measure/control", 0, e2);   // se sale siempre del modo medición
    return r ? (r < 0 ? r : -3) : w;
}

int xt_vibration_calibration(xt *x, int start, int wait_ms, char *json, size_t jn, char *err) {
    cJSON *d = cJSON_CreateObject();
    cJSON_AddStringToObject(d, "action", start ? "start" : "stop");
    cJSON_AddStringToObject(d, "type", "vertical");
    x->ev_vib = 0; x->ev_json[0] = 0;
    int r = post_plain(x, "/v1/project/calibration/vibration", NULL, d, 10000, err);
    if (r) return r < 0 ? r : -3;
    if (start && wait_ms > 0) { int w = wait_event(x, "vib", wait_ms); if (json && jn) snprintf(json, jn, "%s", x->ev_json); if (w) { seterr(err, "la máquina no avisó del fin de la calibración"); return w; } }
    return 0;
}

int xt_vibration_interruptible(xt *x, int wait_ms, int (*cancel)(void *), void *user,
                               char *json, size_t jn, char *err) {
    if (cancel && cancel(user)) return 1;
    int rc = xt_vibration_calibration(x, 1, 0, NULL, 0, err);
    if (rc) return rc;
    long long deadline = now_ms() + wait_ms;
    while (!x->ev_vib && now_ms() < deadline) {
        if (cancel && cancel(user)) {
            rc = xt_vibration_calibration(x, 0, 0, NULL, 0, err);
            return rc ? rc : 1;
        }
        if (xt_pump(x, 200) < 0) {
            seterr(err, "se perdió la conexión durante la calibración");
            return -1;
        }
    }
    if (!x->ev_vib) {
        char ignored[XT_ERRLEN];
        rc = xt_vibration_calibration(x, 0, 0, NULL, 0, ignored);
        seterr(err, rc ? "sin resultado y sin confirmación de parada" : "sin resultado; se pidió detener la calibración");
        return -2;
    }
    if (json && jn) snprintf(json, jn, "%s", x->ev_json);
    return 0;
}
int xt_gyro_calibration(xt *x, char *err) { return post_plain(x, "/v1/project/calibration/gyro", NULL, NULL, 30000, err); }

int xt_reset_clean_time(xt *x, int touch, char *err) {
    cJSON *d = cJSON_CreateObject();
    cJSON_AddBoolToObject(d, "setZero", 0);
    return post_plain(x, touch ? "/v1/project/laser-head/touch-cleaning" : "/v1/project/laser-head/cleaning", NULL, d, 8000, err);
}
int xt_set_name(xt *x, const char *name, char *err) {
    cJSON *d = cJSON_CreateObject();
    cJSON_AddStringToObject(d, "deviceName", name);
    int r = xt_request(x, "PUT", "/v1/platform/device/machine-info/name", NULL, d, 8000, NULL, err);
    cJSON_Delete(d);
    return r;
}
int xt_state_sync(xt *x, char *err) { return post_plain(x, "/v1/platform/device/state/sync", NULL, NULL, 8000, err); }

// Lee el tipo de cabezal instalado (p. ej. "LASER_BLUE_10W", "PRINT"). 0 = leído.
int xt_head_type(xt *x, char *type, size_t n, char *err) {
    cJSON *r = NULL;
    int rc = xt_request(x, "GET", "/v1/project/laser-head/info", NULL, NULL, 5000, &r, err);
    if (rc == 0) {
        const cJSON *d = cJSON_GetObjectItemCaseSensitive(r, "data");
        const cJSON *ty = cJSON_GetObjectItemCaseSensitive(d, "type");
        snprintf(type, n, "%s", cJSON_IsString(ty) ? ty->valuestring : "");
    }
    cJSON_Delete(r);
    return rc;
}

// Medición de distancia como la hace el original: ir al punto (láser/tinta apagados), medir en Z con retSpeed y volver.
// Devuelve la distancia en mm. 0 = ok.
int xt_measure_at_mode(xt *x, int calib_mode, double px, double py, double ret_speed, double *dist, int *code, char *err) {
    const char *ctl = calib_mode ? "/v1/project/calibration/control" : "/v1/project/measure/control";
    int r = xt_goto(x, px, py, 6000, 60000, err);
    if (r) return r < 0 ? r : -3;
    r = enable_flag(x, ctl, 1, err);
    if (r) return r < 0 ? r : -3;
    x->ev_measure = 0; x->ev_json[0] = 0;
    cJSON *d = cJSON_CreateObject(), *m = cJSON_CreateObject(), *f = cJSON_CreateObject();
    cJSON_AddStringToObject(m, "axis", "Z"); cJSON_AddNumberToObject(m, "retPos", 0); cJSON_AddNumberToObject(m, "retSpeed", ret_speed);
    cJSON_AddStringToObject(f, "action", "NONE");
    cJSON_AddItemToObject(d, "measurement", m); cJSON_AddItemToObject(d, "finish", f);
    r = post_plain(x, "/v1/project/measure/execute", NULL, d, 10000, err);
    int w = 0;
    if (!r) { w = wait_event(x, "measure", 60000); if (w) seterr(err, "la máquina no avisó del fin de la medición"); }
    double dv = 0; int cd = -1;
    const char *dp = strstr(x->ev_json, "\"distance\":"), *cp = strstr(x->ev_json, "\"code\":");
    if (dp) dv = atof(dp + 11);
    if (cp) cd = atoi(cp + 7);
    if (dist) *dist = dv;
    if (code) *code = cd;
    char e2[XT_ERRLEN]; enable_flag(x, ctl, 0, e2);
    // el aviso de fin llega mientras Z aún sube: se espera a que la máquina termine de moverse
    for (int t = 0; t < 60; t++) {
        cJSON *rs = NULL;
        int busy = 1;
        if (xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &rs, e2) == 0) {
            const cJSON *dd = cJSON_GetObjectItemCaseSensitive(rs, "data");
            const cJSON *mo = cJSON_GetObjectItemCaseSensitive(dd, "motion_status");
            const cJSON *st = cJSON_GetObjectItemCaseSensitive(dd, "state");
            busy = cJSON_IsTrue(mo) || !cJSON_IsString(st) || strcasecmp(st->valuestring, "Idle") != 0;
        }
        cJSON_Delete(rs);
        if (!busy) break;
        usleep(250000);
    }
    return r ? (r < 0 ? r : -3) : w;
}

int xt_measure_at(xt *x, double px, double py, double ret_speed, double *dist, int *code, char *err) { return xt_measure_at_mode(x, 0, px, py, ret_speed, dist, code, err); }

// ============================ fichero de calibración del cabezal (<SN>/calib.json, tipo 3) ============================
static void calib_md5(const char *s, char out[33]) { md5_hex((const uint8_t *)s, strlen(s), out); }

// Lee <sn>/calib.json. *out = objeto JSON (vacío si el fichero no existe). 0 = ok.
int xt_calib_read(xt *x, const char *sn, cJSON **out, char *err) {
    char name[160];
    snprintf(name, sizeof name, "%s/calib.json", sn);
    uint8_t *buf = NULL; size_t n = 0;
    int rc = xt_download(x, 3, name, &buf, &n, NULL, NULL, err);
    if (rc == 0) {
        char *t = malloc(n + 1);
        if (!t) { free(buf); seterr(err, "sin memoria"); return -3; }
        memcpy(t, buf, n); t[n] = 0;
        *out = cJSON_Parse(t);
        free(t); free(buf);
        if (!*out) { seterr(err, "calib.json no es JSON válido"); return -3; }
        return 0;
    }
    if (strstr(err, "-7")) { *out = cJSON_CreateObject(); err[0] = 0; return 0; }   // no existe: se parte de cero
    return rc;
}

// Escribe <sn>/calib.json y actualiza <sn>/calib_md5.json (campo "calib" y "timestamp"). 0 = ok.
int xt_calib_write(xt *x, const char *sn, const cJSON *calib, char *err) {
    char name[160], *txt = cJSON_PrintUnformatted(calib);
    if (!txt) { seterr(err, "sin memoria"); return -3; }
    snprintf(name, sizeof name, "%s/calib.json", sn);
    int rc = xt_upload(x, 3, name, (const uint8_t *)txt, strlen(txt), NULL, NULL, err);
    if (rc) { free(txt); return rc; }
    char md5[33];
    calib_md5(txt, md5);
    free(txt);
    snprintf(name, sizeof name, "%s/calib_md5.json", sn);
    uint8_t *buf = NULL; size_t n = 0; char e2[XT_ERRLEN] = "";
    cJSON *m = NULL;
    if (xt_download(x, 3, name, &buf, &n, NULL, NULL, e2) == 0) {
        char *t = malloc(n + 1);
        if (t) { memcpy(t, buf, n); t[n] = 0; m = cJSON_Parse(t); free(t); }
        free(buf);
    }
    if (!m) m = cJSON_CreateObject();
    cJSON_DeleteItemFromObjectCaseSensitive(m, "calib");
    cJSON_DeleteItemFromObjectCaseSensitive(m, "timestamp");
    cJSON_AddStringToObject(m, "calib", md5);
    cJSON_AddNumberToObject(m, "timestamp", (double)time(NULL) * 1000.0);
    char *mt = cJSON_PrintUnformatted(m);
    cJSON_Delete(m);
    if (!mt) { seterr(err, "sin memoria"); return -3; }
    rc = xt_upload(x, 3, name, (const uint8_t *)mt, strlen(mt), NULL, NULL, err);
    free(mt);
    return rc;
}

// Calcula el MD5 hexadecimal (33 bytes) de un JSON compacto: así se firma calib.json.
void xt_calib_md5_of(const cJSON *calib, char out[33]) {
    char *t = cJSON_PrintUnformatted(calib);
    if (t) { calib_md5(t, out); free(t); } else out[0] = 0;
}

// Ir a (x, y, z) con el láser/tinta apagados. z en mm de bajada desde el origen (0 = arriba).
int xt_goto3(xt *x, double px, double py, double pz, double speed_mm_min, int wait_ms, char *err) {
    if (px < 0 || px > 432 || py < 0 || py > 339) { seterr(err, "destino fuera de la mesa"); return -3; }
    if (pz < 0 || pz > 40) { seterr(err, "z fuera de rango"); return -3; }
    if (speed_mm_min < 300) speed_mm_min = 300;
    if (speed_mm_min > 6000) speed_mm_min = 6000;
    cJSON *d = cJSON_CreateObject(), *co = cJSON_CreateObject();
    cJSON_AddNumberToObject(co, "x", px); cJSON_AddNumberToObject(co, "y", py); cJSON_AddNumberToObject(co, "z", pz);
    cJSON_AddItemToObject(d, "coor", co);
    cJSON_AddNumberToObject(d, "speed", speed_mm_min);
    x->ev_move = 0;
    int r = xt_request(x, "POST", "/v1/project/control/absolute-move", NULL, d, 10000, NULL, err);
    cJSON_Delete(d);
    if (r) return r < 0 ? r : -3;
    if (wait_ms > 0) { int w = wait_event(x, "move", wait_ms); if (w) { seterr(err, "la máquina no avisó del fin del movimiento"); return w; } }
    return 0;
}
