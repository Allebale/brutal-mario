"""Makes src/mario_body.h: points on Mario's body where blood can stick (his model at rest, from Christmas Additions'
shadow_mario_skin.h), each in the frame of the joint it moves with most: where it is and its way out, so the mod puts
it where the joint is now (parts->joint). His eyes and mouth left out.
python3 tools/mario_body.py path/to/shadow_mario_skin.h"""
import random, re, sys
src = open(sys.argv[1]).read()
joints = []
for m in re.finditer(r'\{"([^"]+)", (-?\d+), \{[^}]*\}, \{[^}]*\}, \{\{([^}]*)\}, \{([^}]*)\}, \{([^}]*)\}\}\}', src):
    rows = [list(map(float, re.findall(r'[-\d.]+', m.group(k)))) for k in (3, 4, 5)]
    joints.append((m.group(1), rows))
corners = []
for m in re.finditer(r'\{\{([-\d.]+)f, ([-\d.]+)f, ([-\d.]+)f\}, \{([-\d.]+)f, ([-\d.]+)f, ([-\d.]+)f\}, \{(\d+), (\d+), (\d+)\}, \{([-\d.]+)f, ([-\d.]+)f, ([-\d.]+)f\}, (\d)\}', src):
    g = m.groups()
    p = list(map(float, g[0:3])); n = list(map(float, g[3:6])); j = list(map(int, g[6:9])); w = list(map(float, g[9:12]))
    corners.append((p, n, j[w.index(max(w))], int(g[12])))
assert joints and corners
random.seed(5)
pick = [c for c in corners if c[3] in (0, 1, 2)]
random.shuffle(pick)
out = []
for p, n, j, part in pick:
    if any(abs(p[0] - q[0]) + abs(p[1] - q[1]) + abs(p[2] - q[2]) < 7 for q, _, _ in out):
        continue  # spread out
    out.append((p, n, j))
    if len(out) >= 420:
        break
def apply(rows, p, w):
    return [rows[r][0] * p[0] + rows[r][1] * p[1] + rows[r][2] * p[2] + w * rows[r][3] for r in range(3)]
with open('src/mario_body.h', 'w') as f:
    f.write('// Points on Mario\'s body where blood sticks (tools/mario_body.py): the joint each moves with, where it is in that\n')
    f.write('// joint\'s frame and its way out there\n')
    f.write('struct BodyPoint { const char* joint; float at[3], out[3]; };\n')
    f.write('static const BodyPoint kBody[] = {\n')
    for p, n, j in out:
        name, rows = joints[j]
        a = apply(rows, p, 1); b = apply(rows, n, 0)
        f.write('    {"%s", {%.2ff, %.2ff, %.2ff}, {%.3ff, %.3ff, %.3ff}},\n' % (name, a[0], a[1], a[2], b[0], b[1], b[2]))
    f.write('};\n')
print(len(out), 'points on', len(set(joints[j][0] for _, _, j in out)), 'joints')
