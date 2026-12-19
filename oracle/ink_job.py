#!/usr/bin/env python3
"""Genera un paquete de impresión de tinta para el M2 (cabezal HANYIN) con la calibración medida.
Uso: ink_job.py imagen.png x_mm y_mm ancho_mm alto_mm salida.zip
 (x,y = esquina superior izquierda del resultado deseado; ancho/alto = tamaño final real en la mesa)
Solo cálculo (generador real bajo Wine); no toca la máquina. Subir con: xtool ink-upload salida.zip"""
import json, os, subprocess, sys, shutil, zipfile
here = os.path.dirname(os.path.abspath(__file__))
cal = json.load(open(os.path.join(here, "..", "estudio", "tinta", "calibracion_m2.json")))
img, x, y, w, h, out = sys.argv[1], *map(float, sys.argv[2:6]), sys.argv[6]
k = float(os.environ.get("INK_SCALE", cal["factor_correccion_escala"]))
# la impresión sale 1/k más pequeña: se pide k veces más grande, conservando el centro
W, H = w * k, h * k
X, Y = x - (W - w) / 2, y - (H - h) / 2
job = "inkjob"
d = os.path.join(here, "work", job)
shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
px_w, px_h = round(W / 25.4 * 1200), round(H / 25.4 * 1200)
subprocess.run(["magick", img, "-background", "white", "-alpha", "remove", "-alpha", "off", "-depth", "8", "-resize", "%dx%d!" % (px_w, px_h), "PNG24:" + os.path.join(d, "cal.png")], check=True)
sdk = os.path.join(d, "sdk.b64")
# La clave del cabezal puede venir ya leída (INK_SDK_FILE, como hace la web); si no, se pide a la máquina.
src = os.environ.get("INK_SDK_FILE")
if src:
    shutil.copyfile(src, sdk)
else:
    r = subprocess.run([os.path.join(here, "..", "xtool", "build", "xtool"), "raw", "GET", "/v1/project/inkjet/params", "--data", '{"keys":""}'], capture_output=True, text=True)
    import re
    m = re.search(r'"params":\s*"([^"]+)"', r.stdout)
    if not m: sys.exit("no se pudo leer la clave del cabezal (¿máquina conectada?)")
    open(sdk, "w").write(m.group(1))
env = dict(os.environ, INK_SPEED=os.environ.get("INK_SPEED", str(cal["velocidad_mm_s"])), OFF_X=os.environ.get("OFF_X", str(cal["desfase_total_mm"]["x"])), OFF_Y=os.environ.get("OFF_Y", str(cal["desfase_total_mm"]["y"])))
r = subprocess.run([sys.executable, os.path.join(here, "ink_gen.py"), job, str(X), str(Y), str(W), str(H), os.environ.get("INK_Z", str(cal["z_impresion_mm"])), sdk], capture_output=True, text=True, env=env)
print(r.stdout.strip().splitlines()[0] if r.stdout.strip() else r.stderr[:500])
od = os.path.join(d, "output", "cal"); p = os.path.join(od, "describe.json"); m = json.load(open(p))
m.update({"cap": False, "uncap": False, "preInkjet": bool(cal["pre_expulsion"])}); json.dump(m, open(p, "w"), indent=4)
if os.path.exists(out): os.remove(out)
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=1) as z:
    for root, _, files in os.walk(od):
        for f in sorted(files):
            full = os.path.join(root, f); z.write(full, os.path.relpath(full, od))
print("paquete:", out, os.path.getsize(out), "bytes | start (%.2f, %.2f) z %.1f velocidad %s" % (m["startPosition"]["x"], m["startPosition"]["y"], m["startPosition"]["z"], m["workSpeed"]))
