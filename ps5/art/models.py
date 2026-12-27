"""Runs inside Blender (bpy). Turns the downloaded and scripted models into art/out/geo.npz + geo.json."""
import bpy, bmesh, glob, json, math, pathlib, re, sys
import numpy as np
from mathutils import Matrix, Vector

ROOT = pathlib.Path(__file__).resolve().parent.parent / '.toolchain/art'
SRC, OUT = ROOT / 'src', ROOT / 'out'
OUT.mkdir(exist_ok=True)
AXES = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], np.float32)  # Blender Z-up to game Y-up; faces that look at -Y end up at +Z

V = np.dtype([('p', 'f4', 3), ('n', 'i2', 4), ('t', 'i2', 4), ('uv', 'f4', 2), ('j', 'u1', 4), ('w', 'u1', 4)])
verts, indices, meshes, subs, mats, skeletons, clips = [], [], [], [], {}, [], []
nv = ni = 0

def reset(): bpy.ops.wm.read_factory_settings(use_empty=True)

def material(name, **kw):
    if name not in mats: mats[name] = dict(name=name, **kw)
    return name

def emit(name, parts, skel=-1):
    """parts: list of (positions, normals, tangents, uvs, joints, weights, triangles by corner index, material)"""
    global nv, ni
    lo, hi, first = np.full(3, 1e9), np.full(3, -1e9), len(subs)
    for p, n, t, uv, j, w, mat in parts:
        v = np.zeros(len(p), V)
        v['p'], v['uv'] = p, uv
        v['n'][:, :3] = np.clip(n, -1, 1) * 32767
        v['t'] = np.clip(t, -1, 1) * 32767
        if j is not None: v['j'], v['w'] = j, w
        raw = v.view('V%d' % V.itemsize).ravel()
        uniq, inverse = np.unique(raw, return_inverse=True)
        verts.append(uniq.view(V)); indices.append(inverse.astype('u4').ravel())
        subs.append(dict(first=ni, count=len(inverse), base=nv, mat=mat))
        ni += len(inverse); nv += len(uniq)
        lo, hi = np.minimum(lo, p.min(0)), np.maximum(hi, p.max(0))
    meshes.append(dict(name=name, sub=first, subs=len(subs) - first, skel=skel, lo=lo.tolist(), hi=hi.tolist()))
    print(f'  {name}: {sum(s["count"] for s in subs[first:]) // 3} triangles, size {np.round(hi - lo, 2).tolist()}')

def lod(name, parts, ratio):
    """A decimated copy, kept material by material so sub-meshes match the original's order."""
    out = []
    for p, n, t, uv, j, w, mat in parts:
        q, inverse = np.unique(np.round(p, 4), axis=0, return_inverse=True)
        tris = inverse.ravel().reshape(-1, 3)
        good = (tris[:, 0] != tris[:, 1]) & (tris[:, 1] != tris[:, 2]) & (tris[:, 0] != tris[:, 2])
        tris, cuv = tris[good], uv.reshape(-1, 3, 2)[good].reshape(-1, 2)
        me = bpy.data.meshes.new('lod'); me.from_pydata(q.tolist(), [], tris.tolist())
        if len(me.polygons) != len(tris): out.append((p, n, t, uv, j, w, mat)); continue
        me.uv_layers.new().data.foreach_set('uv', (cuv * [1, -1] + [0, 1]).astype('f4').ravel())
        o = bpy.data.objects.new('lod', me); bpy.context.collection.objects.link(o)
        d = o.modifiers.new('d', 'DECIMATE'); d.ratio = ratio
        bpy.context.view_layer.update()
        e = o.evaluated_get(bpy.context.evaluated_depsgraph_get()); m2 = bpy.data.meshes.new_from_object(e)
        m2.set_sharp_from_angle(angle=math.radians(40)); o2 = bpy.data.objects.new('lod2', m2); bpy.context.collection.objects.link(o2); bpy.context.view_layer.update()
        c = corners(o2, Matrix(np.vstack([np.c_[AXES.T, [0, 0, 0]], [0, 0, 0, 1]]).tolist()), lambda _: mat)
        out.append(c[0] if c else (p, n, t, uv, j, w, mat))
        for x in (o, o2): bpy.data.objects.remove(x)
    emit(name, out)

def emit_all(name, parts):
    emit(name, parts)
    n = sum(len(p[0]) for p in parts) // 3
    if n > 700: lod(name + '~1', parts, .3 if n > 1500 else .4); lod(name + '~2', parts, .06 if n > 4000 else .12)

def corners(obj, matrix, matname, joints=None):
    """Splits an evaluated object into per-material corner arrays."""
    me = obj.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh() if joints is None else obj.data
    if not me.uv_layers: me.uv_layers.new()
    me.calc_loop_triangles()
    try: me.calc_tangents()
    except RuntimeError: pass
    nl, nt = len(me.loops), len(me.loop_triangles)
    co = np.zeros(len(me.vertices) * 3, 'f4'); me.vertices.foreach_get('co', co); co = co.reshape(-1, 3)
    lv = np.zeros(nl, 'i4'); me.loops.foreach_get('vertex_index', lv)
    no = np.zeros(nl * 3, 'f4'); me.corner_normals.foreach_get('vector', no); no = no.reshape(-1, 3)
    ta = np.zeros(nl * 3, 'f4'); me.loops.foreach_get('tangent', ta); ta = ta.reshape(-1, 3)
    bs = np.zeros(nl, 'f4'); me.loops.foreach_get('bitangent_sign', bs)
    uv = np.zeros(nl * 2, 'f4'); me.uv_layers.active.data.foreach_get('uv', uv); uv = uv.reshape(-1, 2)
    tl = np.zeros(nt * 3, 'i4'); me.loop_triangles.foreach_get('loops', tl)
    tm = np.zeros(nt, 'i4'); me.loop_triangles.foreach_get('material_index', tm)
    m = np.array(matrix, 'f4')
    rot = AXES @ m[:3, :3]
    nrm = AXES @ np.linalg.inv(m[:3, :3]).T
    flip = np.linalg.det(m[:3, :3]) < 0
    unit = lambda a: a / np.maximum(np.linalg.norm(a, axis=1, keepdims=True), 1e-9)
    P, N, T = co @ rot.T + AXES @ m[:3, 3], unit(no @ nrm.T), unit(ta @ rot.T)
    out = []
    for k in range(max(1, len(me.materials))):
        l = tl.reshape(-1, 3)[tm == k]
        if not len(l): continue
        name = matname(me.materials[k].name if len(me.materials) and me.materials[k] else '')
        if not name: continue
        l = (l[:, ::-1] if flip else l).ravel()
        vi = lv[l]
        out.append((P[vi], N[l], np.c_[T[l], bs[l] * (-1 if flip else 1)], np.c_[uv[l, 0], 1 - uv[l, 1]],
                    joints[0][vi] if joints else None, joints[1][vi] if joints else None, name))
    return out

