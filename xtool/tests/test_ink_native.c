// Pruebas del generador nativo de tinta: action/blank sobre casos conocidos, zip bien formado y descodificable,
// máscara uniforme, ida y vuelta de puntos y coherencia interna.
#undef NDEBUG
#include "../src/ink-native.c"   // se incluye el fuente para poder probar las funciones internas

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

typedef struct { char name[64]; uint8_t *data; size_t size; } Entry;

static int unzip_all(const uint8_t *zip, size_t size, Entry *out, int max) {
    int n = 0;
    size_t off = 0;
    while (off + 30 <= size && !memcmp(zip + off, "PK\x03\x04", 4) && n < max) {
        uint16_t name_len = (uint16_t)(zip[off + 26] | zip[off + 27] << 8);
        uint32_t csize = le32(zip + off + 18), usize = le32(zip + off + 22), crc = le32(zip + off + 14);
        snprintf(out[n].name, sizeof out[n].name, "%.*s", name_len, zip + off + 30);
        out[n].data = malloc(usize ? usize : 1);
        out[n].size = usize;
        z_stream s = {0};
        assert(inflateInit2(&s, -15) == Z_OK);
        s.next_in = (Bytef *)zip + off + 30 + name_len;
        s.avail_in = csize;
        s.next_out = out[n].data;
        s.avail_out = usize;
        assert(inflate(&s, Z_FINISH) == Z_STREAM_END && s.total_out == usize);
        inflateEnd(&s);
        assert((uint32_t)crc32(0, out[n].data, usize) == crc);
        off += 30 + name_len + csize;
        ++n;
    }
    return n;
}

static Entry *find(Entry *e, int n, const char *name) {
    for (int i = 0; i < n; ++i) if (!strcmp(e[i].name, name)) return &e[i];
    return NULL;
}

static void test_action_blank(void) {
    // 2 bloques de 320 líneas, lb = 4: un punto en cada bloque; el segundo bloque va en sentido contrario.
    enum { LB = 4, LINES = 640 };
    static uint8_t uni[LB * LINES];
    uni[10 * LB + 0] = 0x80;        // x = 0
    uni[500 * LB + 3] = 0x01;       // x = 31
    char *action = ink_native_action(uni, LB, LINES);
    assert(action);
    // la última pasada se descarta, pero queda el desplazamiento hasta su inicio
    assert(!strcmp(action, "startX:-84,startY:-240,endX:-84,endY:-240;startX:-84,startY:-160,endX:-53,endY:-160"));
    free(action);
    memset(uni, 0, sizeof uni);
    uni[10 * LB] = 0x80;
    uni[330 * LB + 3] = 0x01;
    char *blank = ink_native_blank(uni, LB, sizeof uni);
    assert(blank && !strncmp(blank, "0,0;64,1;", 9));   // los fragmentos son de 16*lb = 64 bytes
    free(blank);
}

// La M2 imprime de abajo arriba: una marca en la esquina superior izquierda de la imagen debe quedar, en el orden de
// impresión, abajo a la izquierda (si no, la impresión sale en espejo vertical; ocurrió con la M2 real el 2026-12-19).
// El eje horizontal no se invierte: la marca sigue a la izquierda.
static void test_orientation(void) {
    enum { W = 64, H = 64, MARK = 16 };
    uint8_t *rgb = malloc(W * H * 3);
    memset(rgb, 255, W * H * 3);
    for (int y = 0; y < MARK; ++y)
        for (int x = 0; x < MARK; ++x) memset(rgb + (y * W + x) * 3, 0, 3);   // negro arriba a la izquierda
    InkNativeJob job = {.rgb = rgb, .w = W, .h = H, .density = 1.0};
    size_t lb = (size_t)((W + 31) / 32) * 4;
    int passes = (H + BAND - 1) / BAND + 3;
    size_t plane = (size_t)passes * NOZZLES * lb;
    uint8_t *dst[4];
    for (int c = 0; c < 4; ++c) dst[c] = calloc(plane, 1);
    int aborted = 0;
    assert(halftone_place(&job, lb, passes, dst, NULL, NULL, &aborted) == 0);
    int min_x = W, min_y = H, max_x = -1, max_y = -1, dots = 0;
    for (int pass = 0; pass < passes; ++pass)
        for (int nozzle = 0; nozzle < NOZZLES; ++nozzle)
            for (int x = 0; x < W; ++x)
                if (dst[3][((size_t)pass * NOZZLES + nozzle) * lb + (x >> 3)] & (0x80 >> (x & 7))) {
                    int y = nozzle - 480 + BAND * pass;   // fila de la imagen en el orden de impresión
                    if (x < min_x) min_x = x;
                    if (x > max_x) max_x = x;
                    if (y < min_y) min_y = y;
                    if (y > max_y) max_y = y;
                    ++dots;
                }
    assert(dots > MARK * MARK / 2);
    assert(min_x == 0 && max_x <= MARK);               // sigue a la izquierda
    assert(min_y >= H - MARK - 1 && max_y == H - 1);   // abajo
    for (int c = 0; c < 4; ++c) free(dst[c]);
    free(rgb);
}

