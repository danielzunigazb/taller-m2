#!/usr/bin/env python3
"""Genera con el oráculo (Wine) el paquete de impresión de tinta HANYIN para una imagen. Solo cálculo; no toca la máquina.
Uso: ink_gen.py <dir-en-work> <x_mm> <y_mm> <ancho_mm> <alto_mm> <z> <sdk_base64_file>"""
import json, subprocess, sys, os
here = os.path.dirname(os.path.abspath(__file__))
job, x, y, w, h, z, sdkf = sys.argv[1], *map(float, sys.argv[2:7]), sys.argv[7]
d = os.path.join(here, "work", job)
win = lambda p: "Z:" + p.replace("/", "\\")
img = "cal.png"
eid = "cal"
el = {"id": eid, "img_path": win(os.path.join(d, img)), "output_cmyk_path": win(os.path.join(d, "output", eid, "ink_print")),
      "output_json_path": win(os.path.join(d, "output", eid, "describe.json")), "speed": float(os.environ.get("INK_SPEED","300")), "width": w, "height": h,
      "origin_x": x, "origin_y": y, "Density": 10, "saturation": 0, "quality": 2, "widthDpi": 1200, "heightDpi": 1200, "dpi": 1200,
      "calibrationScheme": 1, "calibrationMode": 1, "start_x": max(x - float(os.environ.get("OFF_X","0")), 0), "start_y": max(y + h - float(os.environ.get("OFF_Y","0")), 0), "offset_x": float(os.environ.get("OFF_X","0")), "offset_y": float(os.environ.get("OFF_Y","0")),
      "z_value": z, "v_value": 0}
xcm = {"elements": [el], "sdk_base64_str": open(sdkf).read().strip(), "autoCoverSwitch": False, "whiteThreshold": 252}
os.makedirs(os.path.join(d, "output", eid, "ink_print"), exist_ok=True)
json.dump(xcm, open(os.path.join(d, "xcm.json"), "w"))
body = {"pluginName": "js", "functionName": "JetFourHanyin", "inputJson": json.dumps({"inputJsonPath": win(os.path.join(d, "xcm.json"))})}
r = subprocess.run([os.path.join(here, "oracle.sh"), "/api/v1/invoke", json.dumps(body)], capture_output=True, text=True, timeout=600)
print(r.stdout.strip()[:3000]); print(r.stderr.strip()[:1500])
