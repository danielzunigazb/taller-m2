'use strict';

const editorGeometry = (() => {
  const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
  const round = (v) => Math.round(v * 1000) / 1000;
  const lerp = (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t];

  function arc(cx, cy, r, a0, a1, n, out) {
    for (let i = 0; i <= n; i++) {
      const a = (a0 + (a1 - a0) * i / n) * Math.PI / 180;
      out.push([cx + r * Math.cos(a), cy + r * Math.sin(a)]);
    }
  }
  // Los puntos y las asas se guardan normalizados. sx y sy fijan la resolución en mm.
  function bezierPoints(a, b, sx, sy) {
    const p0 = a.p, p3 = b.p, p1 = [a.p[0] + (a.o?.[0] ?? 0), a.p[1] + (a.o?.[1] ?? 0)], p2 = [b.p[0] + (b.i?.[0] ?? 0), b.p[1] + (b.i?.[1] ?? 0)];
    if (!a.o && !b.i) return [p3];
    const chord = Math.hypot((p3[0] - p0[0]) * sx, (p3[1] - p0[1]) * sy) + Math.hypot((p1[0] - p0[0]) * sx, (p1[1] - p0[1]) * sy) + Math.hypot((p3[0] - p2[0]) * sx, (p3[1] - p2[1]) * sy);
    const n = clamp(Math.ceil(chord / 0.6), 6, 80), out = [];
    for (let k = 1; k <= n; k++) {
      const t = k / n, u = 1 - t;
      out.push([u * u * u * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t * t * t * p3[0], u * u * u * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t * t * t * p3[1]]);
    }
    return out;
  }
  function flattenNodes(nodes, closed, sx = 1, sy = 1) {
    if (!nodes.length) return [];
    const pts = [nodes[0].p];
    const last = closed ? nodes.length : nodes.length - 1;
    for (let i = 0; i < last; i++) pts.push(...bezierPoints(nodes[i], nodes[(i + 1) % nodes.length], sx, sy));
    if (closed) pts.pop();   // el último punto coincide con el primero
    return pts;
  }
  // Redondea las esquinas de una poligonal sin pasarse de la mitad de cada lado.
  function fillet(pts, closed, r) {
    const n = pts.length;
    if (n < 3 || !(r > 0.01)) return pts;
    const out = [];
    for (let i = 0; i < n; i++) {
      const cur = pts[i];
      if (!closed && (i === 0 || i === n - 1)) { out.push(cur); continue; }
      const prev = pts[(i - 1 + n) % n], next = pts[(i + 1) % n];
      const l1 = Math.hypot(prev[0] - cur[0], prev[1] - cur[1]), l2 = Math.hypot(next[0] - cur[0], next[1] - cur[1]);
      if (l1 < 1e-6 || l2 < 1e-6) { out.push(cur); continue; }
      const v1 = [(prev[0] - cur[0]) / l1, (prev[1] - cur[1]) / l1], v2 = [(next[0] - cur[0]) / l2, (next[1] - cur[1]) / l2];
      const ang = Math.acos(clamp(v1[0] * v2[0] + v1[1] * v2[1], -1, 1));
      if (ang < 0.05 || ang > Math.PI - 0.02) { out.push(cur); continue; }
      const t = Math.min(r / Math.tan(ang / 2), l1 / 2, l2 / 2), rr = t * Math.tan(ang / 2);
      const bis = [v1[0] + v2[0], v1[1] + v2[1]], bl = Math.hypot(bis[0], bis[1]);
      const center = [cur[0] + bis[0] / bl * rr / Math.sin(ang / 2), cur[1] + bis[1] / bl * rr / Math.sin(ang / 2)];
      const p1 = [cur[0] + v1[0] * t, cur[1] + v1[1] * t], p2 = [cur[0] + v2[0] * t, cur[1] + v2[1] * t];
      let a0 = Math.atan2(p1[1] - center[1], p1[0] - center[0]), a1 = Math.atan2(p2[1] - center[1], p2[0] - center[0]);
      let d = a1 - a0;
      while (d > Math.PI) d -= 2 * Math.PI;
      while (d < -Math.PI) d += 2 * Math.PI;
      const steps = clamp(Math.ceil(Math.abs(d) * rr / 0.4), 3, 28);
      for (let k = 0; k <= steps; k++) { const a = a0 + d * k / steps; out.push([center[0] + rr * Math.cos(a), center[1] + rr * Math.sin(a)]); }
    }
    return out;
  }
  function localSubs(o) {
    const {w, h} = o;
    if (o.type === 'rect') {
      const r = clamp(o.r || 0, 0, Math.min(w, h) / 2);
      if (r < 0.01) return [{pts: [[0, 0], [w, 0], [w, h], [0, h]], closed: true}];
      const pts = [];
      arc(w - r, r, r, -90, 0, 8, pts); arc(w - r, h - r, r, 0, 90, 8, pts);
      arc(r, h - r, r, 90, 180, 8, pts); arc(r, r, r, 180, 270, 8, pts);
      return [{pts, closed: true}];
    }
    if (o.type === 'ellipse') {
      const pts = [];
      for (let i = 0; i < 96; i++) {
        const a = i / 96 * 2 * Math.PI;
        pts.push([w / 2 + w / 2 * Math.cos(a), h / 2 + h / 2 * Math.sin(a)]);
      }
      return [{pts, closed: true}];
    }
    if (o.type === 'poly' || o.type === 'star') {
      const n = clamp(Math.round(o.sides || 5), 3, 24), pts = [];
      const total = o.type === 'star' ? 2 * n : n, inner = clamp(o.ratio ?? 0.5, 0.1, 0.95);
      for (let i = 0; i < total; i++) {
        const a = -Math.PI / 2 + i * 2 * Math.PI / total, k = o.type === 'star' && i % 2 ? inner : 1;
        pts.push([w / 2 + w / 2 * k * Math.cos(a), h / 2 + h / 2 * k * Math.sin(a)]);
      }
      return [{pts: o.cr > 0.01 ? fillet(pts, true, o.cr) : pts, closed: true}];
    }
    if (o.type === 'path' || o.type === 'line') return o.subs.map((s) => {
      if (s.nodes?.length) {
        const px = s.nodes.map((n) => ({p: [n.p[0] * w, n.p[1] * h], i: n.i && [n.i[0] * w, n.i[1] * h], o: n.o && [n.o[0] * w, n.o[1] * h]}));
        return {closed: s.closed, pts: flattenNodes(px, s.closed)};
      }
      const pts = s.pts.map(([x, y]) => [x * w, y * h]);
      return {closed: s.closed, pts: o.cr > 0.01 && pts.length <= 80 ? fillet(pts, s.closed, o.cr) : pts};
    });
    return [];
  }
  function xf(o) {
    const cx = o.w / 2, cy = o.h / 2, a = (o.rot || 0) * Math.PI / 180, c = Math.cos(a), s = Math.sin(a);
    return ([px, py]) => {
      const x = (o.fx ? o.w - px : px) - cx, y = (o.fy ? o.h - py : py) - cy;
      return [o.x + cx + x * c - y * s, o.y + cy + x * s + y * c];
    };
  }
  function bounds(o) {
    const f = xf(o), pts = [[0, 0], [o.w, 0], [o.w, o.h], [0, o.h]].map(f);
    const xs = pts.map((p) => p[0]), ys = pts.map((p) => p[1]);
    const x = Math.min(...xs), y = Math.min(...ys);
    return {x, y, w: Math.max(...xs) - x, h: Math.max(...ys) - y};
  }
  function selBounds(list) {
    const b = list.map(bounds);
    const x = Math.min(...b.map((r) => r.x)), y = Math.min(...b.map((r) => r.y));
    return {x, y, w: Math.max(...b.map((r) => r.x + r.w)) - x, h: Math.max(...b.map((r) => r.y + r.h)) - y};
  }
  function worldSubs(o) {
    const f = xf(o);
    return localSubs(o).map((s) => ({closed: s.closed, pts: s.pts.map(f)}));
  }

  const KAPPA = 0.5522847498;
  // Convierte cualquier trazo o forma en nodos (mm, en el sistema de la mesa).
  function nodesFromShape(o) {
    const {w, h} = o, f = xf(o), lin = (d) => { const a = f([0, 0]), b = f(d); return [b[0] - a[0], b[1] - a[1]]; };
    const mk = (px, i, out, s = false) => ({p: f(px), i: i && lin(i), o: out && lin(out), s});
    const closedSubs = (list) => list.map((nodes) => ({closed: true, nodes}));
    if (o.type === 'ellipse') {
      const kx = KAPPA * w / 2, ky = KAPPA * h / 2;
      return closedSubs([[mk([w / 2, 0], [-kx, 0], [kx, 0], true), mk([w, h / 2], [0, -ky], [0, ky], true), mk([w / 2, h], [kx, 0], [-kx, 0], true), mk([0, h / 2], [0, ky], [0, -ky], true)]]);
    }
    if (o.type === 'rect') {
      const r = clamp(o.r || 0, 0, Math.min(w, h) / 2), k = KAPPA * r;
      if (r < 0.01) return closedSubs([[mk([0, 0]), mk([w, 0]), mk([w, h]), mk([0, h])]]);
      return closedSubs([[mk([r, 0], [-k, 0], null), mk([w - r, 0], null, [k, 0]), mk([w, r], [0, -k], null), mk([w, h - r], null, [0, k]),
        mk([w - r, h], [k, 0], null), mk([r, h], null, [-k, 0]), mk([0, h - r], [0, k], null), mk([0, r], null, [0, -k])]]);
    }
    if (o.type === 'poly' || o.type === 'star') {
      const pts = localSubs(o)[0].pts;
      return pts.length > 250 ? null : closedSubs([pts.map((q) => mk(q))]);
    }
    const out = [];
    for (const src of o.subs) {
      if (src.nodes) {
        out.push({closed: src.closed, nodes: src.nodes.map((n) => mk([n.p[0] * w, n.p[1] * h], n.i && [n.i[0] * w, n.i[1] * h], n.o && [n.o[0] * w, n.o[1] * h], n.s))});
      } else {
        let pts = src.pts.map(([x, y]) => [x * w, y * h]);
        if (o.cr > 0.01 && pts.length <= 80) pts = fillet(pts, src.closed, o.cr);
        if (pts.length > 250) return null;
        out.push({closed: src.closed, nodes: pts.map((q) => mk(q))});
      }
    }
    return out;
  }
  // Fija los nodos (mm) en el objeto: recalcula la caja y normaliza puntos y asas.
  function commitNodes(o, wsubs) {
    const pts = wsubs.flatMap((s) => flattenNodes(s.nodes, s.closed));
    const x0 = Math.min(...pts.map((q) => q[0])), y0 = Math.min(...pts.map((q) => q[1]));
    const w = Math.max(Math.max(...pts.map((q) => q[0])) - x0, 0.001), hh = Math.max(Math.max(...pts.map((q) => q[1])) - y0, 0.001);
    o.x = x0; o.y = y0; o.w = w; o.h = hh; o.rot = 0; o.fx = false; o.fy = false;
    for (const key of ['r', 'cr', 'sides', 'ratio']) delete o[key];
    if (o.type !== 'line') o.type = 'path';
    o.subs = wsubs.map((s) => ({closed: s.closed, nodes: s.nodes.map((n) => {
      const out = {p: [(n.p[0] - x0) / w, (n.p[1] - y0) / hh]};
      out.i = n.i ? [round(n.i[0] / w), round(n.i[1] / hh)] : null;
      out.o = n.o ? [round(n.o[0] / w), round(n.o[1] / hh)] : null;
      if (n.s) out.s = true;
      return out;
    })}));
  }
  function worldNodes(o) {   // tras commitNodes el objeto ya no tiene giro ni reflejos
    return o.subs.map((s) => ({closed: s.closed, nodes: s.nodes.map((n) => ({p: [o.x + n.p[0] * o.w, o.y + n.p[1] * o.h], i: n.i && [n.i[0] * o.w, n.i[1] * o.h], o: n.o && [n.o[0] * o.w, n.o[1] * o.h], s: n.s}))}));
  }

  function nearestOnPath(o, p) {   // {s, seg, t, d, pt}
    let best = null;
    for (const [si, sub] of worldNodes(o).entries()) {
      const count = sub.closed ? sub.nodes.length : sub.nodes.length - 1;
      for (let seg = 0; seg < count; seg++) {
        const a = sub.nodes[seg], b = sub.nodes[(seg + 1) % sub.nodes.length], steps = 40;
        let prevPt = a.p;
        for (let k = 1; k <= steps; k++) {
          const t = k / steps, u = 1 - t;
          const p1 = [a.p[0] + (a.o?.[0] ?? 0), a.p[1] + (a.o?.[1] ?? 0)], p2 = [b.p[0] + (b.i?.[0] ?? 0), b.p[1] + (b.i?.[1] ?? 0)];
          const q = [u * u * u * a.p[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t * t * t * b.p[0], u * u * u * a.p[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t * t * t * b.p[1]];
          // distancia al segmento prevPt→q para una proyección fiable
          const dx = q[0] - prevPt[0], dy = q[1] - prevPt[1], len2 = dx * dx + dy * dy || 1e-9;
          const f = clamp(((p[0] - prevPt[0]) * dx + (p[1] - prevPt[1]) * dy) / len2, 0, 1), pr = [prevPt[0] + dx * f, prevPt[1] + dy * f];
          const d = Math.hypot(p[0] - pr[0], p[1] - pr[1]);
          if (!best || d < best.d) best = {s: si, seg, t: (k - 1 + f) / steps, d, pt: pr};
          prevPt = q;
        }
      }
    }
    return best;
  }

  function setLine(o, a, b) {
    Object.assign(o, {x: Math.min(a[0], b[0]), y: Math.min(a[1], b[1]), w: Math.abs(b[0] - a[0]), h: Math.abs(b[1] - a[1]), rot: 0, fx: false, fy: false});
    o.subs = [{closed: false, pts: [[a[0] <= b[0] ? 0 : 1, a[1] <= b[1] ? 0 : 1], [a[0] <= b[0] ? 1 : 0, a[1] <= b[1] ? 1 : 0]]}];
  }

  return {clamp, round, lerp, flattenNodes, fillet, localSubs, xf, bounds, selBounds, worldSubs,
    nodesFromShape, commitNodes, worldNodes, nearestOnPath, setLine};
})();
