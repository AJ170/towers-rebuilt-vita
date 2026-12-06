"""Reference simulation of a breakable prop flying apart (docs/formats.md, "Props",
breakables), using the decoded PS2 code:

  ClProp::setupDestroyedStaticProp 0x2252f0 - one ClTetraBody per piece of the destroyed
    model, lifetime ClProp +0x5d8 = 4 s;
  ClTetraBody (initialize 0x247d80, setup 0x247c70, associateProp 0x246420, update
    0x2476b0, collide 0x246b00, bounce 0x246900) - 4 points of a regular tetrahedron (edge
    2), per frame: velocity += blast push; position += velocity x dt; ground collision;
    2 passes over the 6 edges back to length 2; velocity.z -= 32 x dt;
  ClBodyManager::collide 0x26f3a0 - bodies closer than 2 bounce off each other;
  ClBlast::applyBlastToPos 0x24d4f0 + ClBlastDB (tag 940) - the Friedlander blast wave.

    python -I tools/formats/debris.py <bundle> <object name> [-o DIR] [--blast N]

Writes DIR/<name>_<frame>.obj for a few frames (pieces at their simulated places; piece
matrices as ClTetraBody::updateProp 0x246f80 builds them). The level is reduced to a flat
floor at the prop's base, and the frame order of the game's managers is simplified - a
reference for the port's behaviour, not a frame-exact copy.
"""
import argparse
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bfutil  # noqa: E402
import props  # noqa: E402
import world  # noqa: E402

BLAST_FIELDS = ["BLAST_NAME", "BLAST_ID", "BLAST_MAX_DAMAGE", "BLAST_AMB_PRESSURE",
                "BLAST_PEAK_PRESSURE", "BLAST_PRESSURE_DECAY", "BLAST_SPEED", "BLAST_SURFACE_AREA",
                "BLAST_INFLECT_TIME", "BLAST_TERMINATE_TIME", "BLAST_MAX_RADIUS", "BLAST_OWNER_IMMUNE",
                "BLAST_HERO_IMMUNE", "BLAST_FELLOWSHIP_IMMUNE", "BLAST_NPC_IMMUNE", "BLAST_ENEMY_IMMUNE"]


def name_hash(s):
    h = 0
    for c in s.encode():
        h = (h + c + (h << (c & 7))) & 0xffffffff
    return h


def blast_db(assets):
    """Tag 940 "DBDB" -> {id: {field: value}} (floats except id, name and the flags)."""
    names = {name_hash(n): n for n in BLAST_FIELDS}
    b = bytes([a for a in assets if a.tag == 940][0].data)
    cnt, p = struct.unpack_from("<II", b, 0xc)
    out = {}
    for _ in range(cnt):
        n = struct.unpack_from("<I", b, p)[0]
        rec = {}
        for k in range(n):
            h, v = struct.unpack_from("<II", b, p + 4 + 8 * k)
            f = names.get(h)
            if f == "BLAST_NAME":
                rec[f] = b[v:].split(bytes([0]))[0].decode("latin-1")
            elif f == "BLAST_ID" or (f and f.endswith("IMMUNE")):
                rec[f] = v
            elif f:
                rec[f] = struct.unpack("<f", struct.pack("<I", v))[0]
        out[rec.get("BLAST_ID")] = rec
        p += 4 + 8 * n
    return out


def blast_push(bl, centre, pos, t):
    """ClBlast::applyBlastToPos: velocity push for a point at pos, t seconds after the blast."""
    d = [pos[i] - centre[i] for i in range(3)]
    dist = math.sqrt(sum(x * x for x in d)) or 1e-6
    front = dist / bl["BLAST_SPEED"]
    if t < front or t > front + bl["BLAST_TERMINATE_TIME"]:
        return (0.0, 0.0, 0.0)
    f = (t - front) / bl["BLAST_INFLECT_TIME"]
    p = bl["BLAST_AMB_PRESSURE"] + math.exp(-bl["BLAST_PRESSURE_DECAY"] * f) * bl["BLAST_PEAK_PRESSURE"] * (1 - f)
    s = p * bl["BLAST_SURFACE_AREA"] / dist
    return (d[0] * s, d[1] * s, d[2] * s)


