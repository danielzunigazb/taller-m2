#!/usr/bin/env python3
"""Ayudante de pruebas: imita oracle/ink_job.py sin Wine. Escribe un zip mínimo y, si FAKE_INK_REPORT existe,
anota con qué argumentos y entorno lo llamaron."""
import json, os, sys, time, zipfile
image, x, y, w, h, out = sys.argv[1], *map(float, sys.argv[2:6]), sys.argv[6]
key = open(os.environ["INK_SDK_FILE"]).read()
assert os.path.getsize(image) > 0
time.sleep(float(os.environ.get("FAKE_INK_SLEEP", "0")))
if os.environ.get("FAKE_INK_FAIL"):
    print("fallo simulado del generador"); sys.exit(3)
with zipfile.ZipFile(out, "w") as z:
    z.writestr("describe.json", json.dumps({"simulado": True}))
    z.writestr("ink_print/C_Dst.bin", os.urandom(4096))
rep = os.environ.get("FAKE_INK_REPORT")
if rep:
    json.dump({"x": x, "y": y, "w": w, "h": h, "z": os.environ["INK_Z"], "off_x": os.environ["OFF_X"], "off_y": os.environ["OFF_Y"], "scale": os.environ["INK_SCALE"], "key": key}, open(rep, "w"))
print("paquete simulado")
