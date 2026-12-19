#!/usr/bin/env python3
"""Genera un trabajo láser para la xTool M2 (modo plano, vectorial, cabezal azul 10 W).

Arma el manifiesto con las plantillas head/tail y el encabezado de elemento que usa xTool Studio
(extraídas de su código), y llama a path_planning.genGCodeSync del oráculo (Wine, solo desarrollo).
La salida es un .gcode que se verifica con gcode_lint.py antes de enviarse.

Uso: mkjob.py <nombre> [--power 15] [--speed 50] [--cx 216] [--cy 170] [--thickness 1.0]
"""
import argparse, json, math, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
JOBS = os.path.join(HERE, "jobs")

# ------------------------------------------------------------------ diseño: mandala
def circle(cx, cy, r, n=180):
    return [[(cx + r * math.cos(2 * math.pi * i / n), cy + r * math.sin(2 * math.pi * i / n)) for i in range(n + 1)]]

def petal(cx, cy, ang, r_in, r_out, half_deg, n=40):
    """Pétalo simétrico en forma de lente, apuntando en `ang`: dos arcos de punta a punta, sin autocruces."""
    half = math.radians(half_deg)
    side1 = []
    side2 = []
    for j in range(n + 1):
        t = j / n
        r = r_in + (r_out - r_in) * t
        w = half * math.sin(math.pi * t) ** 0.85     # ancho máximo hacia la mitad, punta en ambos extremos
        side1.append((cx + r * math.cos(ang - w), cy + r * math.sin(ang - w)))
        side2.append((cx + r * math.cos(ang + w), cy + r * math.sin(ang + w)))
    return side1 + side2[::-1][1:] + [side1[0]]

def ring_of_petals(cx, cy, k, r_in, r_out, half_deg, phase_deg=0.0):
    return [petal(cx, cy, math.radians(phase_deg) + 2 * math.pi * i / k, r_in, r_out, half_deg) for i in range(k)]

def dots(cx, cy, k, r, rd):
    out = []
    for i in range(k):
        a = 2 * math.pi * i / k
        out += circle(cx + r * math.cos(a), cy + r * math.sin(a), rd, 24)
    return out

def mandala(cx, cy):
    """Flor de 3 coronas de pétalos anidados + anillos + puntos. Sin cruces entre trazos."""
    paths = []
    paths += circle(cx, cy, 34.0)                              # aro exterior
    paths += circle(cx, cy, 32.2)                              # aro fino
    paths += dots(cx, cy, 24, 30.0, 0.9)                       # 24 puntitos entre aros y pétalos
    paths += ring_of_petals(cx, cy, 24, 14.0, 28.0, 5.2)       # corona exterior: 24 pétalos
    paths += ring_of_petals(cx, cy, 24, 14.0, 22.5, 2.6)       # nervio interior de cada pétalo
    paths += ring_of_petals(cx, cy, 12, 5.0, 13.0, 8.0, 7.5)   # corona media: 12 pétalos desfasados
    paths += circle(cx, cy, 4.2)                               # centro
    paths += circle(cx, cy, 2.0)
    return paths

def cut_outline(cx, cy):
    """Contorno de corte: círculo por fuera del aro grabado (r=34), r=36.5, 2 grados por segmento."""
    return circle(cx, cy, 36.5, 360)

def length(paths):
    return sum(math.dist(p[i], p[i + 1]) for p in paths for i in range(len(p) - 1))

# ------------------------------------------------------------------ manifiesto
HEAD = ("# JS002 HEAD\n"
        "G0 X0 Y0 U0 F7200\n"
        '# WorkingInfo={"head":1}\n'      # 1 = láser azul 10 W (mapa $y del código original)
        '# WorkingInfo={"proc_mode":%(pm)s}\n'
        '# WorkingInfo={"thickness":%(thick)s}\n'
        '# WorkingInfo={"process_bbox":%(bbox)s}\n'
        '# WorkingInfo={"max_power":%(maxp)d}\n'
        '# WorkingInfo={"min_speed":%(minsp)d}')
TAIL = "# JS002 END\nG1 Z0 F1200 S0\nG1 X0 Y0 U0 F18000"

def element_head(power_pm, air_pm, cutoff, cut=False):
    # plantilla vectorHead del código original + M1001/M1002/M32 de un grabado vectorial plano, láser azul 10 W
    return ("# JS002 VECTOR HEAD\n# motion_start\n"
            "M1001 S1P0%s%d\n"           # S1 = LASER_BLUE_10W; P0; A (corte) / B (grabado) + potencia de corte*10
            "M1002 S0P%dA%d\n"           # S0 = plano; P0 = vector grabado, P1 = corte; A = bomba de aire*10
            "M32 X1000Y1000\n"
            '# blockConfig={"powerFactor": %s, "isVector": true}\n' % ("A" if cut else "B", cutoff, 1 if cut else 0, air_pm, round(power_pm / 1000, 3)))