def merge(parts):
    by = {}
    for p in parts: by.setdefault(p[6], []).append(p)
    return [tuple(None if q[0][i] is None else np.concatenate([x[i] for x in q]) for i in range(6)) + (m,) for m, q in by.items()]

# ---------------------------------------------------------------- scanned props

def prop(out, asset, pick='', drop=None, faces=0, turn=0, scale=1, origin='base', offset=(0, 0, 0), tint=False):
    reset()
    bpy.ops.import_scene.gltf(filepath=str(SRC / f'ph/{asset}/{asset}.gltf'))
    objs = [o for o in bpy.data.objects if o.type == 'MESH' and re.search(pick, o.name) and not (drop and re.search(drop, o.name))]
    total = sum(len(p.vertices) - 2 for o in objs for p in o.data.polygons)
    if faces and total > faces:
        for o in objs:
            d = o.modifiers.new('d', 'DECIMATE'); d.ratio = faces / total
    bpy.context.view_layer.update()
    pts = np.array([o.matrix_world @ Vector(c) for o in objs for c in o.bound_box])
    lo, hi = pts.min(0), pts.max(0)
    centre = (lo + hi) / 2
    if origin == 'base': centre[2] = lo[2]
    if origin == 'none': centre[:] = 0
    place = Matrix.Translation(offset) @ Matrix.Rotation(turn, 4, 'Z') @ Matrix.Scale(scale, 4) @ Matrix.Translation(-Vector(centre))
    def mat(n):
        n = re.sub(r'\.\d+$', '', n)
        m = bpy.data.materials.get(n)
        if 'glass' in n: return material('glass', color=[.5, .6, .62, 1], rough=.08, metal=0)
        if 'bulb' in n: return material('bulb', color=[1, .8, .5, 1], rough=.4, metal=0, emissive=14)
        files = {}
        for kind in ('diff', 'nor_gl', 'arm'):
            f = [x for x in sorted((SRC / f'ph/{asset}/textures').glob(f'*{kind}*')) if re.sub(r'_(diff|nor_gl|arm)_\dk$', '', x.stem) in (n, n.replace('.', '_'))]
            if not f:
                want = [x.image.filepath for x in m.node_tree.nodes if x.type == 'TEX_IMAGE' and x.image] if m and m.node_tree else []
                f = [SRC / f'ph/{asset}/textures' / pathlib.Path(w).name for w in want if kind in w]
            files[kind] = str(f[0]) if f else None
        return material(n, diff=files['diff'], nor=files['nor_gl'], arm=files['arm'], tint=tint, cutout='wire' in n)
    emit_all(out, merge([c for o in objs for c in corners(o, place @ o.matrix_world, mat)]))

def props():
    q = math.pi / 2
    prop('pistol', 'service_pistol', r'(pistol|slide|trigger|hammer)_a', turn=-q, origin='none')
    prop('ammo_box', 'ammo_box', scale=2.0)
    prop('crate', 'wooden_military_crate', faces=6000, scale=1.0)
    prop('crate_small', 'wooden_crate_02', turn=q)
    prop('crate_old', 'old_military_crate', r'_a$', faces=8000)
    prop('crate_box', 'wooden_crate_01', faces=3000)
    prop('barrel', 'Barrel_01')
    prop('barrel_rust', 'barrel_03')
    prop('barrier', 'concrete_road_barrier_02', faces=5000)
    prop('medkit', 'medical_box', turn=0)
    prop('grenade', 'stick_grenade')
    prop('fence', 'modular_chainlink_fence', r'fence_double$')
    prop('fence_post', 'modular_chainlink_fence', r'fence_post$')
    prop('floodlight', 'flood_lights', r'standing_double_a', faces=9000)
    prop('buoy', 'ocean_buoy', faces=5000, origin='none')
    prop('lifebuoy', 'lifebuoy', faces=4000, origin='centre')
    prop('generator', 'portable_generator', faces=10000)
    prop('tyre', 'old_tyre', origin='centre')
    prop('propane', 'propane_tank')
    prop('handtruck', 'hand_truck', faces=6000)
    prop('carton', 'cardboard_box_01', faces=2500, scale=1.6)
    prop('utility_box', 'utility_box_01')
    prop('shutter', 'rollershutter_door', r'door$')
    prop('car', 'covered_car')
    prop('wall_light', 'security_light', origin='none')
    prop('overhead_crane', 'overhead_crane', faces=45000, origin='none')
    prop('trash_can', 'metal_trash_can', r'rust', drop='lid')
    prop('tote', 'industrial_pastic_container')
    prop('street_lamp', 'street_lamp_01', faces=12000)
    prop('sandbag', 'cement_bag')
    prop('toolbox', 'metal_toolbox', faces=5000)
    prop('hanging_light', 'caged_hanging_light', faces=6000, origin='none')

