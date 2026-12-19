#define _GNU_SOURCE
#include "ink-native.h"

#include <math.h>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

enum { NOZZLES = 640, BAND = 160, TICK_ROWS = 64 };

static int fail(char err[INK_ERRLEN], const char *text) {
    snprintf(err, INK_ERRLEN, "%s", text);
    return -1;
}

// ---------------------------------------------------------------- cripto del bloque `info`

// Clave pública nº1 del programa original (pública; PubKeyAnaly).
static const char PEM1[] =
    "-----BEGIN PUBLIC KEY-----\n"
    "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQC3feb/ij6eYUksx9cI1nsXs9Fh\n"
    "529IMi1Exgi5nEW7uVuaWNP4kjhT1B+dfptGaQON+y0+8SM66aMYEeuBuv3xH55N\n"
    "5x8JhPl+mCZ2h7zeBEhBzx42zci/hzH4M6ZOtYCuEItCtDsyJFvpHLBq/wgifZtC\n"
    "Gc7cGCCHCJFq5g8+aQIDAQAB\n"
    "-----END PUBLIC KEY-----\n";
static const uint8_t KEY8[8] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88};

static void keystream(const uint8_t *key, size_t n, uint8_t *out) {   // FUN_180040690
    uint8_t s = 0;
    for (size_t i = 0; i < n; ++i) s = (uint8_t)(s + key[i]);
    for (size_t i = 0; i < n; ++i) {
        unsigned b4 = key[i], b2, hi, lo;
        if (b4 >= 0x80) {
            b2 = key[(i + 1) % n];
            hi = ((b4 + b2) >> 6) & 0xff;
            lo = ((b2 + b4) << 2) & 0xff;
        } else {
            b2 = key[(i + 2) % n];
            hi = ((b4 + b2) >> 3) & 0xff;
            lo = ((b2 + b4) << 5) & 0xff;
        }
        out[i] = (uint8_t)(s ^ (hi | lo));
    }
}

static unsigned rotation(const uint8_t *key, size_t n) {
    unsigned s = 0;
    for (size_t i = 0; i < n; ++i) s = (s + key[i]) & 0xff;
    return (s & 7) ? (s & 7) : 1;
}

// FUN_1800407d0: XOR con el keystream, rotar a la derecha, restar la clave (en sitio).
static void decode_blob(uint8_t *m, size_t len, const uint8_t *key, size_t klen) {
    uint8_t ks[32];
    keystream(key, klen, ks);
    for (size_t i = 0; i < len; ++i) m[i] ^= ks[i % klen];
    unsigned rot = rotation(key, klen);
    for (size_t i = 0; i < len; ++i) m[i] = (uint8_t)((m[i] >> rot) | (m[i] << (8 - rot)));
    for (size_t i = 0; i < len; ++i) m[i] = (uint8_t)(m[i] - key[i % klen]);
}

// FUN_18003d980: sumar la clave, rotar a la izquierda, XOR con el keystream (4 bytes).
static void transform4(uint8_t s[4], const uint8_t *key, size_t klen) {
    uint8_t ks[32];
    keystream(key, klen, ks);
    unsigned rot = rotation(key, klen);
    for (int i = 0; i < 4; ++i) s[i] = (uint8_t)(s[i] + key[i % klen]);
    for (int i = 0; i < 4; ++i) s[i] = (uint8_t)((s[i] << rot) | (s[i] >> (8 - rot)));
    for (int i = 0; i < 4; ++i) s[i] ^= ks[i % klen];
}

typedef struct { BIGNUM *n, *e; } PubKey;

static void pub_free(PubKey *k) { BN_free(k->n); BN_free(k->e); k->n = k->e = NULL; }

static int pub_from_pem(const uint8_t *pem, size_t len, PubKey *k) {
    BIO *bio = BIO_new_mem_buf(pem, (int)len);
    EVP_PKEY *pkey = bio ? PEM_read_bio_PUBKEY(bio, NULL, NULL, NULL) : NULL;
    BIO_free(bio);
    if (!pkey) return -1;
    k->n = k->e = NULL;
    int ok = EVP_PKEY_get_bn_param(pkey, OSSL_PKEY_PARAM_RSA_N, &k->n) && EVP_PKEY_get_bn_param(pkey, OSSL_PKEY_PARAM_RSA_E, &k->e);
    EVP_PKEY_free(pkey);
    if (!ok) { pub_free(k); return -1; }
    return 0;
}

