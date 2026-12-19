#!/usr/bin/env python3
"""Mide el cartón sobre la mesa (foto 'far' + calibración) y calcula el rectángulo limpio inscrito.
Uso: measure_card.py foto.jpg calibracion.json margen_mm salida_prefijo
Escribe <prefijo>.json con el rectángulo (centro, ancho, alto, ángulo) y <prefijo>.png con una superposición."""
import json, math, sys
import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage
sys.path.insert(0, __file__.rsplit("/", 1)[0])
from camcal import undistort_pts, px_to_mm

photo, calf, margin, out = sys.argv[1], sys.argv[2], float(sys.argv[3]), sys.argv[4]
cal = json.load(open(calf))
im = Image.open(photo).convert("L")
a = np.asarray(im, dtype=float)
h, w = a.shape

# el cartón es claro sobre la rejilla negra; se busca en la zona central de la mesa
roi = np.zeros_like(a, dtype=bool)
roi[450:1500, 260:2350] = True
thr = 0.5 * (np.percentile(a[roi], 20) + np.percentile(a[roi], 95))
mask = (a > thr) & roi
mask = ndimage.binary_opening(mask, iterations=3)
lab, n = ndimage.label(mask)
sizes = ndimage.sum(mask, lab, range(1, n + 1))
k = 1 + int(np.argmax(sizes))
card = lab == k
card = ndimage.binary_fill_holes(card)
print("umbral %.0f, área del cartón: %d px (%.1f %% de la zona)" % (thr, card.sum(), 100 * card.sum() / roi.sum()))

# contorno (píxeles del borde) -> mm
edge = card & ~ndimage.binary_erosion(card, iterations=2)
ys, xs = np.nonzero(edge)
pts_px = np.c_[xs, ys].astype(float)
mm = px_to_mm(pts_px, cal)
cx, cy = mm.mean(0)
# orientación por PCA del contorno completo (el cartón es casi un rectángulo)
c = mm - [cx, cy]
best = None
for ang in np.linspace(-6, 6, 241):
    t = math.radians(ang)
    R = np.array([[math.cos(t), math.sin(t)], [-math.sin(t), math.cos(t)]])
    q = c @ R.T
    area = (q[:, 0].max() - q[:, 0].min()) * (q[:, 1].max() - q[:, 1].min())
    if best is None or area < best[0]:
        best = (area, ang)
theta = best[1]
t = math.radians(theta)
R = np.array([[math.cos(t), math.sin(t)], [-math.sin(t), math.cos(t)]])
q = c @ R.T                                    # coordenadas en el marco del cartón
W0, H0 = q[:, 0].max() - q[:, 0].min(), q[:, 1].max() - q[:, 1].min()
mx, my = (q[:, 0].max() + q[:, 0].min()) / 2, (q[:, 1].max() + q[:, 1].min()) / 2

# lado a lado: la posición más INTERIOR de cada borde (ignora lengüetas que sobresalen)
def inward(side):
    if side == "L": s = q[q[:, 0] < mx - 0.3 * W0]; return np.percentile(s[:, 0], 97) if len(s) else q[:, 0].min()
    if side == "R": s = q[q[:, 0] > mx + 0.3 * W0]; return np.percentile(s[:, 0], 3) if len(s) else q[:, 0].max()
    if side == "T": s = q[q[:, 1] < my - 0.3 * H0]; return np.percentile(s[:, 1], 97) if len(s) else q[:, 1].min()
    s = q[q[:, 1] > my + 0.3 * H0]; return np.percentile(s[:, 1], 3) if len(s) else q[:, 1].max()
# las esquinas pueden estar rotas: se usan los tramos centrales de cada lado
def side_edge(side):
    if side in "LR":
        sel = q[np.abs(q[:, 1] - my) < 0.30 * H0]
        s = sel[sel[:, 0] < mx] if side == "L" else sel[sel[:, 0] > mx]
        return np.percentile(s[:, 0], 90) if side == "L" else np.percentile(s[:, 0], 10)
    sel = q[np.abs(q[:, 0] - mx) < 0.35 * W0]
    s = sel[sel[:, 1] < my] if side == "T" else sel[sel[:, 1] > my]
    return np.percentile(s[:, 1], 90) if side == "T" else np.percentile(s[:, 1], 10)
Lq, Rq, Tq, Bq = side_edge("L") + margin, side_edge("R") - margin, side_edge("T") + margin, side_edge("B") - margin
rw, rh = Rq - Lq, Bq - Tq
rcx_q, rcy_q = (Lq + Rq) / 2, (Tq + Bq) / 2
back = np.array([rcx_q, rcy_q]) @ R              # centro del rectángulo en mm de máquina (invierte la rotación)
rcx, rcy = back[0] + cx, back[1] + cy
res = dict(card_w=round(W0, 1), card_h=round(H0, 1), card_center=[round(cx, 1), round(cy, 1)], card_angle=round(theta, 2),
           rect_w=round(rw, 1), rect_h=round(rh, 1), rect_center=[round(rcx, 1), round(rcy, 1)], margin=margin)
json.dump(res, open(out + ".json", "w"), indent=1)
print(json.dumps(res))

# superposición para revisar: el rectángulo sobre la foto (en píxeles, solo para mirar)
def mm_to_px(P):
    # inversa numérica de px_to_mm mediante tabla en rejilla local
    gx, gy = np.meshgrid(np.arange(0, w, 8), np.arange(0, h, 8))
    G = np.c_[gx.ravel(), gy.ravel()].astype(float)
    M = px_to_mm(G, cal)
    out = []
    for p in P:
        i = np.argmin(((M - p) ** 2).sum(1))
        out.append(tuple(G[i]))
    return out
corners_q = [(Lq, Tq), (Rq, Tq), (Rq, Bq), (Lq, Bq), (Lq, Tq)]
corners_mm = [(np.array(p) @ R)[0] + cx if False else None for p in corners_q]
cm = [tuple(np.array(p) @ R + [cx, cy]) for p in corners_q]
pp = mm_to_px(cm)
ov = Image.open(photo).convert("RGB")
d = ImageDraw.Draw(ov)
d.line(pp, fill=(255, 40, 40), width=6)
ov.crop((200, 400, 2400, 1550)).resize((1100, 575)).save(out + ".png")