def rifle():
    reset()
    bpy.ops.wm.open_mainfile(filepath=str(SRC / 'akm/akm54.blend'))
    d = ROOT / 'src/akm/tex'; d.mkdir(exist_ok=True)
    for im in bpy.data.images:
        if im.name.startswith('Material_'):
            f = d / im.name
            if not f.exists(): f.write_bytes(im.packed_file.data)
    o = bpy.data.objects['AKM']
    t = lambda k: str(d / f'Material_{k}.png')
    name = material('akm', diff=t('BaseColor'), nor=t('Normal'), rough_map=t('Roughness'), metal_map=t('Metallic'), ao_map=t('AmbientOcclusion'), size=2048)
    m = o.matrix_world
    pts = np.array([m @ Vector(c) for c in o.bound_box]); print('  akm bounds', pts.min(0), pts.max(0))
    emit_all('rifle', merge(corners(o, Matrix.Rotation(-math.pi / 2, 4, 'Z') @ m, lambda n: name)))

# ---------------------------------------------------------------- gunship (AC3D)

def gunship():
    """FlightGear's Mi-24 (GPL-2.0+)."""
    reset()
    lines = iter((SRC / 'mi24/mi24.ac').read_text(errors='replace').splitlines())
    next(lines)
    colours, objs = [], []
    skip = re.compile(r'glass|vitre|HDR|light$|lampe|air$', re.I)
    def block(offset):
        name, verts_, rep, loc, crease = '', [], (1, 1), offset, 45
        faces = []
        for line in lines:
            k, _, rest = line.partition(' ')
            if k == 'name': name = rest.strip('"')
            elif k == 'loc': loc = offset + np.array([float(x) for x in rest.split()])
            elif k == 'data': next(lines)
            elif k == 'crease': crease = float(rest)
            elif k == 'numvert': verts_ = [np.array([float(x) for x in next(lines).split()]) + loc for _ in range(int(rest))]
            elif k == 'numsurf':
                for _ in range(int(rest)):
                    flag = int(next(lines).split()[1], 16); mat = 0; l = next(lines)
                    if l.startswith('mat'): mat = int(l.split()[1]); l = next(lines)
                    refs = [next(lines).split() for _ in range(int(l.split()[1]))]
                    if flag & 15 == 0 and len(refs) > 2: faces.append((mat, flag, [(int(a), float(b), float(c)) for a, b, c in refs]))
            elif k == 'kids':
                if faces: objs.append((name, verts_, faces, crease))
                for _ in range(int(rest)):
                    next(lines); block(loc)
                return
    for line in lines:
        if line.startswith('MATERIAL'): colours.append([float(x) for x in re.search(r'rgb ([\d. -]+?) +amb', line)[1].split()])
        elif line.startswith('OBJECT world'): block(np.zeros(3)); break
    parts, bounds = {}, []
    body = lambda n: 'glass' if re.search(r'vitre|glass', n, re.I) else 'hind'
    material('hind', diff=str(SRC / 'mi24/texture.png'), rough=.55, metal=.1, tint=True)
    material('hind_dark', color=[.05, .055, .06, 1], rough=.6, metal=.5)
    material('hind_glass', color=[.015, .02, .025, 1], rough=.06, metal=0)
    for name, vs, faces, crease in objs:
        if name.startswith('HDR') or name in ('air', 'headlight.glass'): continue
        me = bpy.data.meshes.new(name); bm = bmesh.new(); uvl = bm.loops.layers.uv.new()
        bv = [bm.verts.new((-v[0], v[2], v[1])) for v in vs]  # nose along -Y
        for mat, flag, refs in faces:
            try: f = bm.faces.new([bv[a] for a, _, _ in refs])
            except ValueError: continue
            f.smooth = bool(flag & 16)
            for l, (_, a, b) in zip(f.loops, refs): l[uvl].uv = (a, b)
        bmesh.ops.triangulate(bm, faces=bm.faces)
        bm.to_mesh(me); bm.free()
        me.set_sharp_from_angle(angle=math.radians(min(crease, 45)))
        o = bpy.data.objects.new(name, me); bpy.context.collection.objects.link(o)
        bounds.append((name, np.array(vs).min(0).round(2).tolist(), np.array(vs).max(0).round(2).tolist()))
    for b in bounds: print('   ', *b)
    bpy.context.view_layer.update()
    glass = re.compile(r'vitre', re.I); dark = re.compile(r'gsh|gun|axe|roue|noze|IR|sortie|entree|trous|antenne|cables', re.I)
    everything = [c for o in bpy.data.objects for c in corners(o, Matrix.Rotation(math.pi / 2, 4, 'Z'), lambda n, o=o: 'hind_glass' if glass.search(o.name) else 'hind')]
    emit('hind', merge(everything))

# ---------------------------------------------------------------- scripted models

