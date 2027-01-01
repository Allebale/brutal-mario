# mod/models/enemy_guns.bin: the guns the enemies hold (FLUDD Weapons' own models, src/models/*.inc, and its Chainsaw by saw_dump.cpp), lighter
# ones for further off, and the arms that hold them. python3 make.py <folder of the saw's .bin> <out.bin>. 'EGUN', how many; each: name (16),
# corners full, corners light, then them (3 floats, 4 bytes; alpha 254: takes the enemy's colour)
import re, struct, sys, os, numpy as np, fast_simplification
from scipy.spatial import cKDTree
H = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, H + '/../../../hells-reckoning/tools')
from sdf import *
R = H + '/../../../fludd-weapons/src/models/'
def load(f):
    s = open(R + f + '.inc').read(); g = lambda n: np.array([float(x.strip().rstrip('f')) for x in re.sub(r'//.*', '', re.search(n + r'\[\d+\] = \{(.*?)\};', s, re.S).group(1)).replace('\n', ' ').split(',') if x.strip()])
    return g('Pos').reshape(-1, 3), g('Col').reshape(-1, 4)[:, :3]
def raw(f): a = np.fromfile(f, dtype=[('p', '3f4'), ('c', '4u1')]); return a['p'].astype(float), a['c'][:, :3].astype(float)
def lite(P, C, n):  # about n triangles, coloured by the nearest of the old faces
    V, I = np.unique(P.round(4), axis=0, return_inverse=True); I = I.reshape(-1, 3); I = I[(I[:, 0] != I[:, 1]) & (I[:, 1] != I[:, 2]) & (I[:, 0] != I[:, 2])]
    if len(I) <= n: return P, C
    Q, J = fast_simplification.simplify(V.astype('f4'), I.astype('i4'), target_reduction=1 - n / len(I), agg=6); q = Q[J].reshape(-1, 3).astype(float); m = np.repeat(q.reshape(-1, 3, 3).mean(1), 3, 0)
    return q, C[cKDTree(P + (np.repeat(P.reshape(-1, 3, 3).mean(1), 3, 0) - P) * .3).query(q * .6 + m * .4)[1]]
def solid(m, tinted):  # a sculpted mesh to corners: which vertices take the enemy's colour
    i = m.I.ravel(); return m.P[i], np.clip(m.C[i], 0, 1) * 255, np.where(tinted(m.P)[i], 254, 255)
# the arm, along -y: the upper one 0 to -1 (shoulder, a round muscle), the lower from the elbow to the wrist at -1 with a gloved fist closed round what it holds
def upper(p): return smin(smin(chain(p, [(0, .02, 0), (0, -.35, .02), (0, -1, 0)], [.17, .165, .12]), ell(p, (.02, -.36, .035), (.165, .27, .17)), .08), ell(p, (0, 0, 0), (.21, .2, .2)), .1)
FIST = A(0, -1.17, 0)
def fist(p):
    q = p - FIST; b = ell(q, (0, .02, -.02), (.17, .17, .14))
    for k in range(4):  # the fingers, bent round the front
        y = .115 - k * .078; f = chain(q, [(.13, y, -.02), (.135, y, .13), (.02, y - .01, .2), (-.1, y - .01, .13)], [.05, .052, .05, .044]); b = smin(b, f, .025)
    return smin(b, chain(q, [(-.12, .1, -.02), (-.16, .1, .1), (-.05, .115, .19)], [.055, .05, .044]), .03)
def lower(p):
    b = smin(chain(p, [(0, 0, 0), (0, -.32, .015), (0, -.98, 0)], [.13, .155, .095]), ell(p, (0, 0, -.01), (.14, .14, .14)), .06); b = smin(b, torus(p, (0, -.9, 0), (0, 1, 0), .115, .042), .02); return smin(b, fist(p), .03)