TETRA = [(0, 0.559, -0.559), (0.5, -0.559, -0.559), (-0.5, -0.559, -0.559), (0, 0, 0.559)]
EDGES = [(0, 1), (1, 2), (2, 0), (0, 3), (1, 3), (2, 3)]


class Body:
    def __init__(self, m):
        """m: the piece's matrix in world space (row vectors, 12 floats: 3 rows + t)."""
        # initialize: the unit tetrahedron x 2; associateProp: turned 90 degrees about X,
        # then put at the piece's pose
        pts = []
        for x, y, z in TETRA:
            x, y, z = 2 * x, 2 * y, 2 * z
            x, y, z = x, -z, y                       # 90 degrees about X
            pts.append([x * m[i] + y * m[3 + i] + z * m[6 + i] + m[9 + i] for i in range(3)])
        self.p = pts
        self.v = [[0.0, 0.0, 0.0] for _ in range(4)]
        self.p0 = [list(q) for q in pts]
        self.m0 = m

    def centre(self):
        return [sum(q[i] for q in self.p) / 4 for i in range(3)]

    def step(self, dt, push_fn, floor):
        for k in range(4):
            push = push_fn(self.p[k])
            for i in range(3):
                self.v[k][i] += push[i]
        for k in range(4):
            for i in range(3):
                self.p[k][i] += self.v[k][i] * dt
        # collide: the lowest point against the floor; on a hit its velocity is mirrored
        # at 0.9 of its speed, the others take the average with that, all lifted to the floor
        lo = min(range(4), key=lambda k: self.p[k][2])
        if self.p[lo][2] < floor:
            sp = math.sqrt(sum(c * c for c in self.v[lo])) * 0.9
            vn = self.v[lo]
            ln = math.sqrt(sum(c * c for c in vn)) or 1
            r = [vn[0] / ln, vn[1] / ln, -vn[2] / ln]          # mirrored on the floor (n = +z)
            for k in range(4):
                if k == lo:
                    self.v[k] = [r[i] * sp for i in range(3)]
                else:
                    self.v[k] = [(self.v[k][i] + r[i] * sp) * 0.5 for i in range(3)]
            lift = floor + 0.05 - self.p[lo][2]
            for k in range(4):
                self.p[k][2] += lift
        for _ in range(2):                             # edges back to length 2
            for a, b in EDGES:
                d = [self.p[a][i] - self.p[b][i] for i in range(3)]
                ln = math.sqrt(sum(c * c for c in d)) or 1e-6
                f = (ln - 2.0) / ln
                for i in range(3):
                    self.p[a][i] -= d[i] * 0.5 * f
                    self.p[b][i] += d[i] * 0.5 * f
        for k in range(4):
            self.v[k][2] -= 32.0 * dt

    def matrix(self, started=True):
        """ClTetraBody::updateProp 0x246f80: once the body moves, the piece's matrix is
        replaced each frame by a rotation that turns the piece's Y axis onto n, the unit
        normal of the face (p0, p1, p2) - axis n x Y, angle 2 pi - acos(n . Y) (row vectors:
        Y x M = n) - and its place by the body's centre. The part matrix (with its scale)
        only holds until then."""
        if not started:
            return self.m0
        p = self.p
        u = [p[1][i] - p[0][i] for i in range(3)]
        w = [p[2][i] - p[0][i] for i in range(3)]
        n = [u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]]
        ln = math.sqrt(sum(c * c for c in n)) or 1e-9
        n = [c / ln for c in n]
        if n[1] == 0.0:
            n = [c + 0.01 for c in n]
        ax = (-n[2], 0.0, n[0])
        la = math.sqrt(ax[0] ** 2 + ax[2] ** 2) or 1e-9
        a = [c / la for c in ax]
        th = 2 * math.pi - math.acos(max(-1.0, min(1.0, n[1])))
        s, c = math.sin(th), math.cos(th)
        t = 1 - c
        r0 = [c + a[0] * a[0] * t, a[1] * a[0] * t + a[2] * s, a[2] * a[0] * t - a[1] * s]
        r1 = [a[0] * a[1] * t - a[2] * s, c + a[1] * a[1] * t, a[2] * a[1] * t + a[0] * s]
        r2 = [a[0] * a[2] * t + a[1] * s, a[1] * a[2] * t - a[0] * s, c + a[2] * a[2] * t]
        return r0 + r1 + r2 + self.centre()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("bundle")
    ap.add_argument("name")
    ap.add_argument("-o", default="out/debris")
    ap.add_argument("--blast", type=int, default=0, help="blast id (0 = Blast_Smash)")
    a = ap.parse_args()
    _, assets = bfutil.read_bundle(a.bundle)
    db = blast_db(assets)
    bl = db[a.blast]
    by = {x.hash: x for x in assets if x.hash}
    ent = [e for e in props.destroyed_links(assets) if e[2] == a.name + "_destroyed"]
    if not ent:
        sys.exit("no breakable object named %s" % a.name)
    dh, _th, _nm, pos, rot, _sc = ent[0]
    model = props.XboxProp(bytes(by[dh].data))
    r = props._rot(*rot)
    bodies = []
    for part in model.parts:
        m = part["m"]
        rows = [[m[3 * k + c] for c in range(3)] for k in range(3)]
        # piece matrix in the world: part matrix, then the prop's rotation and position
        w = [[sum(rows[k][j] * r[c][j] for j in range(3)) for c in range(3)] for k in range(3)]
        t = [sum(r[c][j] * m[9 + j] for j in range(3)) + pos[c] for c in range(3)]
        bodies.append(Body(w[0] + w[1] + w[2] + t))
    os.makedirs(a.o, exist_ok=True)
    dt, t = 1 / 30, 0.0
    print("%s: %d pieces, %s (peak %.0f, radius %.0f)" % (a.name, len(bodies), bl["BLAST_NAME"],
                                                       bl["BLAST_PEAK_PRESSURE"], bl["BLAST_MAX_RADIUS"]))
    for frame in range(int(4.0 / dt) + 1):
        if frame in (0, 3, 6, 12, 24, 60, 120):
            lines, base = [], 1
            for b, part in zip(bodies, model.parts):
                m = b.matrix(frame > 0)
                vs = list(model.vertices(part))
                for f in vs:
                    q = [f[0] * m[i] + f[1] * m[3 + i] + f[2] * m[6 + i] + m[9 + i] for i in range(3)]
                    lines.append("v %.4f %.4f %.4f\n" % tuple(q))
                for i, j, k in world.triangles(3, model.strip(part)):
                    lines.append("f %d %d %d\n" % (i + base, j + base, k + base))
                base += len(vs)
            with open(os.path.join(a.o, "%s_%03d.obj" % (a.name, frame)), "w") as fo:
                fo.write("".join(lines))
            cs = [b.centre() for b in bodies]
            print("t %.2f s: pieces up to %.1f units from the start, highest %.1f above the base" % (
                t, max(math.dist(c, pos) for c in cs), max(c[2] for c in cs) - pos[2]))
        for b in bodies:
            b.step(dt, lambda p: blast_push(bl, pos, p, t), pos[2])
        # body-body contact (ClBodyManager::collide): centres closer than 2 push apart
        for i in range(len(bodies)):
            for j in range(i + 1, len(bodies)):
                ci, cj = bodies[i].centre(), bodies[j].centre()
                d = math.dist(ci, cj)
                if 0 < d < 2.0:
                    n = [(ci[k] - cj[k]) / d for k in range(3)]
                    s = min(2.0 - d, 1.0) * 0.5
                    for k in range(4):
                        for c in range(3):
                            bodies[i].p[k][c] += n[c] * s
                            bodies[j].p[k][c] -= n[c] * s
        t += dt


if __name__ == "__main__":
    main()