class Shape:
    def __init__(self): self.bm = bmesh.new(); self.uv = self.bm.loops.layers.uv.new(); self.names = []
    def slot(self, m):
        if m not in self.names: self.names.append(m)
        return self.names.index(m)
    def faces(self, fs, mat, scale=1 / 3, uv=None):
        for f in fs:
            f.material_index = self.slot(mat)
            f.normal_update()
            n = f.normal; a = max(range(3), key=lambda i: abs(n[i]))
            for l in f.loops:
                c = l.vert.co
                l[self.uv].uv = uv(c) if uv else ((c[1], c[2]) if a == 0 else (c[0], c[2]) if a == 1 else (c[0], c[1]))
                if not uv: l[self.uv].uv *= scale
    def box(self, at, size, mat, bevel=0.0, rot=None, scale=1 / 3):
        r = bmesh.ops.create_cube(self.bm, size=1)
        vs = r['verts']
        bmesh.ops.scale(self.bm, vec=size, verts=vs)
        if bevel:
            es = list({e for v in vs for e in v.link_edges})
            b = bmesh.ops.bevel(self.bm, geom=es, offset=bevel, segments=2, affect='EDGES', profile=.7)
            vs = list({v for f in b['faces'] for v in f.verts} | {v for v in vs if v.is_valid})
        if rot: bmesh.ops.transform(self.bm, matrix=rot.to_4x4(), verts=vs)
        bmesh.ops.translate(self.bm, vec=at, verts=vs)
        self.faces({f for v in vs for f in v.link_faces}, mat, scale)
    def beam(self, a, b, w, mat, h=None):
        a, b = Vector(a), Vector(b); d = b - a
        self.box((a + b) / 2, (w, h or w, d.length), mat, rot=d.to_track_quat('Z', 'X').to_matrix())
    def tube(self, a, b, r, mat, seg=16, r2=None, caps=True):
        a, b = Vector(a), Vector(b); d = b - a
        vs = bmesh.ops.create_cone(self.bm, cap_ends=caps, segments=seg, radius1=r, radius2=r if r2 is None else r2, depth=d.length)['verts']
        bmesh.ops.transform(self.bm, matrix=Matrix.Translation((a + b) / 2) @ d.to_track_quat('Z', 'X').to_matrix().to_4x4(), verts=vs)
        fs = {f for v in vs for f in v.link_faces}
        self.faces(fs, mat)
        for f in fs: f.smooth = len(f.verts) == 4
    def sheet(self, points, mat, uv, smooth=False):
        """points: grid [i][j] of positions"""
        g = [[self.bm.verts.new(p) for p in row] for row in points]
        fs = [self.bm.faces.new((g[i][j], g[i + 1][j], g[i + 1][j + 1], g[i][j + 1])) for i in range(len(g) - 1) for j in range(len(g[0]) - 1)]
        self.faces(fs, mat, uv=uv)
        for f in fs: f.smooth = smooth
    def emit(self, name, turn=0, angle=40):
        me = bpy.data.meshes.new(name); self.bm.normal_update(); self.bm.to_mesh(me); self.bm.free()
        for n in self.names: me.materials.append(bpy.data.materials.get(n) or bpy.data.materials.new(n))
        me.set_sharp_from_angle(angle=math.radians(angle))
        o = bpy.data.objects.new(name, me); bpy.context.collection.objects.link(o); bpy.context.view_layer.update()
        emit_all(name, merge(corners(o, Matrix.Rotation(turn, 4, 'Z'), lambda n: n)))

def tex(n): return {k: str(SRC / f'tex/{n}_{v}.jpg') for k, v in (('diff', 'diff'), ('nor', 'nor'), ('arm', 'arm'))}

def surfaces():
    material('paint', **tex('rusty_painted_metal'), tint=True, paint=True)
    material('steel', **tex('metal_plate'))
    material('plate', **tex('blue_metal_plate'), tint=True, paint=True)
    material('sheet', **tex('box_profile_metal_sheet'), tint=True, paint=True)
    material('corrugated', **tex('corrugated_iron'))
    material('greenmetal', **tex('green_metal_rust'), tint=True, paint=True)
    material('asphalt', **tex('asphalt_02'))
    material('floor', **tex('hangar_concrete_floor'))
    material('concrete', **tex('concrete_wall_008'))
    material('worn', **tex('concrete_floor_worn_001'))
    material('planks', **tex('weathered_planks'))
    material('rubber', color=[.022, .022, .024, 1], rough=.85, metal=0)
    material('gunmetal', color=[.045, .047, .052, 1], rough=.42, metal=.85)
    material('polymer', color=[.03, .03, .032, 1], rough=.62, metal=0)
    material('chrome', color=[.6, .6, .62, 1], rough=.25, metal=1)
    material('glossblack', color=[.012, .014, .018, 1], rough=.08, metal=0)
    material('lamp', color=[1, .86, .62, 1], rough=.5, metal=0, emissive=22)
    material('lamp_red', color=[1, .06, .03, 1], rough=.5, metal=0, emissive=16)
    material('flat', color=[1, 1, 1, 1], rough=.7, metal=0, tint=True)
    material('white', color=[.66, .64, .6, 1], rough=.45, metal=0)
    material('glow', color=[1, 1, 1, 1], rough=.7, metal=0, tint=True, emissive=1)
    for i in range(4): material(f'brand{i}', diff=f'gen:brand{i}', nor=f'gen:brandn', arm=f'gen:branda', tint=True)

def containers():
    L, W, H = 6.06, 2.44, 2.6
    for brand in range(4):
        reset(); s = Shape(); side = f'brand{brand}'
        post = .16
        for x in (-1, 1):
            for y in (-1, 1): s.box((x * (L / 2 - post / 2), y * (W / 2 - post / 2), H / 2), (post, post, H - .02), 'paint', .012)
        for y in (-1, 1):
            s.box((0, y * (W / 2 - .04), .09), (L - .3, .08, .15), 'paint', .008)
            s.box((0, y * (W / 2 - .04), H - .06), (L - .3, .08, .09), 'paint', .008)
        for x in (-1, 1):
            s.box((x * (L / 2 - .05), 0, .09), (.1, W - .3, .15), 'paint', .008)
            s.box((x * (L / 2 - .05), 0, H - .07), (.1, W - .3, .12), 'paint', .008)
            for y in (-1, 1):
                for z in (.06, H - .06): s.box((x * (L / 2 - .085), y * (W / 2 - .078), z), (.19, .172, .12), 'steel', .01)
        # corrugated walls: trapezoid waves, 278 mm pitch, 36 mm deep
        def wave(length, pitch, depth):
            n = round(length / pitch); p = length / n; out = []
            for i in range(n): out += [(i * p, 0), (i * p + p * .25, 0), (i * p + p * .5, depth), (i * p + p * .75, depth)]
            return out + [(length, 0)]
        l0, z0, z1 = L - 2 * post + .02, .16, H - .1
        for y in (-1, 1):
            w = [(-l0 / 2 + a, y * (W / 2 - .012 - d)) for a, d in wave(l0, .278, .036)]
            if y > 0: w = w[::-1]
            s.sheet([[(x, yy, z) for z in (z0, z1)] for x, yy in w], side, lambda c, y=y: ((c[0] * -y) / l0 + .5, 1 - (c[2] - z0) / (z1 - z0)) if 0 else (((-c[0] if y > 0 else c[0]) / l0 + .5), (c[2] - z0) / (z1 - z0)))
        e0 = W - 2 * post + .02
        w = [(-L / 2 + .012 + d, e0 / 2 - a) for a, d in wave(e0, .25, .036)]
        s.sheet([[(x, y, z) for z in (z0, z1)] for x, y in w], 'paint', lambda c: (c[1] / 3, c[2] / 3))
        w = [(a - l0 / 2, H - .035 - d) for a, d in wave(l0, .21, .02)]
        s.sheet([[(x, y, z) for y in (-W / 2 + .07, W / 2 - .07)] for x, z in w], 'paint', lambda c: (c[0] / 3, c[1] / 3))
        # doors
        x = L / 2 - .045
        for y in (-1, 1):
            s.box((x, y * e0 / 4, H / 2 + .02), (.05, e0 / 2 - .01, H - .36), 'paint', .008)
            for z in (.62, 1.3, 1.98): s.box((x + .026, y * e0 / 4, z), (.02, e0 / 2 - .16, .5), 'paint', .01)
            for k in (.12, .36):
                yy = y * (e0 / 2 * (k * 1.6 + .06)); s.tube((x + .07, yy, .17), (x + .07, yy, H - .15), .017, 'chrome', 10)
                for z in (.25, .95, 1.75, 2.35): s.box((x + .055, yy, z), (.05, .09, .05), 'steel', .006)
                s.box((x + .085, yy + y * .13, 1.12), (.018, .3, .035), 'steel', .005)
            for z in (.4, .95, 1.6, 2.2): s.box((x + .02, y * (e0 / 2 + .015), z), (.045, .09, .12), 'steel', .006)
        s.emit(f'container{brand}')