def build(name, power_pct, speed_mms, cx, cy, thickness, cut=False):
    job = os.path.join(HERE, "work", name)
    os.makedirs(job, exist_ok=True)
    paths = cut_outline(cx, cy) if cut else mandala(cx, cy)
    xs = [p[0] for pa in paths for p in pa]; ys = [p[1] for pa in paths for p in pa]
    left, top, right, bottom = min(xs), min(ys), max(xs), max(ys)
    w, h = right - left, bottom - top
    d = " ".join("M%.3f %.3f " % pa[0] + " ".join("L%.3f %.3f" % p for p in pa[1:]) for pa in paths)
    svg = ('<svg version="1.1" xmlns="http://www.w3.org/2000/svg" viewBox="%.3f %.3f %.3f %.3f" width="%.3f" height="%.3f">'
           '<path d="%s" fill="none" stroke="black" style="vector-effect:non-scaling-stroke"/></svg>'
           % (left, top, w, h, w, h, d))
    open(os.path.join(job, "e1.svg"), "w").write(svg)

    power_pm = int(round(power_pct * 10))        # el motor espera 0..1000
    speed = int(round(speed_mms * 60))           # y velocidad en mm/min
    air = 1000 if cut else 150                   # corte: aire al 100 %; grabado: 15 % (valores por defecto del M2)
    cutoff = 150 if cut else 1                   # powerCutoffValue*10 (corte: 15 -> 150; grabado: 0.1 -> 1)
    bbox = json.dumps([round(left, 3), round(top, 3), round(right, 3), round(bottom, 3)])
    manifest = {
        "head": HEAD % dict(pm="[1]" if cut else "[0]", thick="%.1f" % thickness, bbox=bbox, maxp=min(100, round(power_pm / 10)), minsp=round(speed / 60)),
        "tail": TAIL,
        "params": {"processMode": "LASER_PLANE", "start": {"x": 0, "y": 0, "z": 0}, "size": {"w": 432, "h": 339},
                   "offset": {"x": 0, "y": 0}, "rotate": False, "accel": 2000, "maxPower": 1000, "overScan": False,
                   "version": "unknow", "delta": 0.1, "neg_sign": 0, "swap_xy": 0, "enableRelative": False,
                   "surfacePath": "surface.txt", "cylJsonPath": "cyl_json.txt", "subdivide": 0.1,
                   "transform": [{"originalKey": "P1", "targetKey": "X", "factor": 1, "offset": 0},
                                 {"originalKey": "P2", "targetKey": "Y", "factor": 1, "offset": 0}]},
        "material_h": 0, "z_origin": 0,
        "elements": [{"x": round(left, 3), "y": round(top, 3), "power": power_pm, "speed": speed, "layer_id": 1,
                      "priority_id": 1, "repeat": 1, "filename": "e1.svg", "planningMode": "InsideFirst" if cut else "Default", "type": "Vector",
                      "processingType": "VECTOR_CUTTING" if cut else "VECTOR_ENGRAVING",
                      "overDist": 0, "processingLightSource": "blue", "tab_type": "None",
                      "head": element_head(power_pm, air, cutoff, cut), "tail": ""}],
    }
    json.dump(manifest, open(os.path.join(job, "manifest.json"), "w"))
    return job, dict(left=left, top=top, right=right, bottom=bottom, length=length(paths), speed=speed, power=power_pm)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("name")
    ap.add_argument("--power", type=float, default=15.0, help="potencia %% (0-100)")
    ap.add_argument("--speed", type=float, default=50.0, help="velocidad mm/s")
    ap.add_argument("--cx", type=float, default=216.0)
    ap.add_argument("--cy", type=float, default=170.0)
    ap.add_argument("--thickness", type=float, default=1.0)
    ap.add_argument("--cut", action="store_true", help="contorno de corte en vez del mandala")
    a = ap.parse_args()
    job, info = build(a.name, a.power, a.speed, a.cx, a.cy, a.thickness, a.cut)
    r = subprocess.run([sys.executable, os.path.join(HERE, "gen.py"), a.name], capture_output=True, text=True, timeout=200)
    first = r.stdout.splitlines()[0] if r.stdout else r.stderr[:300]
    print("motor:", first)
    out = os.path.join(job, "out.gcode")
    if not os.path.exists(out):
        print("no se generó G-code", file=sys.stderr); sys.exit(1)
    os.makedirs(JOBS, exist_ok=True)
    dst = os.path.join(JOBS, a.name + ".gcode")
    open(dst, "w").write(open(out, errors="replace").read())
    secs = info["length"] / (info["speed"] / 60)
    print("bbox mm: X %.1f..%.1f  Y %.1f..%.1f" % (info["left"], info["right"], info["top"], info["bottom"]))
    print("longitud de trazo: %.0f mm, tiempo estimado ~%.0f s, S=%d F=%d" % (info["length"], secs, info["power"], info["speed"]))
    print("G-code:", dst)

if __name__ == "__main__":
    main()
