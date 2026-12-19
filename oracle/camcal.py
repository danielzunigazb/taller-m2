#!/usr/bin/env python3
"""Calibración píxel<->mm de la cámara 'far' del M2.

Usa los parámetros de lente que entrega la propia máquina (/v1/platform/camera/calibration/params,
modelo racional de OpenCV) para corregir la distorsión de los puntos, y un círculo de corte de
posición conocida (r=36.5 mm centrado en 216,170) para fijar escala y origen en la mesa.
"""
import json, math, sys
import numpy as np
from PIL import Image

K = dict(cx=1262.6651611328125, cy=994.6060180664063, fx=894.4210205078125, fy=894.403076171875,
         k1=0.4394034147262573, k2=0.023649174720048904, k3=8.2811588072218e-05,
         k4=0.7148724794387817, k5=0.08760623633861542, k6=0.0012984124477952719,
         p1=-3.7332947613322176e-06, p2=-5.2541508921422064e-05)

def undistort_pts(uv):
    """píxeles de la imagen -> coordenadas normalizadas sin distorsión (iterativo)."""
    uv = np.asarray(uv, dtype=float)
    xd = (uv[:, 0] - K["cx"]) / K["fx"]
    yd = (uv[:, 1] - K["cy"]) / K["fy"]
    x, y = xd.copy(), yd.copy()
    for _ in range(40):
        r2 = x * x + y * y
        num = 1 + K["k1"] * r2 + K["k2"] * r2 ** 2 + K["k3"] * r2 ** 3
        den = 1 + K["k4"] * r2 + K["k5"] * r2 ** 2 + K["k6"] * r2 ** 3
        rad = num / den
        dx = 2 * K["p1"] * x * y + K["p2"] * (r2 + 2 * x * x)
        dy = K["p1"] * (r2 + 2 * y * y) + 2 * K["p2"] * x * y
        x = (xd - dx) / rad
        y = (yd - dy) / rad
    return np.stack([x, y], axis=1)

def fit_circle(p):
    """ajuste algebraico de círculo (mínimos cuadrados)."""
    A = np.c_[2 * p[:, 0], 2 * p[:, 1], np.ones(len(p))]
    b = (p ** 2).sum(1)
    c, *_ = np.linalg.lstsq(A, b, rcond=None)
    r = math.sqrt(c[2] + c[0] ** 2 + c[1] ** 2)
    return c[0], c[1], r

def ransac_circle(p, iters=300, tol=0.004):
    rng = np.random.default_rng(1)
    best, bestn = None, 0
    for _ in range(iters):
        s = p[rng.choice(len(p), 3, replace=False)]
        try:
            cx, cy, r = fit_circle(s)
        except Exception:
            continue
        d = np.abs(np.hypot(p[:, 0] - cx, p[:, 1] - cy) - r)
        n = int((d < tol).sum())
        if n > bestn:
            best, bestn = (cx, cy, r), n
    cx, cy, r = best
    d = np.abs(np.hypot(p[:, 0] - cx, p[:, 1] - cy) - r)
    return fit_circle(p[d < tol]), int((d < tol).sum())

def kerf_points(path, guess=(1244, 1056), rad_px=215, band=60):
    im = np.asarray(Image.open(path).convert("L"), dtype=float)
    h, w = im.shape
    yy, xx = np.mgrid[0:h, 0:w]
    rr = np.hypot(xx - guess[0], yy - guess[1])
    ring = (rr > rad_px - band) & (rr < rad_px + band)
    ref = np.median(im[ring])            # el cartón es claro: el surco es mucho más oscuro
    mask = ring & (im < ref * 0.55)
    return np.c_[xx[mask], yy[mask]].astype(float), ref

def calibrate(path):
    pts, ref = kerf_points(path)
    u = undistort_pts(pts)
    (cx, cy, r), n = ransac_circle(u)
    scale = r / 36.5          # unidades normalizadas por mm
    return dict(u0=cx, v0=cy, scale=scale, inliers=n, total=len(u), ref=ref)

def px_to_mm(uv, cal, origin=(216.0, 170.0)):
    u = undistort_pts(uv)
    return np.c_[(u[:, 0] - cal["u0"]) / cal["scale"] + origin[0], (u[:, 1] - cal["v0"]) / cal["scale"] + origin[1]]

if __name__ == "__main__":
    path = sys.argv[1]
    cal = calibrate(path)
    print("calibración:", {k: (round(v, 6) if isinstance(v, float) else v) for k, v in cal.items()})
    json.dump(cal, open(sys.argv[2], "w")) if len(sys.argv) > 2 else None
    # validación: las 4 marcas circulares de las esquinas de la mesa (posiciones aproximadas en la foto, 2592x1944)
    fid = np.array([[600, 145], [1335, 145], [585, 1340], [1350, 1340]], dtype=float) * (2592 / 2000)
    print("marcas de esquina en mm (aprox.):")
    for p, q in zip(fid, px_to_mm(fid, cal)):
        print("  px(%4.0f,%4.0f) -> (%.1f, %.1f) mm" % (p[0], p[1], q[0], q[1]))