def crane():
    reset(); s = Shape()
    leg, H = 1.1, 34
    for x in (-7, 7):
        for y in (-5, 5):
            s.box((x, y, H / 2 + 1), (leg, leg, H - 2), 'paint', .05)
            s.box((x, y, .9), (2.6, 1, .7), 'steel', .05)
            for k in (-.8, .8): s.tube((x + k, y - .3, .45), (x + k, y + .3, .45), .45, 'steel', 20)
        for z in (11, 22): s.box((x, 0, z), (.7, 9.6, .8), 'paint', .04)
        s.beam((x, -5, 11), (x, 5, 22), .45, 'paint'); s.beam((x, 5, 0.8), (x, -5, 11), .45, 'paint'); s.beam((x, -5, 22), (x, 5, 33), .45, 'paint')
    for y in (-5, 5): s.box((0, y, H), (15.2, 1.2, 1.8), 'paint', .05); s.box((0, y, 14), (13, .6, .9), 'paint', .04)
    # lattice boom
    x0, x1 = -14, 40
    for y in (-1.6, 1.6):
        for z in (36, 38.6): s.beam((x0, y, z), (x1, y, z), .28, 'paint')
        n = 22
        for i in range(n):
            a, b = x0 + (x1 - x0) * i / n, x0 + (x1 - x0) * (i + 1) / n
            s.beam((a, y, 36), (b, y, 38.6) if i % 2 == 0 else (b, y, 36), .12, 'paint') if i % 2 == 0 else s.beam((a, y, 38.6), (b, y, 36), .12, 'paint')
            s.beam((a, y, 36), (a, y, 38.6), .1, 'paint')
            if y > 0: s.beam((a, -1.6, 36), (b, 1.6, 36), .1, 'paint'); s.beam((a, -1.6, 38.6), (a, 1.6, 38.6), .1, 'paint')
    for y in (-1.6, 1.6): s.beam((-5, y, 36), (0, 0, 50), .5, 'paint'); s.beam((5, y, 36), (0, 0, 50), .5, 'paint'); s.tube((0, 0, 49.8), (36, y, 38.6), .06, 'steel', 6); s.tube((0, 0, 49.8), (18, y, 38.6), .06, 'steel', 6); s.tube((0, 0, 49.8), (-13, y, 38.6), .06, 'steel', 6)
    s.box((-9, 0, 40.4), (8, 4.2, 3.4), 'sheet', .05); s.box((16, 0, 35), (3, 3, 1), 'steel', .05)
    s.box((13.4, 0, 33.6), (2.2, 2, 2.2), 'plate', .06); s.box((14.52, 0, 33.6), (.04, 1.7, 1.4), 'glossblack')
    for y in (-.9, .9): s.tube((16, y, 34.6), (16, y, 22), .03, 'steel', 6)
    s.box((16, 0, 21.8), (6, 2.4, .35), 'paint', .03)
    s.box((0, 0, 50.4), (.4, .4, .3), 'lamp_red')
    s.emit('crane')