// Operación RSA pública sobre un bloque del tamaño del módulo.
static int rsa_pub(const PubKey *k, const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len) {
    BN_CTX *ctx = BN_CTX_new();
    BIGNUM *m = BN_bin2bn(in, (int)in_len, NULL), *r = BN_new();
    int ok = ctx && m && r && BN_mod_exp(r, m, k->e, k->n, ctx) && BN_bn2binpad(r, out, (int)out_len) == (int)out_len;
    BN_free(m);
    BN_free(r);
    BN_CTX_free(ctx);
    return ok ? 0 : -1;
}

// Quita el relleno de firma 00 01 ff..ff 00; devuelve el inicio de los datos o NULL.
static const uint8_t *unpad_signature(const uint8_t *block, size_t len, size_t *data_len) {
    if (len < 11 || block[0] != 0 || block[1] != 1) return NULL;
    size_t i = 2;
    while (i < len && block[i] != 0) ++i;
    if (i >= len) return NULL;
    *data_len = len - i - 1;
    return block + i + 1;
}

static const uint8_t *find_mem(const uint8_t *h, size_t hl, const char *needle) {
    size_t nl = strlen(needle);
    for (size_t i = 0; i + nl <= hl; ++i) if (!memcmp(h + i, needle, nl)) return h + i;
    return NULL;
}

static int pem_from_blob(const uint8_t *blob, size_t len, PubKey *k) {
    const uint8_t *begin = find_mem(blob, len, "-----BEGIN PUBLIC KEY-----");
    if (!begin) return -1;
    const uint8_t *end = find_mem(begin, (size_t)(blob + len - begin), "-----END PUBLIC KEY-----");
    if (!end) return -1;
    end += strlen("-----END PUBLIC KEY-----");
    return pub_from_pem(begin, (size_t)(end - begin), k);
}

static int b64_decode(const char *text, uint8_t *out, size_t cap, size_t *len) {
    static signed char table[256];
    if (!table['A']) {
        memset(table, -1, sizeof table);
        const char *a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i) table[(unsigned char)a[i]] = (signed char)i;
    }
    size_t n = 0;
    unsigned acc = 0;
    int bits = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p && *p != '='; ++p) {
        if (*p == '\n' || *p == '\r' || *p == ' ') continue;
        if (table[*p] < 0) return -1;
        acc = (acc << 6) | (unsigned)table[*p];
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= cap) return -1;
            out[n++] = (uint8_t)(acc >> bits);
            acc &= (1u << bits) - 1;
        }
    }
    *len = n;
    return 0;
}

static void b64_encode(const uint8_t *in, size_t len, char *out) {
    static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < len; i += 3) {
        unsigned v = (unsigned)in[i] << 16 | (i + 1 < len ? (unsigned)in[i + 1] << 8 : 0) | (i + 2 < len ? in[i + 2] : 0);
        out[o++] = a[v >> 18 & 63];
        out[o++] = a[v >> 12 & 63];
        out[o++] = i + 1 < len ? a[v >> 6 & 63] : '=';
        out[o++] = i + 2 < len ? a[v & 63] : '=';
    }
    out[o] = '\0';
}

