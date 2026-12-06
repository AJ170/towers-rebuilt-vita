"""glTF 2.0 writer for a skinned, animated character (chars.XboxModel + anims.AnimSet).

Coordinates: the game is Z-up; a root node rotates the character to glTF's Y-up. Joints
are the animation set's bones in order (joint index = bone index). Inverse bind matrices
are the skeleton's own (their 16 floats, row-major for row vectors, are exactly glTF's
column-major layout). Each bone node's rest transform is Bind(bone) * InvBind(parent);
an animation key (delta rotation q_d, delta translation t_d, see anims.py) becomes the
node transform  T(t_rest + R_rest t_d) * R(q_rest * q_d).
"""
import json
import math
import os
import struct

import anims


def _mat_to_quat(m):
    """Standard (column-vector) rotation matrix m[r][c] -> (x, y, z, w)."""
    tr = m[0][0] + m[1][1] + m[2][2]
    if tr > 0:
        s = math.sqrt(tr + 1.0) * 2
        q = ((m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, 0.25 * s)
    elif m[0][0] > m[1][1] and m[0][0] > m[2][2]:
        s = math.sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2
        q = (0.25 * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s)
    elif m[1][1] > m[2][2]:
        s = math.sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2
        q = ((m[0][1] + m[1][0]) / s, 0.25 * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s)
    else:
        s = math.sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2
        q = ((m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, 0.25 * s, (m[1][0] - m[0][1]) / s)
    n = math.sqrt(sum(v * v for v in q)) or 1
    return tuple(v / n for v in q)


def _qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


def _qrot(q, v):
    x, y, z, w = q
    m = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    return [sum(m[r][c] * v[c] for c in range(3)) for r in range(3)]


def rest_locals(s):
    """Per bone (translation, rotation quaternion) of the rest pose relative to the parent."""
    out = []
    for i in range(s.nbones):
        r = s.bind[i] if s.parent[i] < 0 else anims.mat_mul(s.bind[i], s.inv_bind[s.parent[i]])
        col = [[r[c * 4 + rr] for c in range(4)] for rr in range(4)]     # transpose
        out.append((r[12:15], _mat_to_quat(col)))
    return out


def anim_channels(s, an, rest):
    """-> list of (bone, path, times[], values[]) for one animation."""
    rate = an.rate or 300
    out = []
    for i in range(s.nbones):
        tr, qr = rest[i]
        if an.rot[i]:
            out.append((i, "rotation", [t / rate for t, _ in an.rot[i]],
                        [_qmul(qr, q) for _, q in an.rot[i]]))
        if an.trans[i]:
            vals = []
            for _, td in an.trans[i]:
                d = _qrot(qr, td)
                vals.append(tuple(tr[k] + d[k] for k in range(3)))
            out.append((i, "translation", [t / rate for t, _ in an.trans[i]], vals))
    return out


class _Bin:
    def __init__(self):
        self.data = bytearray()
        self.views, self.accessors = [], []

    def add(self, fmt, rows, typ, ctype, target=None, minmax=False):
        while len(self.data) % 4:
            self.data.append(0)
        off = len(self.data)
        for r in rows:
            self.data += struct.pack("<" + fmt, *(r if isinstance(r, (tuple, list)) else (r,)))
        view = {"buffer": 0, "byteOffset": off, "byteLength": len(self.data) - off}
        if target:
            view["target"] = target
        self.views.append(view)
        acc = {"bufferView": len(self.views) - 1, "componentType": ctype, "count": len(rows), "type": typ}
        if minmax:
            n = len(rows[0]) if isinstance(rows[0], (tuple, list)) else 1
            cols = [[(r[k] if n > 1 else r) for r in rows] for k in range(n)]
            acc["min"] = [min(c) for c in cols]
            acc["max"] = [max(c) for c in cols]
        self.accessors.append(acc)
        return len(self.accessors) - 1


def write(path, name, model, s, tex_files, strips_to_tris):
    """Write <path>.gltf + <path>.bin. tex_files: PNG file name per part (or None)."""
    b = _Bin()
    gl = {"asset": {"version": "2.0", "generator": "lotr-vita tools/formats/chars.py"},
          "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [], "meshes": [], "materials": [],
          "textures": [], "images": [], "samplers": [{"magFilter": 9729, "minFilter": 9987}]}
    prims = []
    img_index = {}
    for k, part in enumerate(model.parts):
        pos, nrm, uv, jt, wt = [], [], [], [], []
        for f in model.vertices(part):
            pos.append(f[0:3])
            ln = math.sqrt(f[3] ** 2 + f[4] ** 2 + f[5] ** 2) or 1
            nrm.append((f[3] / ln, f[4] / ln, f[5] / ln))
            uv.append((f[6], f[7]))
            js, ws = [0, 0, 0, 0], [0.0, 0.0, 0.0, 0.0]
            n = 0
            for reg, w in ((f[8], f[9]), (f[10], f[11])):
                if w > 0 and n < 2:
                    bone = part["palette"].get(int(reg) // 3, 0) if s else 0
                    js[n], ws[n] = bone, w
                    n += 1
            tot = sum(ws) or 1
            ws = [w / tot for w in ws]
            if not s:
                js, ws = [0, 0, 0, 0], [1.0, 0, 0, 0]
            jt.append(js)
            wt.append(ws)
        tris = [t for t in strips_to_tris(model.strip(part))]
        attrs = {"POSITION": b.add("3f", pos, "VEC3", 5126, 34962, True),
                 "NORMAL": b.add("3f", nrm, "VEC3", 5126, 34962),
                 "TEXCOORD_0": b.add("2f", uv, "VEC2", 5126, 34962)}
        if s:
            attrs["JOINTS_0"] = b.add("4B", jt, "VEC4", 5121, 34962)
            attrs["WEIGHTS_0"] = b.add("4f", wt, "VEC4", 5126, 34962)
        idx = b.add("H", [i for t in tris for i in t], "SCALAR", 5123, 34963)
        mat = {"name": "%s_part%d" % (name, k), "pbrMetallicRoughness": {
            "baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0, "roughnessFactor": 1}}
        if tex_files and k < len(tex_files) and tex_files[k]:
            fn = tex_files[k]
            if fn not in img_index:
                gl["images"].append({"uri": fn})
                gl["textures"].append({"source": len(gl["images"]) - 1, "sampler": 0})
                img_index[fn] = len(gl["textures"]) - 1
            mat["pbrMetallicRoughness"]["baseColorTexture"] = {"index": img_index[fn]}
            mat["alphaMode"] = "MASK"
        gl["materials"].append(mat)
        prims.append({"attributes": attrs, "indices": idx, "material": len(gl["materials"]) - 1})
    gl["meshes"].append({"name": name, "primitives": prims})
    root = {"name": "Z_up_to_Y_up", "rotation": [-math.sqrt(0.5), 0, 0, math.sqrt(0.5)], "children": []}
    gl["nodes"].append(root)
    mesh_node = {"name": name, "mesh": 0}
    if s:
        rest = rest_locals(s)
        first = 1
        for i in range(s.nbones):
            t, q = rest[i]
            gl["nodes"].append({"name": "bone%02d" % i, "translation": list(t), "rotation": list(q)})
        for i in range(s.nbones):
            p = s.parent[i]
            if p < 0:
                root["children"].append(first + i)
            else:
                gl["nodes"][first + p].setdefault("children", []).append(first + i)
        ibm = b.add("16f", [s.inv_bind[i] for i in range(s.nbones)], "MAT4", 5126)
        gl["skins"] = [{"joints": [first + i for i in range(s.nbones)], "inverseBindMatrices": ibm}]
        mesh_node["skin"] = 0
        gl["animations"] = []
        for slot, an in sorted(s.anims.items()):
            samplers, channels = [], []
            for bone, path_, times, vals in anim_channels(s, an, rest):
                ti = b.add("f", times, "SCALAR", 5126, None, True)
                vi = b.add("%df" % (4 if path_ == "rotation" else 3), vals,
                           "VEC4" if path_ == "rotation" else "VEC3", 5126)
                samplers.append({"input": ti, "output": vi, "interpolation": "LINEAR"})
                channels.append({"sampler": len(samplers) - 1,
                                 "target": {"node": first + bone, "path": path_}})
            if channels:
                gl["animations"].append({"name": "anim%03d" % slot, "samplers": samplers, "channels": channels})
        if not gl["animations"]:
            del gl["animations"]
    gl["nodes"].append(mesh_node)
    root["children"].append(len(gl["nodes"]) - 1)
    for key in ("textures", "images"):
        if not gl[key]:
            del gl[key]
    if "textures" not in gl:
        del gl["samplers"]
    binname = os.path.basename(path) + ".bin"
    gl["buffers"] = [{"uri": binname, "byteLength": len(b.data)}]
    gl["bufferViews"] = b.views
    gl["accessors"] = b.accessors
    with open(path + ".bin", "wb") as f:
        f.write(b.data)
    with open(path + ".gltf", "w") as f:
        json.dump(gl, f, separators=(",", ":"))
    return gl


def verify(s, an, tick):
    """Check the glTF node maths against anims.AnimSet.skin_matrices: max element error."""
    rest = rest_locals(s)
    ref = s.skin_matrices(an, tick)
    glob = []
    worst = 0.0
    for i in range(s.nbones):
        tr, qr = rest[i]
        qd, td = an.sample(i, tick)
        q = _qmul(qr, qd)
        d = _qrot(qr, td)
        t = [tr[k] + d[k] for k in range(3)]
        local = anims.quat_mat(*q)          # row-vector form of R(q)
        local[12:15] = t
        g = local if s.parent[i] < 0 else anims.mat_mul(local, glob[s.parent[i]])
        glob.append(g)
        skin = anims.mat_mul(s.inv_bind[i], g)
        worst = max(worst, max(abs(skin[k] - ref[i][k]) for k in range(16)))
    return worst