def ship():
    """Freighter hull: bow towards -Y in Blender (+Z in game), waterline at 0, starboard faces the pier."""
    reset(); s = Shape()
    L, B, D = 98, 15, 8.4
    rows = []
    for i in range(41):
        t = i / 40; y = -L / 2 + L * t
        bow = min(1, t / .16); stern = min(1, (1 - t) / .1)
        full = (1 - (1 - bow) ** 2.2) * (.72 + .28 * min(1, stern * 1.6))
        rows.append([(side * B / 2 * full * (.55 + .45 * min(1, h * 2.4)) if h < 1 else side * B / 2 * min(1, full + .05 * (1 - bow)), y - (1 - bow) * h * 3.2, -2.2 + (D + 2.2 + (1 - bow) ** 2 * 2.6) * h) for side, h in [(1, 1), (1, .8), (1, .5), (1, .25), (1, 0), (-1, 0), (-1, .25), (-1, .5), (-1, .8), (-1, 1)]])
    red, dark = 'paint', 'plate'
    s.sheet(rows, 'plate', lambda c: (c[1] / 6, c[2] / 6), smooth=True)
    s.sheet([[(p[0][0], p[0][1], p[0][2] - .4), (p[-1][0], p[-1][1], p[-1][2] - .4)] for p in rows], 'steel', lambda c: (c[0] / 3, c[1] / 3))
    for a, b in zip(rows, rows[1:]):
        for k in (0, -1): s.beam(a[k], b[k], .22, 'flat'); s.beam(Vector(a[k]) + Vector((0, 0, 1)), Vector(b[k]) + Vector((0, 0, 1)), .05, 'steel'); s.beam(a[k], Vector(a[k]) + Vector((0, 0, 1)), .05, 'steel')
    # superstructure at the stern
    y = L / 2 - 14
    for k in range(5):
        w, d = 13 - k * .5, 11 - k * .7
        s.box((0, y, D + 1.4 + k * 2.7), (w, d, 2.66), 'white', .06)
        s.box((0, y, D + 2.76 + k * 2.7), (w + 1.2, d + 1.2, .12), 'white', .02)
        for x in np.arange(-w / 2 + 1, w / 2 - .5, 1.5):
            s.box((x, y - d / 2 - .01, D + 1.7 + k * 2.7), (.7, .06, .8 if k < 4 else 1.2), 'glossblack' if (k * 3 + int(x * 2)) % 4 else 'lamp')
        for yy in np.arange(y - d / 2 + 1, y + d / 2, 1.6):
            for x in (-1, 1): s.box((x * (w / 2 + .01), yy, D + 1.7 + k * 2.7), (.06, .7, .8), 'glossblack' if (k + int(yy)) % 3 else 'lamp')
    s.box((0, y - 4, D + 14.6), (15.5, 2.4, .2), 'white', .02)
    s.tube((0, y + 2.5, D + 14), (0, y + 3.2, D + 19), 1.5, 'plate', 20, 1.2)
    s.tube((0, y - 2, D + 14), (0, y - 2, D + 22), .16, 'white', 8); s.box((0, y - 2, D + 19), (4, .15, .25), 'white'); s.box((0, y - 2, D + 22), (.25, .25, .25), 'lamp_red')
    s.emit('ship')

def truck():
    """Box truck seen from behind and from the side; front at -Y (+Z in game)."""
    reset(); s = Shape()
    s.box((0, 1.0, 2.45), (2.5, 8, 2.7), 'white', .03)
    for x in (-1, 1):
        s.box((x * 1.255, 1, 1.13), (.03, 8, .08), 'steel'); s.box((x * 1.255, 1, 3.77), (.03, 8, .08), 'steel')
        for y in np.arange(-2.8, 5, .62): s.box((x * 1.256, y, 2.45), (.02, .04, 2.6), 'white')
        s.box((x * .45, .2, .85), (.12, 10.6, .25), 'gunmetal')
        s.box((x * .62, 5.02, 2.4), (1.2, .03, 2.5), 'white', .01)
        for k in (.3, .9): s.tube((x * k, 5.07, 1.15), (x * k, 5.07, 3.7), .018, 'chrome', 8)
        s.box((x * 1.0, 5.05, .95), (.3, .06, .14), 'lamp_red')
        s.box((x * 1.2, 1.2, .72), (.05, 2.6, .42), 'steel')
    s.box((0, 5.1, .55), (2.4, .1, .12), 'paint')
    # cab
    prof = [(-3.35, .55), (-3.35, 3.05), (-3.7, 3.15), (-4.9, 2.95), (-5.35, 1.75), (-5.5, 1.55), (-5.55, .55)]
    g = [[(x, y, z) for x in (-1.2, 1.2)] for y, z in prof + prof[:1]]
    s.sheet(g, 'plate', lambda c: (c[0] / 3, c[2] / 3))
    for x in (-1.2, 1.2):
        f = s.bm.faces.new([s.bm.verts.new((x, y, z)) for y, z in (prof if x > 0 else prof[::-1])]); s.faces([f], 'plate')
        s.box((x * 1.004, -4.25, 2.3), (.02, 1.1, .75), 'glossblack', .01); s.box((x * 1.14, -4.95, 2.25), (.18, .1, .5), 'gunmetal', .02)
    s.sheet([[(x, -4.955, 2.84), (x, -5.325, 1.86)] for x in (1.05, -1.05)], 'glossblack', lambda c: (c[0], c[2]))
    s.sheet([[(x, -5.325, 1.86), (x, -4.955, 2.84)] for x in (1.05, -1.05)], 'glossblack', lambda c: (c[0], c[2]))
    s.box((0, -5.56, 1.05), (1.5, .06, .55), 'gunmetal', .02)
    for x in (-1, 1): s.box((x * .95, -5.57, .85), (.32, .06, .2), 'chrome', .01)
    s.box((0, -5.58, .5), (2.45, .2, .3), 'gunmetal', .03)
    for y in (-4.45, 2.6, 3.75):
        for x in (-1, 1):
            s.tube((x * .82, y, .5), (x * 1.17, y, .5), .5, 'rubber', 28); s.tube((x * 1.1, y, .5), (x * 1.18, y, .5), .29, 'chrome', 20)
            s.box((x * 1.0, y, 1.06), (.42, 1.15, .05), 'gunmetal', .01)
    s.emit('truck')

def warehouse_frame():
    reset(); s = Shape()  # one portal frame, 28 m span along Y, 9 m high
    for y in (-13.8, 13.8):
        for k in (-.14, .14): s.box((k, y, 4.4), (.025, .34, 8.8), 'plate')
        s.box((0, y, 4.4), (.28, .02, 8.8), 'plate')
    for a, b in ((-14, 0), (0, 14)):
        for k in range(12):
            u, v = a + (b - a) * k / 12, a + (b - a) * (k + 1) / 12
            z = lambda t: 8.0
            s.beam((0, u, 7.7), (0, v, 8.75) if k % 2 == 0 else (0, v, 7.7), .07, 'plate') if k % 2 == 0 else s.beam((0, u, 8.75), (0, v, 7.7), .07, 'plate')
    for z in (7.7, 8.75): s.box((0, 0, z), (.18, 28, .12), 'plate', .01)
    s.emit('portal')