int ink_native_info(const char *sdk_b64, uint32_t mask, char out[260], char err[INK_ERRLEN]) {
    uint8_t sdk[2048];
    size_t sdk_len = 0;
    PubKey k1 = {0}, k2 = {0}, k3 = {0};
    int rc = -1;
    if (!sdk_b64 || b64_decode(sdk_b64, sdk, sizeof sdk, &sdk_len)) return fail(err, "La clave del cabezal no es válida.");
    // TLV: longitud little-endian de 32 bits + datos, tres campos.
    const uint8_t *field[3];
    size_t flen[3];
    size_t off = 0;
    for (int i = 0; i < 3; ++i) {
        if (off + 4 > sdk_len) return fail(err, "La clave del cabezal está incompleta.");
        uint32_t ln = (uint32_t)sdk[off] | (uint32_t)sdk[off + 1] << 8 | (uint32_t)sdk[off + 2] << 16 | (uint32_t)sdk[off + 3] << 24;
        off += 4;
        if (ln > sdk_len - off) return fail(err, "La clave del cabezal está incompleta.");
        field[i] = sdk + off;
        flen[i] = ln;
        off += ln;
    }
    if (flen[0] % 128 || flen[1] % 128 || !flen[0] || !flen[1] || flen[2] < 1 || flen[2] > 32 || flen[0] > 1024 || flen[1] > 1024)
        return fail(err, "La clave del cabezal tiene un formato inesperado.");
    uint8_t blob1[1024], blob2[1024];
    size_t used1 = 0, used2 = 0;
    if (pub_from_pem((const uint8_t *)PEM1, sizeof PEM1 - 1, &k1)) return fail(err, "No pude leer la clave pública base.");
    for (size_t i = 0; i < flen[0]; i += 128) {
        uint8_t block[128];
        size_t dl = 0;
        if (rsa_pub(&k1, field[0] + i, 128, block, 128)) { fail(err, "Falló la primera capa de la clave del cabezal."); goto done; }
        const uint8_t *d = unpad_signature(block, 128, &dl);
        if (!d || used1 + dl > sizeof blob1) { fail(err, "La primera capa de la clave del cabezal no cuadra."); goto done; }
        memcpy(blob1 + used1, d, dl);
        decode_blob(blob1 + used1, dl, KEY8, sizeof KEY8);
        used1 += dl;
    }
    if (pem_from_blob(blob1, used1, &k2)) { fail(err, "No encontré la clave intermedia en el cabezal."); goto done; }
    for (size_t i = 0; i < flen[1]; i += 128) {
        uint8_t block[128];
        size_t dl = 0;
        if (rsa_pub(&k2, field[1] + i, 128, block, 128)) { fail(err, "Falló la segunda capa de la clave del cabezal."); goto done; }
        const uint8_t *d = unpad_signature(block, 128, &dl);
        if (!d || used2 + dl > sizeof blob2) { fail(err, "La segunda capa de la clave del cabezal no cuadra."); goto done; }
        memcpy(blob2 + used2, d, dl);
        decode_blob(blob2 + used2, dl, field[2], flen[2]);
        used2 += dl;
    }
    if (pem_from_blob(blob2, used2, &k3)) { fail(err, "No encontré la clave del trabajo en el cabezal."); goto done; }
    uint8_t secret[4] = {(uint8_t)mask, (uint8_t)(mask >> 8), (uint8_t)(mask >> 16), (uint8_t)(mask >> 24)};
    transform4(secret, field[2], flen[2]);
    uint8_t pad[128] = {0, 2}, cipher[128];
    for (int i = 0; i < 0x7c - 3; ++i) pad[2 + i] = (uint8_t)(3 + i);   // 03 04 … 7b
    pad[2 + (0x7c - 3)] = 0;
    memcpy(pad + 124, secret, 4);
    if (rsa_pub(&k3, pad, 128, cipher, 128)) { fail(err, "Falló el cifrado del trabajo."); goto done; }
    b64_encode(cipher, 128, out);
    rc = 0;
done:
    pub_free(&k1);
    pub_free(&k2);
    pub_free(&k3);
    return rc;
}

// ---------------------------------------------------------------- action / blank

typedef struct { long s, y, e; } Swath;

