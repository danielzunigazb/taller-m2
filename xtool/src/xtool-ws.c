// xtool-ws: cliente de prueba del canal V2 (wss://IP:28900/websocket?function=instruction).
// Uso: xtool-ws <ip> [--parity] [segundos=15]
//   sin flags : conecta, manda ping de solo lectura y vuelca lo que responda la máquina.
//   --parity  : además manda GET /v1/user/parity (emparejamiento; el M2 puede pedir
//               que pulses el botón físico de la máquina).
// TLS: la CA de xTool es privada; de momento NO se verifica el certificado (TODO: fijar CA).
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <openssl/err.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { T_F0F7 = 1, T_F3F4 = 2, T_F8F9 = 3, T_JSON = 4, T_BUFFER = 5,
       T_NETCFG = 32, T_FILE = 33, T_MEDIA = 34 };

// ---------- CRC-16/ARC (poly 0xA001 reflejado, init 0) ----------
static uint16_t crc16(const uint8_t *p, size_t n) {
    uint16_t c = 0;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (c & 1) ? (c >> 1) ^ 0xA001 : c >> 1;
    }
    return c;
}

// ---------- trama xTool: [BA BE][len:3][type|0x80 si sin crc][crc payload:2][crc cabecera:2][payload] ----------
static size_t xframe_encode(uint8_t *out, const uint8_t *pl, size_t len, int type, int with_crc) {
    out[0] = 0xBA; out[1] = 0xBE;
    out[2] = len >> 16; out[3] = len >> 8; out[4] = len;
    out[5] = (type & 0x7F) | (with_crc ? 0 : 0x80);
    uint16_t c = with_crc ? crc16(pl, len) : 0;
    out[6] = c >> 8; out[7] = c;
    uint16_t h = crc16(out, 8);
    out[8] = h >> 8; out[9] = h;
    memcpy(out + 10, pl, len);
    return 10 + len;
}

// ---------- E/S TLS ----------
static SSL *ssl;
static int ssl_write_all(const void *b, size_t n) {
    const uint8_t *p = b;
    while (n) {
        int w = SSL_write(ssl, p, (int)n);
        if (w <= 0) return -1;
        p += w; n -= (size_t)w;
    }
    return 0;
}
static int ssl_read_exact(void *b, size_t n) {
    uint8_t *p = b;
    while (n) {
        int r = SSL_read(ssl, p, (int)n);
        if (r <= 0) return -1;
        p += r; n -= (size_t)r;
    }
    return 0;
}

// ---------- WebSocket (cliente: máscara obligatoria) ----------
static int ws_send(int opcode, const uint8_t *pl, size_t len) {
    uint8_t hdr[14]; size_t h = 0;
    hdr[h++] = 0x80 | opcode;
    if (len < 126) hdr[h++] = 0x80 | len;
    else if (len < 65536) { hdr[h++] = 0x80 | 126; hdr[h++] = len >> 8; hdr[h++] = len; }
    else { hdr[h++] = 0x80 | 127; for (int i = 7; i >= 0; i--) hdr[h++] = (uint64_t)len >> (8 * i); }
    uint8_t mask[4]; RAND_bytes(mask, 4);
    memcpy(hdr + h, mask, 4); h += 4;
    uint8_t *m = malloc(len ? len : 1);
    for (size_t i = 0; i < len; i++) m[i] = pl[i] ^ mask[i & 3];
    int r = ssl_write_all(hdr, h) || ssl_write_all(m, len);
    free(m);
    return r;
}

static void dump_payload(const uint8_t *p, size_t n) {
    int printable = 1;
    for (size_t i = 0; i < n && i < 512; i++)
        if (!isprint(p[i]) && p[i] != '\n' && p[i] != '\r' && p[i] != '\t') { printable = 0; break; }
    if (printable) printf("    %.*s\n", (int)(n > 2000 ? 2000 : n), p);
    else { printf("    hex:"); for (size_t i = 0; i < n && i < 128; i++) printf(" %02x", p[i]); printf("\n"); }
}

static void handle_ws_message(const uint8_t *m, size_t n) {
    if (n >= 10 && m[0] == 0xBA && m[1] == 0xBE) {
        size_t len = ((size_t)m[2] << 16) | (m[3] << 8) | m[4];
        int type = m[5] & 0x7F, nocrc = m[5] & 0x80;
        uint16_t hc = (m[8] << 8) | m[9];
        printf("<- xframe type=%d len=%zu crc_hdr=%s%s\n", type, len,
               crc16(m, 8) == hc ? "ok" : "BAD", nocrc ? " (sin crc payload)" : "");
        if (len <= n - 10) dump_payload(m + 10, len);
    } else {
        printf("<- ws (sin cabecera xframe) %zu bytes\n", n);
        dump_payload(m, n);
    }
    fflush(stdout);
}

