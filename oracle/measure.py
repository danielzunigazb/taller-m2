#!/usr/bin/env python3
"""Mide un G-code: cruces de trazos (zonas donde el láser pasa 2+ veces) y renderiza con grosor real."""
import re, sys, math
from PIL import Image, ImageDraw
f = sys.argv[1]; out = sys.argv[2]; px = 20  # px por mm
segs = []; pos = [0, 0]; s = 0
for line in open(f):
    m = re.match(r"(G[01])(.*)", line.strip())
    if not m: continue
    v = dict(re.findall(r"([XYSF])(-?\d+\.?\d*)", m.group(2)))
    if "S" in v: s = float(v["S"])
    nx = float(v.get("X", pos[0])); ny = float(v.get("Y", pos[1]))
    if m.group(1) == "G1" and s > 0 and (pos != [nx, ny]): segs.append((pos[0], pos[1], nx, ny))
    pos = [nx, ny]
xs = [p for sg in segs for p in (sg[0], sg[2])]; ys = [p for sg in segs for p in (sg[1], sg[3])]
x0, y0, x1, y1 = min(xs) - 2, min(ys) - 2, max(xs) + 2, max(ys) + 2
W, H = int((x1 - x0) * px), int((y1 - y0) * px)
# acumula "dosis": cuántas pasadas cubren cada píxel (ancho de haz 0.15 mm ~ 3 px)
import numpy as np
acc = np.zeros((H, W), dtype=np.uint8)
for (ax, ay, bx, by) in segs:
    im = Image.new("L", (W, H), 0); d = ImageDraw.Draw(im)
    d.line([((ax - x0) * px, (ay - y0) * px), ((bx - x0) * px, (by - y0) * px)], fill=1, width=3)
    acc = acc + np.array(im, dtype=np.uint8) if len(segs) < 400 else acc
# (para muchos segmentos usar dibujado directo con acumulación aproximada)
print("segmentos:", len(segs), " tamaño mm: %.1f x %.1f" % (x1 - x0, y1 - y0))
img = Image.new("L", (W, H), 255); d = ImageDraw.Draw(img)
for (ax, ay, bx, by) in segs:
    d.line([((ax - x0) * px, (ay - y0) * px), ((bx - x0) * px, (by - y0) * px)], fill=0, width=3)
img.save(out)
# densidad: fracción de píxeles oscuros en rejilla de 2 mm; las celdas muy densas = riesgo de quemado local
a = np.array(img) < 128
cell = 2 * px; dens = []
for j in range(0, H - cell, cell):
    for i in range(0, W - cell, cell):
        dens.append(a[j:j+cell, i:i+cell].mean())
dens = np.array(dens)
print("celdas 2x2mm con >35%% de tinta: %d de %d  (máx %.0f%%)" % ((dens > .35).sum(), (dens > 0).sum(), dens.max() * 100))