def skin(P, N, o): return A(.80, .80, .80) * (1 + .10 * noise(P, .12, 3))[:, None]
def armc(P, N, o):
    y = P[:, 1]; c = np.tile(A(.17, .15, .14), (len(P), 1)) * (1 + .25 * noise(P, .06, 5))[:, None]; cuff = (y > -.95) & (y < -.85); c[cuff] = A(.27, .22, .17); k = L(P - FIST) ; s = y > -.86; c[s] = skin(P[s], N[s], None); return c
if __name__ == '__main__':
    S, out = sys.argv[1], sys.argv[2]; parts = []
    for n, f, t in (('rifle', 'rifle_model', 420), ('smg', 'smg_model', 380), ('bazooka', 'bazooka_model', 420), ('shotgun', 'shotgun', 420), ('pump', 'shotgun_pump', 130)):
        P, C = load(f); full = lite(P, C, 1000 if n == 'pump' else 5000)[0:2]; parts.append((n, *full, 255, *lite(P, C, t), 255))
    for n, t in (('saw_body', 300), ('saw_chain0', 170), ('saw_chain1', 170)): P, C = raw(S + '/' + n + '.bin'); parts.append((n, P / 50, C, 255, *lite(P / 50, C, t), 255))
    for n, f, c, lo, hi, st, t, l, tint in (('arm_up', upper, skin, (-.3, -1.2, -.3), (.3, .3, .3), .022, 420, 90, lambda P: np.ones(len(P), bool)), ('arm_low', lower, armc, (-.32, -1.5, -.26), (.32, .22, .36), .016, 1100, 190, lambda P: P[:, 1] > -.86)):
        a, b = solid(sculpt(f, lo, hi, st, t, c), tint), solid(sculpt(f, lo, hi, st, l, c), tint); parts.append((n, *a, *b))
    # the rocket: 1 long, its middle at 0, its nose ahead (y)
    T, K = [], []; n = 14; ring = lambda y, r: [A(r * np.cos(a), y, r * np.sin(a)) for a in np.arange(n) * 2 * np.pi / n]; prof = [(-.5, .001), (-.5, .055), (-.44, .075), (.2, .075), (.23, .082), (.27, .08), (.4, .05), (.5, .003)]; cols = [(30, 30, 30), (60, 60, 60), (100, 112, 90), (210, 190, 60), (200, 40, 36), (206, 44, 38), (220, 60, 50)]
    for (y0, r0), (y1, r1), c in zip(prof, prof[1:], cols):
        a, b = ring(y0, r0), ring(y1, r1)
        for i in range(n):
            j = (i + 1) % n
            for q in ((a[i], b[i], b[j]), (a[i], b[j], a[j])): T += q; K += [A(*c) * (.55 + .5 * max(0, (v[2] / .08) * .7 + .4)) for v in q]
    for k in range(4):
        d = A(np.cos(k * np.pi / 2), 0, np.sin(k * np.pi / 2)); q = (d * .07 + A(0, -.5, 0), d * .07 + A(0, -.25, 0), d * .21 + A(0, -.53, 0))
        for w in (q, q[::-1]): T += w; K += [A(80, 90, 72)] * 3
    T, K = np.array(T), np.array(K); parts.append(('rocket', T, K, 255, T, K, 255))
    os.makedirs(os.path.dirname(out), exist_ok=True); o = open(out, 'wb'); o.write(b'EGUN' + struct.pack('<I', len(parts)))
    for n, P, C, a, p, c, b in parts:
        o.write(n.encode().ljust(16, b'\0') + struct.pack('<II', len(P), len(p)))
        for q, k, al in ((P, C, a), (p, c, b)): d = np.zeros(len(q), dtype=[('p', '<3f4'), ('c', '4u1')]); d['p'] = q; d['c'][:, :3] = np.clip(k, 0, 255).round(); d['c'][:, 3] = al; o.write(d.tobytes())
        print(n, len(P) // 3, len(p) // 3)
