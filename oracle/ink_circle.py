#!/usr/bin/env python3
"""Mide el círculo de calibración impreso: compara dos fotos rectificadas (antes/después, misma luz) y ajusta un círculo.
Uso: ink_circle.py antes_rect.png despues_rect.png [cx_esp cy_esp]   (rectificadas a 2,5 px/mm)
Imprime centro y radio en mm de la mesa."""
import sys, numpy as np
from PIL import Image
from scipy import ndimage as ndi
s = 2.5
a = ndi.gaussian_filter(np.array(Image.open(sys.argv[1]).convert("L")).astype(float), 1.0)
b = ndi.gaussian_filter(np.array(Image.open(sys.argv[2]).convert("L")).astype(float), 1.0)
r = (slice(200, 600), slice(300, 800)); b = b * (np.median(a[r]) / np.median(b[r]))
d = a - b
ex = float(sys.argv[3]) if len(sys.argv) > 3 else 212.5; ey = float(sys.argv[4]) if len(sys.argv) > 4 else 142.5
# región de búsqueda amplia alrededor de lo esperado (±45 mm)
x0, x1, y0, y1 = int((ex - 45) * s), int((ex + 45) * s), int((ey - 40) * s), int((ey + 40) * s)
sub = d[y0:y1, x0:x1]; th = np.percentile(sub, 97)
ys, xs = np.nonzero(sub > th); X = (xs + x0) / s; Y = (ys + y0) / s
def fit(X, Y):
    A = np.c_[2 * X, 2 * Y, np.ones_like(X)]; c, *_ = np.linalg.lstsq(A, X**2 + Y**2, rcond=None)
    return c[0], c[1], np.sqrt(c[2] + c[0]**2 + c[1]**2)
cx, cy, R = fit(X, Y)
for _ in range(8):
    res = np.abs(np.hypot(X - cx, Y - cy) - R); keep = res < np.percentile(res, 65) + 0.4
    X, Y = X[keep], Y[keep]; cx, cy, R = fit(X, Y)
res = np.abs(np.hypot(X - cx, Y - cy) - R)
print("círculo: centro (%.2f, %.2f) mm, radio %.2f mm, puntos %d, residuo medio %.2f mm" % (cx, cy, R, len(X), res.mean()))
print("esperado (%.2f, %.2f): desviación dx=%+.2f dy=%+.2f mm" % (ex, ey, cx - ex, cy - ey))
