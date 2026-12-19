#!/usr/bin/env python3
"""Invoca path_planning.genGCodeSync en el oráculo (Wine) para un directorio de trabajo.
Uso: gen.py <dir-relativo-a-oracle/work> [funcion]   (el dir debe contener manifest.json)"""
import json, subprocess, sys, os

here = os.path.dirname(os.path.abspath(__file__))
job = sys.argv[1]
func = sys.argv[2] if len(sys.argv) > 2 else "genGCodeSync"
win = "Z:" + os.path.join(here, "work", job).replace("/", "\\") + "\\"
inp = {"dir": win, "dst": win + "out.gcode", "manifest": "manifest.json"}
body = {"pluginName": "path_planning", "functionName": func, "inputJson": json.dumps(inp)}
r = subprocess.run([os.path.join(here, "oracle.sh"), "/api/v1/invoke", json.dumps(body)],
                   capture_output=True, text=True, timeout=170)
print(r.stdout.strip()[:3000])
out = os.path.join(here, "work", job, "out.gcode")
if os.path.exists(out):
    print("--- out.gcode (%d bytes) ---" % os.path.getsize(out))
    print(open(out, errors="replace").read()[:4000])
