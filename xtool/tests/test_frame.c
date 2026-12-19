// Tests de la capa de tramas (sin red ni hardware).
#include "../src/xtool.h"

#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FALLO %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    // CRC-16/ARC vector estándar
    CHECK(xt_crc16((const uint8_t *)"123456789", 9) == 0xBB3D);
    CHECK(xt_crc16((const uint8_t *)"", 0) == 0);

    // round trip con crc de payload
    const char *js = "{\"type\":\"request\",\"url\":\"/v1/user/ping\"}";
    uint8_t buf[256];
    size_t n = xt_frame_encode(buf, (const uint8_t *)js, strlen(js), XT_T_JSON, 1);
    CHECK(n == 10 + strlen(js));
    CHECK(buf[0] == 0xBA && buf[1] == 0xBE);
    CHECK(buf[5] == XT_T_JSON);
    int t; size_t l, off;
    CHECK(xt_frame_decode(buf, n, &t, &l, &off) == 0);
    CHECK(t == XT_T_JSON && l == strlen(js) && off == 10);
    CHECK(memcmp(buf + off, js, l) == 0);

    // sin crc de payload: bit 7 activo, crc de payload = 0
    n = xt_frame_encode(buf, (const uint8_t *)"\x02", 1, XT_T_FILE, 0);
    CHECK(buf[5] == (XT_T_FILE | 0x80) && buf[6] == 0 && buf[7] == 0);
    CHECK(xt_frame_decode(buf, n, &t, &l, &off) == 0 && t == XT_T_FILE && l == 1);

    // corrupciones detectadas
    n = xt_frame_encode(buf, (const uint8_t *)js, strlen(js), XT_T_JSON, 1);
    uint8_t c[256];
    memcpy(c, buf, n); c[0] = 0x00;                 CHECK(xt_frame_decode(c, n, &t, &l, &off) == -1);
    memcpy(c, buf, n); c[3] ^= 0x01;                CHECK(xt_frame_decode(c, n, &t, &l, &off) == -2);
    memcpy(c, buf, n); c[12] ^= 0x01;               CHECK(xt_frame_decode(c, n, &t, &l, &off) == -3);
    CHECK(xt_frame_decode(buf, 9, &t, &l, &off) == -4);       // cabecera incompleta
    CHECK(xt_frame_decode(buf, n - 1, &t, &l, &off) == -4);   // payload truncado

    // longitud de 3 bytes (payload de 70000 bytes)
    static uint8_t big[70000], out[70010];
    memset(big, 0xA5, sizeof big);
    n = xt_frame_encode(out, big, sizeof big, XT_T_BUFFER, 1);
    CHECK(out[2] == 0x01 && out[3] == 0x11 && out[4] == 0x70);
    CHECK(xt_frame_decode(out, n, &t, &l, &off) == 0 && l == sizeof big);

    if (fails) { printf("%d fallos\n", fails); return 1; }
    printf("test_frame: todo OK\n");
    return 0;
}