char *ink_native_action(const uint8_t *uni, size_t lb, size_t num_lines) {
    size_t blocks = (num_lines + 319) / 320;
    Swath *segs = calloc(blocks + 1, sizeof *segs);
    if (!segs) return NULL;
    size_t count = 0;
    int direction = 0;
    long b = 0;
    for (size_t l = 0; l < num_lines; l += 320, ++b) {
        size_t end = l + 320 < num_lines ? l + 320 : num_lines;
        long mn = 0, mx = 0;
        bool found_min = false, found_max = false;
        for (size_t col = 0; col < lb && !found_min; ++col)
            for (size_t line = l; line < end && !found_min; ++line) {
                uint8_t v = uni[line * lb + col];
                if (!v) continue;
                for (int bit = 0; bit < 8; ++bit)
                    if (v & (0x80 >> bit)) { mn = (long)col * 8 + bit; found_min = true; break; }
            }
        for (size_t col = lb; col-- > 0 && !found_max;)
            for (size_t line = l; line < end && !found_max; ++line) {
                uint8_t v = uni[line * lb + col];
                if (!v) continue;
                for (int bit = 7; bit >= 0; --bit)
                    if (v & (0x80 >> bit)) { mx = (long)col * 8 + bit; found_max = true; break; }
            }
        if (!found_max) continue;
        long y = (b - 3) * 80;
        segs[count++] = direction == 0 ? (Swath){mn - 84, y, mx - 84} : (Swath){mx - 84, y, mn - 84};
        direction ^= 1;
    }
    // Se descarta la última pasada y se añaden desplazamientos cuando hace falta.
    size_t cap = count * 2 * 56 + 16, len = 0;
    char *text = malloc(cap);
    if (!text) { free(segs); return NULL; }
    text[0] = '\0';
    bool first = true;
    for (size_t i = 0; i + 1 < count; ++i) {
        Swath *prev = &segs[i], *next = &segs[i + 1];
        len += (size_t)snprintf(text + len, cap - len, "%sstartX:%ld,startY:%ld,endX:%ld,endY:%ld", first ? "" : ";", prev->s, prev->y, prev->e, prev->y);
        first = false;
        bool travel = (prev->s <= prev->e && prev->e < next->s) || (prev->s > prev->e && prev->e > next->s);
        if (travel) len += (size_t)snprintf(text + len, cap - len, ";startX:%ld,startY:%ld,endX:%ld,endY:%ld", prev->e, next->y, next->s, next->y);
        else next->s = prev->e;
    }
    free(segs);
    return text;
}

char *ink_native_blank(const uint8_t *uni, size_t lb, size_t total) {
    size_t chunk = 16 * lb, entries = (total + chunk - 1) / chunk;
    char *text = malloc(entries * 24 + 1);
    if (!text) return NULL;
    size_t len = 0;
    for (size_t off = 0; off < total; off += chunk) {
        size_t end = off + chunk < total ? off + chunk : total;
        int zero = 1;
        for (size_t i = off; i < end; ++i) if (uni[i]) { zero = 0; break; }
        len += (size_t)sprintf(text + len, "%zu,%d;", off, zero);
    }
    text[len] = '\0';
    return text;
}

// ---------------------------------------------------------------- separación, tramado y colocación

// Fila `y` del trabajo, ya en el orden en que la M2 la imprime. La M2 recorre la imagen de abajo arriba: con la fila 0
// en la primera pasada la impresión sale en espejo vertical (comprobado imprimiendo el 2026-12-19 con la M2 real; el eje
// horizontal sí es correcto). Se lee, pues, la fila h-1-y, sin copiar la imagen.
static void separate_row(const uint8_t *rgb, int w, int h, int y, double density, float *rows[4]) {
    const uint8_t *p = rgb + (size_t)(h - 1 - y) * w * 3;
    for (int x = 0; x < w; ++x, p += 3) {
        double c = 1 - p[0] / 255.0, m = 1 - p[1] / 255.0, yy = 1 - p[2] / 255.0;
        double k = fmin(fmin(c, m), yy) * 1.0;
        c = fmin(fmax(c - k, 0), 1);
        m = fmin(fmax(m - k, 0), 1);
        yy = fmin(fmax(yy - k, 0), 1);
        rows[0][x] = (float)(c * density * 255.0);
        rows[1][x] = (float)(m * density * 255.0);
        rows[2][x] = (float)(yy * density * 255.0);
        rows[3][x] = (float)(k * density * 255.0);
    }
}