static int send_json(const char *json) {
    size_t n = strlen(json);
    uint8_t *buf = malloc(n + 10);
    size_t t = xframe_encode(buf, (const uint8_t *)json, n, T_JSON, 1);
    printf("-> %s\n", json);
    int r = ws_send(0x2, buf, t);   // binario
    free(buf);
    return r;
}

static void uuid4(char *o) {
    uint8_t b[16]; RAND_bytes(b, 16);
    b[6] = (b[6] & 0x0F) | 0x40; b[8] = (b[8] & 0x3F) | 0x80;
    snprintf(o, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "uso: %s <ip> [--parity] [segundos]\n", argv[0]); return 2; }
    const char *ip = argv[1];
    int do_parity = 0, secs = 15;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--parity")) do_parity = 1;
        else secs = atoi(argv[i]);
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(28900)};
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1) { fprintf(stderr, "IP inválida\n"); return 2; }
    struct timeval tv = {.tv_sec = 5};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    int one = 1; setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) < 0) { perror("connect"); return 1; }

    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, NULL);   // TODO: fijar xTool Trust Root
    ssl = SSL_new(ctx);
    SSL_set_fd(ssl, fd);
    if (SSL_connect(ssl) != 1) { ERR_print_errors_fp(stderr); return 1; }
    fprintf(stderr, "TLS ok: %s\n", SSL_get_version(ssl));

    char id[37]; uuid4(id);
    uint8_t kraw[16]; RAND_bytes(kraw, 16);
    char key[32]; EVP_EncodeBlock((unsigned char *)key, kraw, 16);
    char req[512];
    int rl = snprintf(req, sizeof req,
        "GET /websocket?id=%s&function=instruction HTTP/1.1\r\nHost: %s:28900\r\n"
        "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n", id, ip, key);
    ssl_write_all(req, (size_t)rl);

    // Leer cabeceras de respuesta hasta \r\n\r\n
    char resp[2048]; size_t rn = 0;
    while (rn < sizeof resp - 1) {
        if (SSL_read(ssl, resp + rn, 1) <= 0) break;
        rn++;
        if (rn >= 4 && !memcmp(resp + rn - 4, "\r\n\r\n", 4)) break;
    }
    resp[rn] = 0;
    fprintf(stderr, "--- respuesta HTTP ---\n%s", resp);
    if (!strstr(resp, " 101")) { fprintf(stderr, "No hubo upgrade a WebSocket.\n"); return 1; }

    // Ping de solo lectura (mismo que usa la app)
    send_json("{\"type\":\"request\",\"method\":\"GET\",\"url\":\"/v1/user/ping\",\"transactionId\":65500,\"data\":{},\"params\":{}}");

    if (do_parity) {
        const char *tz = getenv("TZ"); if (!tz || !*tz) tz = "UTC";
        char pj[512];
        snprintf(pj, sizeof pj,
            "{\"type\":\"request\",\"method\":\"GET\",\"url\":\"/v1/user/parity\",\"transactionId\":1,"
            "\"params\":{},\"data\":{\"userID\":\"mk-guest\",\"userKey\":\"bWFrZWJsb2NrLXh0b29s\","
            "\"timezone\":\"%s\",\"token\":\"\",\"manualConnect\":true}}", tz);
        fprintf(stderr, ">> emparejamiento: si el M2 lo pide, pulsa su botón físico <<\n");
        send_json(pj);
    }

    time_t end = time(NULL) + secs;
    tv.tv_sec = 1; setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    uint8_t *msg = NULL; size_t mlen = 0;
    while (time(NULL) < end) {
        uint8_t h[2];
        int r = SSL_read(ssl, h, 1);
        if (r <= 0) { int e = SSL_get_error(ssl, r); if (e == SSL_ERROR_WANT_READ) continue; break; }
        if (ssl_read_exact(h + 1, 1)) break;
        int fin = h[0] & 0x80, op = h[0] & 0x0F;
        uint64_t len = h[1] & 0x7F;
        if (len == 126) { uint8_t e[2]; if (ssl_read_exact(e, 2)) break; len = (e[0] << 8) | e[1]; }
        else if (len == 127) { uint8_t e[8]; if (ssl_read_exact(e, 8)) break; len = 0; for (int i = 0; i < 8; i++) len = (len << 8) | e[i]; }
        if (len > (64u << 20)) { fprintf(stderr, "frame demasiado grande\n"); break; }
        uint8_t *pl = malloc(len ? len : 1);
        if (ssl_read_exact(pl, len)) { free(pl); break; }
        if (op == 0x9) { ws_send(0xA, pl, len); free(pl); continue; }   // ping -> pong
        if (op == 0x8) { printf("<- close\n"); free(pl); break; }
        msg = realloc(msg, mlen + len); memcpy(msg + mlen, pl, len); mlen += len; free(pl);
        if (fin) { handle_ws_message(msg, mlen); mlen = 0; }
    }
    ws_send(0x8, (const uint8_t *)"\x03\xe8", 2);
    SSL_shutdown(ssl);
    close(fd);
    free(msg);
    return 0;
}