def small():
    reset(); s = Shape()  # bollard
    s.tube((0, 0, 0), (0, 0, .06), .42, 'steel', 24); s.tube((0, 0, .05), (0, 0, .5), .2, 'steel', 24, .17)
    s.tube((0, 0, .5), (0, 0, .62), .17, 'steel', 24, .3); s.tube((0, 0, .62), (0, 0, .7), .3, 'steel', 24, .24)
    s.emit('bollard')
    reset(); s = Shape()  # pallet
    for y in (-.45, 0, .45): s.box((0, y, .07), (1.2, .1, .09), 'planks', .004, scale=1)
    for k in range(7): s.box((-.54 + k * .18, 0, .13), (.13, 1.0, .02), 'planks', .003, scale=1)
    for k in (-.54, 0, .54): s.box((k, 0, .012), (.13, 1.0, .02), 'planks', .003, scale=1)
    s.emit('pallet')
    reset(); s = Shape()  # pump shotgun, muzzle towards -Y, grip at the origin
    s.tube((0, -.02, .075), (0, -.68, .075), .0125, 'gunmetal', 20); s.tube((0, -.02, .048), (0, -.6, .048), .0135, 'gunmetal', 20)
    s.box((0, .02, .058), (.034, .21, .062), 'gunmetal', .008); s.box((0, -.61, .062), (.03, .025, .05), 'gunmetal', .005)
    s.tube((0, -.2, .048), (0, -.4, .048), .023, 'polymer', 18)
    for k in range(8): s.tube((0, -.215 - k * .022, .048), (0, -.225 - k * .022, .048), .0248, 'polymer', 18)
    s.box((0, .03, 0), (.028, .045, .1), 'polymer', .01, Matrix.Rotation(-.35, 3, 'X'))
    s.box((0, .23, .035), (.03, .24, .05), 'polymer', .012, Matrix.Rotation(-.12, 3, 'X')); s.box((0, .345, .01), (.034, .05, .115), 'polymer', .012); s.box((0, .374, .01), (.035, .012, .12), 'rubber', .004)
    s.box((0, -.02, .02), (.008, .07, .004), 'gunmetal'); s.box((0, -.052, .032), (.008, .004, .026), 'gunmetal'); s.box((0, -.01, .032), (.006, .006, .02), 'chrome')
    s.tube((0, -.665, .087), (0, -.665, .096), .0025, 'chrome', 8); s.box((.0175, -.02, .065), (.002, .075, .024), 'chrome', .001)
    s.emit('shotgun')
    reset(); s = Shape()  # rocket, nose towards -Y
    s.tube((0, .5, 0), (0, -.35, 0), .07, 'flat', 24); s.tube((0, -.35, 0), (0, -.6, 0), .07, 'gunmetal', 24, .012); s.tube((0, .5, 0), (0, .56, 0), .055, 'gunmetal', 20, .045)
    for k in range(4): s.box(Matrix.Rotation(k * math.pi / 2, 3, 'Y') @ Vector((.12, .4, 0)), (.12, .16, .008), 'gunmetal', rot=Matrix.Rotation(k * math.pi / 2, 3, 'Y'))
    s.emit('rocket')
    reset(); s = Shape()  # main rotor, 5 blades, radius 8.6
    s.tube((0, 0, -.15), (0, 0, .25), .32, 'gunmetal', 20)
    for k in range(5):
        r = Matrix.Rotation(k * 2 * math.pi / 5, 3, 'Z'); s.box(r @ Vector((.7, 0, .06)), (1.0, .16, .1), 'gunmetal', rot=r); s.box(r @ Vector((4.9, 0, .06)), (7.4, .5, .05), 'polymer', rot=r @ Matrix.Rotation(.08, 3, 'X'))
    s.emit('rotor')
    reset(); s = Shape()  # pallet rack bay: 1.4 deep (X), 5.8 long (Y), 6 high
    for y in (-2.8, 2.8):
        for x in (-.62, .62): s.box((x, y, 3), (.09, .08, 6), 'plate', .006); s.box((x, y, .01), (.16, .14, .02), 'steel')
        for k in range(6): s.beam((-.62, y, .3 + k), (.62, y, .3 + k + (.9 if k % 2 else .9)), .035, 'plate')
    for z in (.3, 2.3, 4.3):
        for x in (-.62, .62): s.box((x, 0, z), (.05, 5.5, .12), 'greenmetal', .006)
        for k in range(14): s.box((0, -2.6 + k * .4, z + .065), (1.24, .1, .015), 'steel')
    s.emit('rack')
    reset(); s = Shape()  # steel cover plate the players hide behind
    s.box((0, 0, .5), (2.2, .08, 1.0), 'plate', .015)
    for x in (-1.05, -.35, .35, 1.05): s.box((x, .07, .5), (.07, .08, .98), 'steel', .008)
    s.box((0, 0, 1.0), (2.24, .14, .06), 'steel', .01)
    for x in (-.9, .9): s.beam((x, .1, .8), (x, .6, .03), .06, 'steel'); s.box((x, .55, .03), (.16, .24, .03), 'steel')
    s.emit('shield')
    reset(); s = Shape()
    s.box((0, 0, 0), (1, 1, 1), 'flat'); s.emit('cube')
    reset(); s = Shape()
    r = bmesh.ops.create_icosphere(s.bm, subdivisions=3, radius=1); s.faces(list(s.bm.faces), 'flat')
    for f in s.bm.faces: f.smooth = True
    s.emit('sphere', angle=180)

# ---------------------------------------------------------------- soldiers

KEEP = [b for b in ['Pelvis', 'Spine', 'Spine1', 'Spine2', 'Neck', 'Head'] + [f'{s} {b}' for s in 'LR' for b in ['Clavicle', 'UpperArm', 'Forearm', 'Hand'] + [f'Finger{i}{k}' for i in range(5) for k in ('', '1', '2')]] + [f'{s} {b}' for s in 'LR' for b in ['Thigh', 'Calf', 'Foot', 'Toe0']]]
C4 = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))

