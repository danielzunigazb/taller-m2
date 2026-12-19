// rectify_demo foto.jpg salida.png : rectifica la foto a vista cenital y dibuja encima el material detectado
#include "../src/camera.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <turbojpeg.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../third_party/stb_image_write.h"
static void line(uint8_t *im, int w, int h, double x0, double y0, double x1, double y1, int r, int g, int b) {
    int n = (int)(hypot(x1 - x0, y1 - y0)) + 1;
    for (int i = 0; i <= n; i++) {
        int x = (int)(x0 + (x1 - x0) * i / n), y = (int)(y0 + (y1 - y0) * i / n);
        for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
            int xx = x + dx, yy = y + dy; if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
            uint8_t *p = im + ((size_t)yy * w + xx) * 4; p[0] = r; p[1] = g; p[2] = b; p[3] = 255;
        }
    }
}
int main(int c, char **v) {
    if (c < 3) return 2;
    FILE *f = fopen(v[1], "rb"); if (!f) return 1;
    fseek(f, 0, SEEK_END); size_t n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *jpg = malloc(n); if (fread(jpg, 1, n, f) != n) return 1; fclose(f);
    tjhandle tj = tj3Init(TJINIT_DECOMPRESS); tj3DecompressHeader(tj, jpg, n);
    int W = tj3Get(tj, TJPARAM_JPEGWIDTH), H = tj3Get(tj, TJPARAM_JPEGHEIGHT);
    uint8_t *rgba = malloc((size_t)W * H * 4); tj3Decompress8(tj, jpg, n, rgba, W * 4, TJPF_RGBA);
    CamModel m; cam_default_model(&m);
    const double k = 2.5; int ow = (int)(432 * k), oh = (int)(339 * k);
    uint8_t *out = malloc((size_t)ow * oh * 4);
    cam_rectify(&m, rgba, W, H, out, ow, oh, k);
    Material mat; char e[160];
    if (cam_detect_material(&m, jpg, n, 4.0, &mat, e, sizeof e) == 0) {
        double t = mat.angle * M_PI / 180, cs = cos(t), sn = sin(t), hw = mat.w / 2, hh = mat.h / 2;
        double cx[5] = {-hw, hw, hw, -hw, -hw}, cy[5] = {-hh, -hh, hh, hh, -hh};
        for (int i = 0; i < 4; i++) line(out, ow, oh, (mat.cx + cx[i] * cs - cy[i] * sn) * k, (mat.cy + cx[i] * sn + cy[i] * cs) * k,
                                         (mat.cx + cx[i + 1] * cs - cy[i + 1] * sn) * k, (mat.cy + cx[i + 1] * sn + cy[i + 1] * cs) * k, 255, 210, 0);
        double rw = mat.rw / 2, rh = mat.rh / 2, rx[5] = {-rw, rw, rw, -rw, -rw}, ry[5] = {-rh, -rh, rh, rh, -rh};
        for (int i = 0; i < 4; i++) line(out, ow, oh, (mat.rx + rx[i] * cs - ry[i] * sn) * k, (mat.ry + rx[i] * sn + ry[i] * cs) * k,
                                         (mat.rx + rx[i + 1] * cs - ry[i + 1] * sn) * k, (mat.ry + rx[i + 1] * sn + ry[i + 1] * cs) * k, 40, 220, 80);
        printf("material %.1f x %.1f  limpio %.1f x %.1f\n", mat.w, mat.h, mat.rw, mat.rh);
    } else printf("sin material: %s\n", e);
    stbi_write_png(v[2], ow, oh, 4, out, ow * 4);
    return 0;
}