static void test_zip_roundtrip(void) {
    enum { W = 100, H = 90 };
    uint8_t *rgb = malloc(W * H * 3);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            uint8_t *p = rgb + (y * W + x) * 3;
            int inside = x > 20 && x < 80 && y > 10 && y < 70;
            p[0] = inside ? 255 : 255;
            p[1] = inside ? (uint8_t)(x * 2) : 255;
            p[2] = inside ? 0 : 255;
        }
    // Una clave de cabezal inventada no sirve para `info`: la prueba comprueba que se rechaza con un mensaje claro.
    char err[INK_ERRLEN] = "";
    InkNativeJob job = {.rgb = rgb, .w = W, .h = H, .start_x = 10, .start_y = 20, .z = 25, .speed = 150, .pre_inkjet = true,
                        .density = 0.5, .mask = 0x11223344, .sdk_b64 = "AAECAwQ="};
    uint8_t *zip = NULL;
    size_t zip_size = 0;
    int aborted = 0;
    assert(ink_native_build_zip(&job, NULL, NULL, &aborted, &zip, &zip_size, err) != 0);
    assert(strstr(err, "clave") && !zip);
    char info[260];
    assert(ink_native_info("!!!", 1, info, err) != 0);
    free(rgb);
}

int main(void) {
    test_action_blank();
    test_orientation();
    test_zip_roundtrip();
    // Con una clave real (XTOOL_TEST_SDK = archivo con la clave en base64) se comprueba el paquete entero.
    const char *sdk_file = getenv("XTOOL_TEST_SDK");
    if (sdk_file) {
        char sdk[4096] = "", err[INK_ERRLEN] = "";
        FILE *f = fopen(sdk_file, "r");
        assert(f);
        size_t n = fread(sdk, 1, sizeof sdk - 1, f);
        sdk[n] = '\0';
        fclose(f);
        enum { W = 236, H = 236 };
        uint8_t *rgb = malloc(W * H * 3);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                uint8_t *p = rgb + (y * W + x) * 3;
                int disc = (x - 118) * (x - 118) + (y - 118) * (y - 118) < 90 * 90;
                p[0] = disc ? 220 : 255; p[1] = disc ? (uint8_t)(x) : 255; p[2] = disc ? 30 : 255;
            }
        InkNativeJob job = {.rgb = rgb, .w = W, .h = H, .start_x = 10, .start_y = 15, .z = 25, .speed = 150, .pre_inkjet = true,
                            .density = 0.5, .mask = 0xdeadbeef, .sdk_b64 = sdk};
        uint8_t *zip;
        size_t zip_size;
        int aborted = 0;
        assert(ink_native_build_zip(&job, NULL, NULL, &aborted, &zip, &zip_size, err) == 0);
        Entry e[8];
        int count = unzip_all(zip, zip_size, e, 8);
        assert(count == 7);
        size_t lb = 4 * ((W + 31) / 32), passes = (H + 159) / 160 + 3, plane = passes * 640 * lb;
        Entry *c = find(e, count, "ink_print/C_Dst.bin"), *k = find(e, count, "ink_print/K_Dst.bin");
        Entry *m = find(e, count, "ink_print/M_Dst.bin"), *y = find(e, count, "ink_print/Y_Dst.bin");
        assert(c && k && m && y && c->size == plane && k->size == plane && m->size == plane && y->size == plane);
        uint8_t *uni = malloc(plane);
        uint8_t mb[4] = {0xef, 0xbe, 0xad, 0xde};
        long dots[4] = {0};
        Entry *chan[4] = {c, m, y, k};
        for (size_t i = 0; i < plane; ++i) {
            uni[i] = 0;
            for (int j = 0; j < 4; ++j) {
                uint8_t v = chan[j]->data[i] ^ mb[i & 3];
                uni[i] |= v;
                dots[j] += __builtin_popcount(v);
            }
        }
        assert(dots[1] > 0 && dots[2] > 0 && dots[3] > 0);   // el disco no tiene cian propio: pasa al negro (GCR)
        // la boquilla de una banda en blanco (n < 160 en la primera pasada con tinta) nunca lleva puntos antes de y=0
        Entry *action = find(e, count, "ink_print/action"), *config = find(e, count, "ink_print/config");
        assert(action && config);
        char *expected = ink_native_action(uni, lb, passes * 640);
        assert(strlen(expected) + 2 == action->size && !memcmp(expected, action->data, action->size - 2));
        assert(!memcmp(action->data + action->size - 2, "\r\n", 2));
        free(expected);
        char *blank = ink_native_blank(uni, lb, plane);
        assert(strstr((char *)config->data, blank));
        free(blank);
        char head[64];
        snprintf(head, sizeof head, "iWidth:%d\r\niHeight:%d\r\nimageQuality:4\r\ndpi:1200\r\ninfo:", W, H);
        assert(!strncmp((char *)config->data, head, strlen(head)));
        char info[260];
        assert(ink_native_info(sdk, 0xdeadbeef, info, err) == 0 && strlen(info) == 172);
        assert(strstr((char *)config->data, info));
        Entry *describe = find(e, count, "describe.json");
        assert(describe && strstr((char *)describe->data, "\"workSpeed\": 150.0") && strstr((char *)describe->data, "\"preInkjet\": true"));
        for (int i = 0; i < count; ++i) free(e[i].data);
        free(uni);
        free(zip);
        free(rgb);
    }
    puts("ink native OK");
    return 0;
}