def ortho(m):
    q = m.to_quaternion(); q.normalize()
    return Matrix.LocRotScale(m.to_translation(), q, None)

def soldiers():
    names = None
    for index, (n, prefix, folder) in enumerate((('01', 'sm002', 'Military_Male_01'), ('03', 'sm004', 'Military_Male_03'), ('04', 'sm005', 'Military_Male_04'))):
        reset()
        d = SRC / f'rocketbox/Avatars/Professions/{folder}'
        bpy.ops.import_scene.fbx(filepath=str(next(d.glob('Export/*.fbx'))))
        arm = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
        rest = {b.name[6:]: ortho(C4 @ arm.matrix_world @ b.matrix_local) for b in arm.data.bones}
        parent = {b.name[6:]: b.parent.name[6:] if b.parent else None for b in arm.data.bones}
        bones = [b for b in KEEP if b in rest]
        if names is None: names = bones
        assert bones == names, set(names) ^ set(bones)
        def owner(b):
            while b not in bones: b = parent[b]
            return bones.index(b)
        rows = []
        for i, b in enumerate(bones):
            p = parent[b]
            local = rest[p].inverted() @ rest[b] if p else rest[b]
            t, q, _ = local.decompose()
            rows.append(dict(name=b, parent=bones.index(p) if p else -1, t=list(t), q=[q.x, q.y, q.z, q.w], inv=[x for r in rest[b].inverted()[:3] for x in r]))
        skeletons.append(rows)
        parts = []
        tex_dir = d / 'Textures'
        for o in [o for o in bpy.data.objects if o.type == 'MESH']:
            groups = [owner(g.name[6:]) if g.name.startswith('Bip01 ') else 0 for g in o.vertex_groups]
            J, W = np.zeros((len(o.data.vertices), 4), 'u1'), np.zeros((len(o.data.vertices), 4), 'u1')
            for v in o.data.vertices:
                acc = {}
                for g in v.groups: acc[groups[g.group]] = acc.get(groups[g.group], 0) + g.weight
                top = sorted(acc.items(), key=lambda x: -x[1])[:4]
                tot = sum(w for _, w in top) or 1
                q = [round(w / tot * 255) for _, w in top]; q[0] += 255 - sum(q)
                for k, ((j, _), w) in enumerate(zip(top, q)): J[v.index, k], W[v.index, k] = j, w
            for m in o.modifiers: m.show_viewport = False
            def mat(name):
                k = name.split('_', 1)[1] if '_' in name else name
                if 'knife' in k: return None
                f = lambda s: next(iter(sorted(tex_dir.glob(f'{prefix}_{k}_{s}*'))), None)
                if not f('color'): print('   no texture for', name, [x.name for x in tex_dir.glob('*')][:30]); return material('polymer')
                return material(f'{prefix}_{k}', diff=str(f('color')), nor=str(f('normal')), spec=str(f('specular')), nor_dx=False,
                                tint='head' not in k, cloth='head' not in k, size=2048 if k in ('body',) else 1024)
            parts += corners(o, o.matrix_world, mat, (J, W))
        emit(f'soldier{index}', merge(parts), index)
        if index == 1:
            for side in 'RL':
                keep = np.array([b.startswith(side) and any(k in b for k in ('Forearm', 'Hand', 'Finger')) for b in bones])
                cut = []
                for p in merge(parts):
                    inside = (np.where(keep[p[4]], p[5], 0).sum(1) > 40).reshape(-1, 3).all(1).repeat(3)
                    if inside.any(): cut.append(tuple(a[inside] for a in p[:6]) + (p[6],))
                emit('arm_' + side.lower(), cut, index)
    for clip, pattern, limit in (('idle', 'm_idle_neutral_01', 150), ('run', 'm_run_fast_01', 0), ('crouch', 'm_crouch_idle', 90), ('duck', 'm_crouch_in', 0), ('rise', 'm_crouch_out', 0)):
        reset()
        f = next(iter(sorted(SRC.glob(f'rocketbox/Animations/**/{pattern}.max.fbx'))))
        bpy.ops.import_scene.fbx(filepath=str(f))
        arm = next(o for o in bpy.data.objects if o.type == 'ARMATURE')
        a, b = max((x.frame_range for x in bpy.data.actions), key=lambda r: r[1] - r[0])
        frames = range(int(a), int(b) + 1)
        if limit: frames = frames[:limit]
        data, par = [], {b.name[6:]: b.parent.name[6:] if b.parent else None for b in arm.data.bones}
        for fr in frames:
            bpy.context.scene.frame_set(fr)
            w = {n: ortho(C4 @ arm.matrix_world @ arm.pose.bones['Bip01 ' + n].matrix) for n in names}
            row = list(w['Pelvis'].to_translation())
            for n in names:
                p = par[n]; q = (w[p].inverted() @ w[n] if p else w[n]).to_quaternion(); row += [q.x, q.y, q.z, q.w]
            data.append(row)
        data = np.array(data, 'f4')
        print('  clip', clip, len(data), 'pelvis', data[0, :3].round(2), data[-1, :3].round(2))
        clips.append((clip, data))

def main():
    surfaces()
    only = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    for f in (small, containers, crane, ship, truck, warehouse_frame, rifle, gunship, soldiers, props):
        if only and f.__name__ not in only: continue
        print(f.__name__); f()
    np.savez(OUT / 'geo.npz', verts=np.concatenate(verts), indices=np.concatenate(indices), **{'clip_' + n: d for n, d in clips})
    used = {s['mat'] for s in subs} | {'asphalt', 'floor', 'concrete', 'worn', 'sheet', 'corrugated', 'planks', 'glow', 'lamp', 'lamp_red'}
    (OUT / 'geo.json').write_text(json.dumps(dict(meshes=meshes, subs=subs, mats=[m for k, m in mats.items() if k in used], skeletons=skeletons, clips=[n for n, _ in clips]), indent=1))
    print(len(meshes), 'meshes', nv, 'vertices', ni // 3, 'triangles', len([m for m in mats if m in used]), 'materials')
main()
