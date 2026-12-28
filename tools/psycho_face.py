"""Makes src/psycho_face.h: a psychotic grin for Mario, laid over his own (ma_mdl1 at rest, from Christmas Additions'
shadow_mario_skin.h: x his left, y up, z forward; his face part 2). His eyes are the mod's own (3D, looking about).
- A wide grin under his moustache, its corners up past its ends: white teeth with dark gaps between red lips,
  each point carried onto his face (a ray along -z at his face's triangles).
python3 tools/psycho_face.py path/to/shadow_mario_skin.h"""
import math, random, re, sys

src = open(sys.argv[1]).read()
corners = []
for m in re.finditer(r'\{\{([-\d.]+)f, ([-\d.]+)f, ([-\d.]+)f\}, \{([-\d.]+)f, ([-\d.]+)f, ([-\d.]+)f\}, \{[^}]*\}, \{[^}]*\}, (\d)\}', src):
    g = list(map(float, m.groups()[:6]))
    corners.append((g[:3], g[3:6], int(m.group(7))))
tris = [tuple(map(int, t)) for t in re.findall(r'\{(\d+), (\d+), (\d+)\}', src[src.find('kShTris'):])]
eyeTris = [t for t in tris if all(corners[i][2] == 4 for i in t)]
faceTris = [t for t in tris if all(corners[i][2] in (2, 3) for i in t)]  # his face and his mouth piece (it is in front of his chin)
assert faceTris, 'no face found'

def add(a, b): return [a[0] + b[0], a[1] + b[1], a[2] + b[2]]
def sub(a, b): return [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
def mul(a, k): return [a[0] * k, a[1] * k, a[2] * k]
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def norm(a):
    l = math.sqrt(dot(a, a)) or 1
    return mul(a, 1 / l)
def cross(a, b): return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]

LIGHT = norm([0.25, 0.45, 0.85])
out = []  # (x, y, z, r, g, b)
def put(p, n, c):
    lit = 0.62 + 0.38 * max(0.0, dot(norm(n), LIGHT))
    out.append((p[0], p[1], p[2], *(max(0, min(255, int(v * lit))) for v in c)))

# ---- the eyes: made in the mod now (3D eyeballs that look about: src/brutal_mario.cpp, psychoEyes), over his own
# at EYE_CENTRE (each side) along EYE_NORMAL
# ---- the grin: its top edge under the moustache (90.5 at the middle), its corners up to 98.5 past the
# moustache's ends (x 17.5) to his cheeks, the lower lip down to 83
def faceZ(x, y):
    best = None
    o = [x, y, 100.0]; d = [0, 0, -1.0]
    for t in faceTris:
        a, b, c = (corners[i][0] for i in t)
        e1 = sub(b, a); e2 = sub(c, a); pv = cross(d, e2); det = dot(e1, pv)
        if abs(det) < 1e-9: continue
        tv = sub(o, a); u = dot(tv, pv) / det
        if u < 0 or u > 1: continue
        qv = cross(tv, e1); v = dot(d, qv) / det
        if v < 0 or u + v > 1: continue
        z = 100.0 - dot(e2, qv) / det
        if best is None or z > best: best = z
    return best
W = 21.0
def edges(x):
    s = x / W
    top = 90.5 + 8.0 * s ** 4
    bottom = top - (6.8 * (1 - s * s) + 0.6)
    return top, bottom
NX, NY = 96, 18
grid = {}
for i in range(NX + 1):
    for k in range(NY + 1):
        x = -W + 2 * W * i / NX
        top, bottom = edges(x)
        y = top + (bottom - top) * k / NY
        z = faceZ(x, y)
        grid[i, k] = None if z is None else [x, y, z + 0.8]
# no holes: a point the rays missed (between his face's pieces) takes its nearest neighbour's depth
for _ in range(NX):
    missing = [key for key, p in grid.items() if p is None]
    if not missing: break
    for (i, k) in missing:
        for (di, dk) in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            q = grid.get((i + di, k + dk))
            if q is not None:
                x = -W + 2 * W * i / NX
                top, bottom = edges(x)
                grid[i, k] = [x, top + (bottom - top) * k / NY, q[2]]
                break
def grinColour(x, t):  # t 0 the top edge, 1 the bottom one
    s = abs(x) / W
    if t < 0.1 or t > 0.9 or s > 0.93: return (120, 20, 26)   # the lips
    if abs(t - 0.5) < 0.025: return (70, 40, 32)                # where the teeth meet
    if (x / 2.2) % 1.0 < 0.09 and s < 0.85: return (95, 62, 50)  # the gaps between teeth
    if s >= 0.85: return (40, 10, 12)                            # dark at the corners
    f = (x / 2.2) % 1.0                                          # across a tooth: rounder in its middle
    rnd = math.sin(min(1.0, max(0.0, (f - 0.09) / 0.91)) * math.pi)
    edge = min(abs(t - 0.1), abs(t - 0.9)) / 0.4                  # toward the gums: yellower, darker
    k = 0.72 + 0.28 * rnd
    return (int(232 * k), int((214 + 12 * edge) * k), int((170 + 25 * edge) * k))
for i in range(NX):
    for k in range(NY):
        q = [grid[i, k], grid[i + 1, k], grid[i + 1, k + 1], grid[i, k + 1]]
        if any(p is None for p in q): continue
        x = -W + 2 * W * (i + 0.5) / NX
        c = grinColour(x, (k + 0.5) / NY)
        n = norm(cross(sub(q[1], q[0]), sub(q[3], q[0])))
        if n[2] < 0: n = mul(n, -1)
        for p in (q[0], q[3], q[2], q[0], q[2], q[1]): put(p, n, c)

with open('src/psycho_face.h', 'w') as f:
    f.write('// Mario\'s psychotic face, laid over his own at rest (made by tools/psycho_face.py): x, y, z (his left, up,\n')
    f.write('// forward), r, g, b, three corners a triangle\n')
    f.write('static const float kPsychoFace[][6] = {\n')
    for c in out: f.write('    {%.3ff, %.3ff, %.3ff, %d, %d, %d},\n' % c)
    f.write('};\n')
print(len(out) // 3, 'triangles; eyes', len(eyeTris), 'face', len(faceTris))