// Floyd-Steinberg por canal; cada punto se coloca en una de las tres pasadas de impresión de su fila.
static int halftone_place(const InkNativeJob *job, size_t lb, int passes, uint8_t *dst[4], int (*tick)(void *), void *context,
                          int *aborted) {
    int w = job->w, h = job->h;
    float *cur[4], *nxt[4];
    for (int c = 0; c < 4; ++c) {
        cur[c] = calloc((size_t)w + 2, sizeof(float));
        nxt[c] = calloc((size_t)w + 2, sizeof(float));
        if (!cur[c] || !nxt[c]) return -1;
    }
    float *rows[4];
    float *scratch = calloc((size_t)w * 4, sizeof(float));
    if (!scratch) return -1;
    for (int c = 0; c < 4; ++c) rows[c] = scratch + (size_t)c * w;
    separate_row(job->rgb, w, h, 0, job->density, rows);
    for (int c = 0; c < 4; ++c) memcpy(cur[c], rows[c], (size_t)w * sizeof(float));
    for (int y = 0; y < h; ++y) {
        if (tick && y % TICK_ROWS == 0 && (*aborted = tick(context)) != 0) { free(scratch); return -2; }
        if (y + 1 < h) {
            separate_row(job->rgb, w, h, y + 1, job->density, rows);
            for (int c = 0; c < 4; ++c) memcpy(nxt[c], rows[c], (size_t)w * sizeof(float));
        }
        int pass_hi = (y + 320) / BAND, pass_lo = pass_hi - 2;
        for (int c = 0; c < 4; ++c) {
            float *row = cur[c], *down = nxt[c];
            long dots = 0;
            for (int x = 0; x < w; ++x) {
                float old = row[x], now = old >= 128 ? 255.0f : 0.0f;
                if (now > 0) {
                    int pass = pass_lo + (int)(dots % 3), nozzle = y + 480 - BAND * pass;
                    dst[c][((size_t)pass * NOZZLES + nozzle) * lb + (x >> 3)] |= (uint8_t)(0x80 >> (x & 7));
                    ++dots;
                }
                float error = old - now;
                if (x + 1 < w) row[x + 1] += error * 7 / 16;
                if (y + 1 < h) {
                    if (x > 0) down[x - 1] += error * 3 / 16;
                    down[x] += error * 5 / 16;
                    if (x + 1 < w) down[x + 1] += error * 1 / 16;
                }
            }
        }
        for (int c = 0; c < 4; ++c) { float *t = cur[c]; cur[c] = nxt[c]; nxt[c] = t; }
    }
    for (int c = 0; c < 4; ++c) { free(cur[c]); free(nxt[c]); }
    free(scratch);
    (void)passes;
    return 0;
}

// ---------------------------------------------------------------- zip (deflate, sin descriptores de datos)

typedef struct {
    uint8_t *data;
    size_t size, cap;
    struct { char name[40]; uint32_t crc, csize, usize, offset; } entry[8];
    int count;
    uint16_t dos_time, dos_date;
} Zip;

static int zip_reserve(Zip *z, size_t extra) {
    if (z->size + extra <= z->cap) return 0;
    size_t cap = z->cap ? z->cap : 1 << 20;
    while (cap < z->size + extra) cap *= 2;
    uint8_t *grown = realloc(z->data, cap);
    if (!grown) return -1;
    z->data = grown;
    z->cap = cap;
    return 0;
}

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }

