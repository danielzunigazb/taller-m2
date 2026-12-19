#!/usr/bin/env python3
"""Verificador de seguridad del G-code de la xTool M2. Debe pasar ANTES de enviar un trabajo.

Reglas (cualquier fallo = no enviar):
 1. Solo comandos conocidos del dialecto del M2; ningún comando escondido tras un comentario.
 2. Todo movimiento con láser encendido (G1 con S>0) empieza y termina dentro de la zona permitida
    (--box x0 y0 x1 y1) y sigue a un G0 de posicionamiento: nunca se enciende el láser en un trayecto largo.
 3. Potencia S y velocidad F con láser encendido dentro de los límites (--max-s, --max-f).
 4. El trabajo termina con el láser apagado (S0).
Uso: gcode_lint.py <fichero.gcode> --box X0 Y0 X1 Y1 [--max-s 300] [--max-f 6000]
"""
import argparse, math, re, sys

TOK = re.compile(r"([A-Z])(-?\d+(?:\.\d+)?)")
ALLOWED_M = {"M1001", "M1002", "M32"}

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("--box", nargs=4, type=float, required=True, metavar=("X0", "Y0", "X1", "Y1"))
    ap.add_argument("--max-s", type=float, default=300)
    ap.add_argument("--max-f", type=float, default=6000)
    ap.add_argument("--area", nargs=2, type=float, default=[432, 339], help="zona máxima de la máquina")
    a = ap.parse_args()
    bx0, by0, bx1, by1 = a.box
    errs, warns = [], []
    pos = [0.0, 0.0]; s = 0.0; f = 0.0
    on_len = 0.0; segs = 0; maxs = 0.0; maxf = 0.0
    prev_was_travel = True
    last_s_zero = True

    for n, raw in enumerate(open(a.file, errors="replace"), 1):
        line = raw.rstrip("\n")
        st = line.strip()
        if not st:
            continue
        if st.startswith("#"):
            # un comando dentro de un comentario sería un movimiento perdido: avisar si parece uno
            if re.search(r"\bG[01]\s*X", st) or re.search(r"\}\s*G[01]", st):
                errs.append("L%d: comando dentro de un comentario: %s" % (n, st[:80]))
            continue
        if " #" in st and re.search(r"#.*\bG[01]", st):
            errs.append("L%d: comentario con comando mezclado" % n)
        cmd = re.match(r"([GM]\d+)", st)
        if not cmd:
            errs.append("L%d: línea no reconocida: %s" % (n, st[:80])); continue
        c = cmd.group(1)
        if c in ALLOWED_M:
            continue
        if c not in ("G0", "G1"):
            errs.append("L%d: comando no permitido %s" % (n, c)); continue
        v = {k: float(x) for k, x in TOK.findall(st[len(c):])}
        if "S" in v:
            s = v["S"]
        if "F" in v:
            f = v["F"]
        if "Z" in v or "U" in v:
            # solo aparecen en la cabecera/cola fijas (Z0/U0), nunca con láser encendido
            if c == "G1" and s > 0 and ("S" not in v or v["S"] > 0):
                errs.append("L%d: movimiento Z/U con láser encendido" % n)
        nx = v.get("X", pos[0]); ny = v.get("Y", pos[1])
        if not (0 <= nx <= a.area[0] and 0 <= ny <= a.area[1]):
            errs.append("L%d: destino fuera de la máquina (%.1f, %.1f)" % (n, nx, ny))
        if c == "G1" and s > 0:
            segs += 1
            maxs = max(maxs, s); maxf = max(maxf, f)
            for (x, y, tag) in ((pos[0], pos[1], "inicio"), (nx, ny, "fin")):
                if not (bx0 <= x <= bx1 and by0 <= y <= by1):
                    errs.append("L%d: láser encendido con %s fuera de la zona permitida (%.1f, %.1f)" % (n, tag, x, y))
            if prev_was_travel and not (bx0 <= pos[0] <= bx1 and by0 <= pos[1] <= by1):
                errs.append("L%d: primer corte de un trazo empieza lejos de la zona (¿falta G0?)" % n)
            if s > a.max_s: errs.append("L%d: potencia S%.0f > máximo %.0f" % (n, s, a.max_s))
            if f > a.max_f: errs.append("L%d: velocidad F%.0f > máximo %.0f" % (n, f, a.max_f))
            if f <= 0: errs.append("L%d: G1 con láser sin velocidad F" % n)
            on_len += math.dist(pos, (nx, ny))
            prev_was_travel = False
        else:
            prev_was_travel = True
        if c == "G0" or (c == "G1" and s == 0):
            last_s_zero = True
        pos = [nx, ny]
        if c == "G1" and "S" in v:
            last_s_zero = v["S"] == 0

    if s != 0:
        errs.append("el trabajo termina con S=%.0f (debe acabar en S0)" % s)
    if segs == 0:
        errs.append("no hay ningún corte con láser encendido")
    print("segmentos con láser: %d | longitud: %.0f mm | S max: %.0f | F max: %.0f | zona: %s"
          % (segs, on_len, maxs, maxf, a.box))
    for w in warns: print("AVISO", w)
    if errs:
        for e in errs[:25]: print("ERROR", e)
        print("RESULTADO: NO SEGURO (%d errores)" % len(errs))
        sys.exit(1)
    print("RESULTADO: OK")

if __name__ == "__main__":
    main()