static int zip_add(Zip *z, const char *name, const uint8_t *bytes, size_t size) {
    if (z->count >= 8 || size > 0xffffffffu) return -1;
    size_t bound = compressBound((uLong)size), name_len = strlen(name);
    if (zip_reserve(z, 30 + name_len + bound)) return -1;
    uint8_t *header = z->data + z->size, *body = header + 30 + name_len;
    z_stream s = {0};
    if (deflateInit2(&s, 1, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return -1;
    s.next_in = (Bytef *)bytes;
    s.avail_in = (uInt)size;
    s.next_out = body;
    s.avail_out = (uInt)bound;
    int rc = deflate(&s, Z_FINISH);
    uint32_t compressed = (uint32_t)s.total_out;
    deflateEnd(&s);
    if (rc != Z_STREAM_END) return -1;
    uint32_t crc = (uint32_t)crc32(0, bytes, (uInt)size);
    memset(header, 0, 30);
    memcpy(header, "PK\x03\x04", 4);
    put16(header + 4, 20);
    put16(header + 6, 0);
    put16(header + 8, 8);
    put16(header + 10, z->dos_time);
    put16(header + 12, z->dos_date);
    put32(header + 14, crc);
    put32(header + 18, compressed);
    put32(header + 22, (uint32_t)size);
    put16(header + 26, (unsigned)name_len);
    memcpy(header + 30, name, name_len);
    snprintf(z->entry[z->count].name, sizeof z->entry[0].name, "%s", name);
    z->entry[z->count].crc = crc;
    z->entry[z->count].csize = compressed;
    z->entry[z->count].usize = (uint32_t)size;
    z->entry[z->count].offset = (uint32_t)z->size;
    ++z->count;
    z->size += 30 + name_len + compressed;
    return 0;
}

static int zip_finish(Zip *z) {
    size_t dir_start = z->size;
    for (int i = 0; i < z->count; ++i) {
        size_t name_len = strlen(z->entry[i].name);
        if (zip_reserve(z, 46 + name_len + 22)) return -1;
        uint8_t *p = z->data + z->size;
        memset(p, 0, 46);
        memcpy(p, "PK\x01\x02", 4);
        put16(p + 4, 20);
        put16(p + 6, 20);
        put16(p + 10, 8);
        put16(p + 12, z->dos_time);
        put16(p + 14, z->dos_date);
        put32(p + 16, z->entry[i].crc);
        put32(p + 20, z->entry[i].csize);
        put32(p + 24, z->entry[i].usize);
        put16(p + 28, (unsigned)name_len);
        put32(p + 42, z->entry[i].offset);
        memcpy(p + 46, z->entry[i].name, name_len);
        z->size += 46 + name_len;
    }
    size_t dir_size = z->size - dir_start;
    uint8_t *p = z->data + z->size;
    memset(p, 0, 22);
    memcpy(p, "PK\x05\x06", 4);
    put16(p + 8, (unsigned)z->count);
    put16(p + 10, (unsigned)z->count);
    put32(p + 12, (uint32_t)dir_size);
    put32(p + 16, (uint32_t)dir_start);
    z->size += 22;
    return 0;
}

// ---------------------------------------------------------------- describe.json y config

// Como la representación más corta de Python (round-trip), con ".0" si es entero.
static void py_float(char *out, size_t size, double value) {
    double magnitude = fabs(value);
    if (magnitude == 0 || (magnitude >= 1e-4 && magnitude < 1e16)) {   // notación decimal, como Python
        for (int decimals = 0; decimals <= 20; ++decimals) {
            snprintf(out, size, "%.*f", decimals, value);
            if (strtod(out, NULL) == value) break;
        }
    } else {
        for (int precision = 1; precision <= 17; ++precision) {
            snprintf(out, size, "%.*g", precision, value);
            if (strtod(out, NULL) == value) break;
        }
    }
    if (!strpbrk(out, ".eEn")) strncat(out, ".0", size - strlen(out) - 1);
}

static int describe_text(const InkNativeJob *job, char *out, size_t size) {
    char x[40], y[40], z[40], speed[40];
    py_float(x, sizeof x, (double)(float)job->start_x);
    py_float(y, sizeof y, (double)(float)job->start_y);
    py_float(z, sizeof z, (double)(float)job->z);
    py_float(speed, sizeof speed, job->speed);
    return snprintf(out, size,
        "{\n    \"imageSize\": {\n        \"height\": %d,\n        \"width\": %d\n    },\n"
        "    \"startPosition\": {\n        \"v\": 0.0,\n        \"x\": %s,\n        \"y\": %s,\n        \"z\": %s\n    },\n"
        "    \"workSpeed\": %s,\n    \"xDpi\": 1200,\n    \"yDpi\": 1200,\n    \"cap\": false,\n    \"uncap\": false,\n"
        "    \"preInkjet\": %s\n}", job->h, job->w, x, y, z, speed, job->pre_inkjet ? "true" : "false");
}

int ink_native_build_zip(const InkNativeJob *job, int (*tick)(void *), void *context, int *aborted,
                         uint8_t **zip, size_t *zip_size, char err[INK_ERRLEN]) {
    static const char *const names[4] = {"C", "M", "Y", "K"};
    *zip = NULL;
    *zip_size = 0;
    int dummy = 0;
    if (!aborted) aborted = &dummy;
    *aborted = 0;
    if (!job || !job->rgb || job->w < 64 || job->h < 64 || job->w > 40000 || job->h > 40000 || !job->sdk_b64 ||
        !(job->density > 0 && job->density <= 1))
        return fail(err, "Faltan datos para generar la impresión.");
    size_t lb = (size_t)((job->w + 31) / 32) * 4;
    int passes = (job->h + BAND - 1) / BAND + 3;
    size_t plane = (size_t)passes * NOZZLES * lb;
    char info[260];
    if (ink_native_info(job->sdk_b64, job->mask, info, err)) return -1;
    uint8_t *dst[4] = {0}, *uni = NULL, *maskbuf = NULL;
    char *action = NULL, *blank = NULL, *config = NULL;
    Zip z = {0};
    int rc = -1;
    for (int c = 0; c < 4; ++c) {
        dst[c] = calloc(plane, 1);
        if (!dst[c]) { fail(err, "No hay memoria suficiente para los datos de tinta."); goto done; }
    }
    int result = halftone_place(job, lb, passes, dst, tick, context, aborted);
    if (result == -2) { fail(err, "Generación detenida."); goto done; }
    if (result) { fail(err, "No hay memoria suficiente para los datos de tinta."); goto done; }
    uni = malloc(plane);
    if (!uni) { fail(err, "No hay memoria suficiente para los datos de tinta."); goto done; }
    for (size_t i = 0; i < plane; ++i) uni[i] = dst[0][i] | dst[1][i] | dst[2][i] | dst[3][i];
    action = ink_native_action(uni, lb, (size_t)passes * NOZZLES);
    blank = ink_native_blank(uni, lb, plane);
    if (!action || !blank) { fail(err, "No hay memoria suficiente para los datos de tinta."); goto done; }
    size_t action_len = strlen(action) + 2, config_cap = strlen(blank) + 400;
    char *action_file = malloc(action_len + 1);
    config = malloc(config_cap);
    if (!action_file || !config) { free(action_file); fail(err, "No hay memoria suficiente para los datos de tinta."); goto done; }
    snprintf(action_file, action_len + 1, "%s\r\n", action);
    free(action);
    action = action_file;
    int config_len = snprintf(config, config_cap, "iWidth:%d\r\niHeight:%d\r\nimageQuality:4\r\ndpi:1200\r\ninfo:%s\r\nblank:%s\r\n",
                              job->w, job->h, info, blank);
    char describe[600];
    int describe_len = describe_text(job, describe, sizeof describe);
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    z.dos_time = (uint16_t)(tm.tm_hour << 11 | tm.tm_min << 5 | tm.tm_sec / 2);
    z.dos_date = (uint16_t)((tm.tm_year - 80) << 9 | (tm.tm_mon + 1) << 5 | tm.tm_mday);
    // Máscara por trabajo: cada palabra de 32 bits se combina con XOR (little-endian), igual en los cuatro canales.
    uint8_t mb[4] = {(uint8_t)job->mask, (uint8_t)(job->mask >> 8), (uint8_t)(job->mask >> 16), (uint8_t)(job->mask >> 24)};
    maskbuf = NULL;
    for (int c = 0; c < 4; ++c)
        for (size_t i = 0; i < plane; ++i) dst[c][i] ^= mb[i & 3];
    if (zip_add(&z, "describe.json", (const uint8_t *)describe, (size_t)describe_len)) goto zipfail;
    static const int order[4] = {0, 3, 1, 2};   // C, K, M, Y: orden alfabético del original
    for (int i = 0; i < 4; ++i) {
        char name[40];
        snprintf(name, sizeof name, "ink_print/%s_Dst.bin", names[order[i]]);
        if (zip_add(&z, name, dst[order[i]], plane)) goto zipfail;
        free(dst[order[i]]);
        dst[order[i]] = NULL;
        if (tick && (*aborted = tick(context)) != 0) { fail(err, "Generación detenida."); goto done; }
    }
    if (zip_add(&z, "ink_print/action", (const uint8_t *)action, action_len)) goto zipfail;
    if (zip_add(&z, "ink_print/config", (const uint8_t *)config, (size_t)config_len)) goto zipfail;
    if (zip_finish(&z)) goto zipfail;
    *zip = z.data;
    *zip_size = z.size;
    z.data = NULL;
    rc = 0;
    goto done;
zipfail:
    fail(err, "No pude empaquetar los datos de tinta.");
done:
    for (int c = 0; c < 4; ++c) free(dst[c]);
    free(uni);
    free(maskbuf);
    free(action);
    free(blank);
    free(config);
    free(z.data);
    return rc;
}

// ---------------------------------------------------------------- PNG → RGB remuestreado

typedef struct { int first, count; float *weight; } Taps;

static Taps *build_taps(int src, int dst) {
    Taps *taps = calloc((size_t)dst, sizeof *taps);
    if (!taps) return NULL;
    double scale = (double)src / dst;
    for (int i = 0; i < dst; ++i) {
        if (scale > 1) {                       // reducir: promedio por área
            double a = i * scale, b = (i + 1) * scale;
            int first = (int)floor(a), last = (int)ceil(b) - 1;
            if (last >= src) last = src - 1;
            taps[i].first = first;
            taps[i].count = last - first + 1;
            taps[i].weight = malloc((size_t)taps[i].count * sizeof(float));
            if (!taps[i].weight) return NULL;
            double total = 0;
            for (int j = 0; j < taps[i].count; ++j) {
                double lo = fmax(a, first + j), hi = fmin(b, first + j + 1);
                taps[i].weight[j] = (float)fmax(hi - lo, 0);
                total += taps[i].weight[j];
            }
            for (int j = 0; j < taps[i].count; ++j) taps[i].weight[j] = (float)(taps[i].weight[j] / total);
        } else {                               // ampliar: bilineal
            double center = (i + 0.5) * scale - 0.5;
            int first = (int)floor(center);
            double t = center - first;
            int a = first < 0 ? 0 : first, b = first + 1 >= src ? src - 1 : first + 1;
            if (a >= src) a = src - 1;
            taps[i].first = a;
            taps[i].count = b - a + 1;
            taps[i].weight = malloc(2 * sizeof(float));
            if (!taps[i].weight) return NULL;
            if (taps[i].count == 1) taps[i].weight[0] = 1;
            else { taps[i].weight[0] = (float)(1 - t); taps[i].weight[1] = (float)t; }
        }
    }
    return taps;
}

static void free_taps(Taps *taps, int n) {
    if (!taps) return;
    for (int i = 0; i < n; ++i) free(taps[i].weight);
    free(taps);
}

uint8_t *ink_native_png_to_rgb(const uint8_t *bytes, size_t size, int w, int h, char err[INK_ERRLEN]) {
    png_image image = {.version = PNG_IMAGE_VERSION};
    if (!bytes || !png_image_begin_read_from_memory(&image, bytes, size)) {
        fail(err, "No pude leer la imagen de color.");
        return NULL;
    }
    image.format = PNG_FORMAT_RGB;
    if (image.width < 1 || image.height < 1 || image.width > 40000 || image.height > 40000) {
        png_image_free(&image);
        fail(err, "La imagen de color tiene un tamaño no válido.");
        return NULL;
    }
    int sw = (int)image.width, sh = (int)image.height;
    uint8_t *source = malloc((size_t)sw * sh * 3);
    png_color background = {255, 255, 255};
    if (!source || !png_image_finish_read(&image, &background, source, 0, NULL)) {
        free(source);
        png_image_free(&image);
        fail(err, "No pude decodificar la imagen de color.");
        return NULL;
    }
    png_image_free(&image);
    Taps *tx = build_taps(sw, w), *ty = build_taps(sh, h);
    float *mid = malloc((size_t)w * sh * 3 * sizeof(float));
    uint8_t *out = malloc((size_t)w * h * 3);
    if (!tx || !ty || !mid || !out) {
        free_taps(tx, w); free_taps(ty, h); free(mid); free(out); free(source);
        fail(err, "No hay memoria suficiente para la imagen de color.");
        return NULL;
    }
    for (int y = 0; y < sh; ++y)
        for (int x = 0; x < w; ++x) {
            float acc[3] = {0, 0, 0};
            for (int j = 0; j < tx[x].count; ++j) {
                const uint8_t *p = source + ((size_t)y * sw + tx[x].first + j) * 3;
                for (int c = 0; c < 3; ++c) acc[c] += p[c] * tx[x].weight[j];
            }
            for (int c = 0; c < 3; ++c) mid[((size_t)y * w + x) * 3 + c] = acc[c];
        }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                float acc = 0;
                for (int j = 0; j < ty[y].count; ++j) acc += mid[((size_t)(ty[y].first + j) * w + x) * 3 + c] * ty[y].weight[j];
                out[((size_t)y * w + x) * 3 + c] = (uint8_t)fminf(fmaxf(acc + 0.5f, 0), 255);
            }
    free_taps(tx, w); free_taps(ty, h); free(mid); free(source);
    return out;
}
