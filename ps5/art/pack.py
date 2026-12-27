#!/usr/bin/env python3
"""Turns art/out/geo.* plus textures, sky and recordings into coverline.pak. Layout: src/pak.h."""
import glob, hashlib, json, math, pathlib, struct, subprocess, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter
HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent / '.toolchain/art'
SRC, OUT, CACHE = ROOT / 'src', ROOT / 'out', ROOT / 'cache'
CACHE.mkdir(exist_ok=True)
FONT = ROOT / 'barlow.ttf'
if not FONT.exists():
    from fontTools.ttLib import TTFont
    f = TTFont(HERE.parent.parent / 'assets/fonts/barlow-condensed-latin-600-normal.woff2'); f.flavor = None; f.save(FONT)
FONT = str(FONT)
Image.MAX_IMAGE_PIXELS = None
rng = np.random.default_rng(9)

def load(path, size=None):
    im = Image.open(path).convert('RGBA')
    w, h = im.size
    size = min(size or 4096, 2048)
    k = max(w, h) / size
    if k > 1: im = im.resize((round(w / k), round(h / k)), Image.BOX)
    return np.asarray(im, np.float32) / 255
def lum(a): return a[..., :3] @ np.array([.3, .59, .11], np.float32)
def blur(a, r): return np.asarray(Image.fromarray((a * 255).clip(0, 255).astype('u1')).filter(ImageFilter.GaussianBlur(r)), np.float32) / 255

def neutralise(a):
    """Painted metal: grey paint with a tint mask; rust, scratches and dirt keep their own colour."""
    med = np.median(a[::7, ::7, :3].reshape(-1, 3), 0)
    unit = lambda v: v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-4)
    same = (unit(a[..., :3]) @ unit(med))
    mask = np.clip((same - .955) / .03, 0, 1) * np.clip((lum(a) / lum(med) - .35) / .25, 0, 1)
    grey = np.clip(lum(a) / lum(med) * .82, 0, 1)
    out = a.copy(); out[..., :3] = a[..., :3] * (1 - mask[..., None]) + grey[..., None] * mask[..., None]; out[..., 3] = mask
    return out
def cloth(a, name):
    """Uniforms: grey camouflage to tint, skin untouched, flag patch covered with cloth."""
    if name.endswith('_body'):
        n = a.shape[0]; u, v = ((.185, .521) if 'sm004' in name else (.175, .55)); r = int(.034 * n); x, y = int(u * n), int(v * n); w = np.linspace(-1, 1, 2 * r); m = np.clip((1 - np.maximum(np.abs(w)[None], np.abs(w)[:, None])) * 6, 0, 1)[..., None]
        a[y - r:y + r, x - r:x + r] = a[y - r:y + r, x - r:x + r] * (1 - m) + a[y - r + int(.15 * n):y + r + int(.15 * n), x - r:x + r] * m
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    skin = np.clip(((r - b) - .13) / .08, 0, 1) * np.clip((r - g) / .04, 0, 1)
    l = lum(a); out = a.copy(); m = 1 - skin
    out[..., :3] = a[..., :3] * skin[..., None] + (l * 1.25)[..., None] * m[..., None]; out[..., 3] = m
    return np.clip(out, 0, 1)

def brand(i):
    W, H = 2048, 1024
    base = neutralise(load(SRC / 'tex/rusty_painted_metal_diff.jpg', 1024))
    tile = np.tile(base, (1, 2, 1)); tile = np.roll(tile, (i * 137, i * 391), (0, 1))
    mark = Image.new('L', (W, H)); d = ImageDraw.Draw(mark)
    name, sub = (('HALCYON', 'OCEAN FREIGHT'), ('NORDVIK', 'SHIPPING'), ('TERN LINE', ''), ('OKAPI', 'LOGISTICS'))[i]
    big, mid, small = (ImageFont.truetype(FONT, s) for s in (330, 105, 58))
    if i == 0: d.rectangle((90, 300, 190, 700), fill=255); d.text((240, 270), name, 255, big); d.text((250, 640), sub, 255, mid)
    if i == 1: d.text((130, 250), name, 255, big); d.rectangle((140, 630, 1130, 650), fill=255); d.text((140, 670), sub, 255, mid)
    if i == 2: d.polygon([(120, 640), (420, 300), (470, 470), (720, 330), (430, 700)], fill=255); d.text((760, 300), name, 255, big)
    if i == 3: d.ellipse((120, 270, 560, 710), fill=255); d.text((215, 295), 'O', 0, big); d.text((620, 270), name, 255, big); d.text((630, 640), sub, 255, mid)
    d.text((1560, 60), ('HLCU 409113 7', 'NDVK 220486 1', 'TRNU 731905 4', 'OKPU 118204 9')[i], 255, small)
    d.text((1700, 130), '22G1', 255, small)
    for k, t in enumerate(('MAX GROSS 30480 KG', 'TARE 2220 KG', 'CU CAP 33.2 CU.M')): d.text((1560, 780 + k * 52), t, 200, ImageFont.truetype(FONT, 40))
    ink = np.asarray(mark, np.float32) / 255
    wear = blur((rng.random((H, W)) > .5).astype(np.float32), 7); wear = np.clip((wear - .44) * 14, 0, 1)
    ink *= np.clip(tile[..., 3] * 1.3, 0, 1) * (.55 + .45 * wear) * .92
    y = np.linspace(0, 1, H)[:, None]
    streak = blur(np.repeat(rng.random((1, W)).astype(np.float32) ** 6, H, 0), 3) * (.25 + .75 * y)
    grime = 1 - .35 * np.clip((y - .82) / .18, 0, 1) - .22 * streak
    out = tile.copy(); out[..., :3] = (tile[..., :3] * (1 - ink[..., None]) + np.array([.86, .85, .8]) * ink[..., None]) * grime[..., None]; out[..., 3] = tile[..., 3] * (1 - ink)
    return out
def wire():
    n = 256; y, x = np.mgrid[:n, :n] / n
    a = np.abs(((x + y) % 1) - .5); b = np.abs(((x - y) % 1) - .5); d = np.minimum(a, b)
    out = np.zeros((n, n, 4), np.float32); out[..., :3] = (.42 + .1 * rng.random((n, n)))[..., None]; out[..., 3] = np.clip(1.5 - d / .055, 0, 1)
    return out

textures, index = [], {}
def texture(key, kind, make):
    if key in index: return index[key]
    index[key] = len(textures); textures.append((key, kind, make)); return index[key]

def materials(meta):
    rows = []
    for m in meta['mats']:
        n, size = m['name'], m.get('size')
        alb = nor = arm = -1
        d = m.get('diff')
        def colour(m=m, d=d, size=size):
            if m['name'].endswith('_wire'): return wire()
            if d.startswith('gen:'): return brand(int(d[-1]))
            a = load(d, size)
            if m.get('paint'): return neutralise(a)
            if m.get('cloth'): return cloth(a, m['name'])
            a[..., 3] = 1 if m.get('tint') else 0
            return a
        def data(m=m, size=1024):
            if m.get('arm') == 'gen:branda': a = load(SRC / 'tex/rusty_painted_metal_arm.jpg', 1024); a[..., 2] *= .3; return np.tile(a, (1, 2, 1))
            if m.get('arm'):
                a = load(m['arm'], size)
                if m.get('paint'): a[..., 2] *= .35
                return a
            if m.get('spec'):
                s = lum(load(m['spec'], size)); a = np.ones((*s.shape, 4), np.float32); a[..., 1] = np.clip(.92 - s * .75, .25, 1); a[..., 2] = 0; return a
            r, me, ao = (lum(load(m[k], size)) for k in ('rough_map', 'metal_map', 'ao_map')); return np.stack([ao, r, me, np.ones_like(r)], -1)
        def bump(m=m, size=size):
            if m['nor'].startswith('gen:'): return np.tile(load(SRC / 'tex/rusty_painted_metal_nor.jpg', 1024), (1, 2, 1))
            a = load(m['nor'], size)
            if m.get('spec'): a[..., 1] = 1 - a[..., 1]  # Rocketbox normal maps point green down
            return a
        if d: alb = texture(n + '.c', 'c', colour)
        if m.get('nor') and not n.endswith('_wire'): nor = texture('brand.n' if m['nor'].startswith('gen:') else n + '.n', 'n', bump)
        if (m.get('arm') or m.get('spec') or m.get('rough_map')) and not n.endswith('_wire'): arm = texture('brand.d' if str(m.get('arm')).startswith('gen:') else n + '.d', 'd', data)
        flags = (1 if m.get('cutout') or n.endswith('_wire') else 0) | (2 if m.get('tint') else 0) | (4 if m.get('emissive') else 0) | (8 if 'head' in n else 0) | (16 if n in ('glass', 'hind_glass') else 0)
        rows.append(struct.pack('<24s3i4f3fI', n.encode()[:23], alb, nor, arm, *(m.get('color') or (1, 1, 1, 1)), m.get('rough', 1), m.get('metal', 1 if arm >= 0 else 0), m.get('emissive', 0), flags))
    rows.append(struct.pack('<24s3i4f3fI', b'water', -1, -1, -1, 1, 1, 1, 1, .1, 0, 0, 64))
    return rows

def rgbe(path):
    b = path.read_bytes(); i = b.index(b'\n\n') + 2; j = b.index(b'\n', i); _, h, _, w = b[i:j].split(); h, w = int(h), int(w)
    a = np.frombuffer(b, np.uint8); out = np.zeros((h, w, 4), np.uint8); k = j + 1
    for y in range(h):
        k += 4
        for c in range(4):
            x = 0
            while x < w:
                n = b[k]; k += 1
                if n > 128: out[y, x:x + n - 128, c] = b[k]; k += 1; x += n - 128
                else: out[y, x:x + n, c] = a[k:k + n]; k += n; x += n
    return out[..., :3] * np.exp2(out[..., 3:].astype(np.float32) - 136)
def e5(a):
    a = np.clip(a, 0, 65408); m = a.max(-1); e = np.maximum(-16, np.floor(np.log2(np.maximum(m, 1e-9)))) + 1 + 15; e = np.clip(e, 0, 31)
    s = np.exp2(e - 24); over = np.floor(m / s + .5) >= 512; e = e + over; s = np.exp2(e - 24)
    q = np.floor(a / s[..., None] + .5).astype(np.uint32).clip(0, 511)
    return (e.astype(np.uint32) << 27 | q[..., 2] << 18 | q[..., 1] << 9 | q[..., 0]).astype('<u4')
def sky():
    """Sun moved to azimuth 0 (u = .5 is +Z, see sky_uv in the shaders); the ground half is a dark sea."""
    a = rgbe(SRC / 'sky/belfast_sunset_puresky.hdr'); H, W, _ = a.shape
    a = np.roll(a, W // 2 - int(217.7 / 360 * W), 1)
    a = np.minimum(a, 60)
    up = a[:H // 2 + 8].copy()
    low = a.reshape(H // 16, 16, W // 16, 16, 3).mean((1, 3)); h, w, _ = low.shape
    ground = low[:h // 2].mean((0, 1)) * np.array([.09, .085, .085]); low[h // 2:] = ground + .12 * low[:h // 2][::-1] * np.array([.7, .8, .9]) * np.exp(-np.linspace(0, 6, h // 2))[:, None, None]
    th = (np.arange(h) + .5) / h * np.pi; ph = (np.arange(w) + .5) / w * 2 * np.pi - np.pi
    d = np.stack([np.sin(th)[:, None] * np.sin(ph)[None], np.repeat(np.cos(th)[:, None], w, 1), np.sin(th)[:, None] * np.cos(ph)[None]], -1)
    dw = (np.sin(th)[:, None] * (np.pi / h) * (2 * np.pi / w)) * np.ones((h, w))
    x, y, z = d[..., 0], d[..., 1], d[..., 2]
    basis = np.stack([.282095 * np.ones_like(x), .488603 * y, .488603 * z, .488603 * x, 1.092548 * x * y, 1.092548 * y * z, .315392 * (3 * y * y - 1), 1.092548 * x * z, .546274 * (z * z - x * x)], -1)
    # y is up: treat (z, x, y) as the usual (x, y, z)
    sh = np.einsum('hwk,hwc,hw->kc', basis, low, dw) * np.array([1, 2 / 3, 2 / 3, 2 / 3, .25, .25, .25, .25, .25])[:, None]
    # roughness chain: 128x64 latitude-longitude images convolved with GGX lobes
    small = low.reshape(h // 1, w // 1, 3); src_d, src_c, src_w = d[::2, ::2].reshape(-1, 3), low.reshape(h // 2, 2, w // 2, 2, 3).mean((1, 3)).reshape(-1, 3), dw[::2, ::2].reshape(-1)
    chain = []
    for lv in range(6):
        r = (lv + .6) / 5.6; al = r * r; hh, ww = 64, 128
        t2 = (np.arange(hh) + .5) / hh * np.pi; p2 = (np.arange(ww) + .5) / ww * 2 * np.pi - np.pi
        o = np.stack([np.sin(t2)[:, None] * np.sin(p2)[None], np.repeat(np.cos(t2)[:, None], ww, 1), np.sin(t2)[:, None] * np.cos(p2)[None]], -1).reshape(-1, 3).astype(np.float32)
        out = np.zeros_like(o)
        for k in range(0, len(o), 512):
            c = np.clip(o[k:k + 512] @ src_d.T.astype(np.float32), 0, 1); nh2 = (1 + c) / 2
            D = al * al / (nh2 * (al * al - 1) + 1) ** 2 * c * src_w; out[k:k + 512] = D @ src_c / np.maximum(D.sum(1, keepdims=True), 1e-9)
        chain.append(out.reshape(hh, ww, 3))
    print('sky: irradiance up', sh[0] * .282 * 3.14, 'sun side brightest', low.max((0, 1)))
    return up, chain, sh

def fonts():
    """Barlow Condensed at twice the 1920x1080 layout size: glyph table (x y w h left top advance*8 0) and an 8-bit atlas."""
    from fontTools.ttLib import TTFont
    W, table, px, py, row = 4096, [], 1, 1, 0
    sheet = Image.new('L', (W, 4096)); d = ImageDraw.Draw(sheet)
    for name, size in (('600-normal', 34), ('800-italic', 58), ('800-italic', 98), ('800-italic', 190)):
        ttf = ROOT / f'barlow-{name}.ttf'
        if not ttf.exists(): f = TTFont(HERE.parent.parent / f'assets/fonts/barlow-condensed-latin-{name}.woff2'); f.flavor = None; f.save(ttf)
        f = ImageFont.truetype(str(ttf), size * 2, layout_engine=ImageFont.Layout.BASIC)
        for code in range(32, 127):
            c = chr(code); l, t, r, b = f.getbbox(c, anchor='ls'); skip = c == ' ' or (size > 150 and not (c.isupper() or c.isdigit() or c == '!'))
            w, h = (0, 0) if skip else (r - l + 2, b - t + 2)
            if px + w + 2 > W: px, py, row = 1, py + row + 2, 0
            if not skip: d.text((px + 1 - l, py + 1 - t), c, 255, f, anchor='ls')
            table += [px, py, w, h, l - 1, 1 - t, round(f.getlength(c) * 8), 0]; px += w + 2; row = max(row, h)
    h = (py + row + 4) // 4 * 4
    return np.array(table, '<i2').tobytes(), np.asarray(sheet)[:h].tobytes(), h
SHOTS = {  # name: (file, starts, seconds)
    'pistol': ('1911/A_42P.wav', (.94, 5.0), 1.5), 'rifle': ('AR-15/D_32P.wav', (.7, 5.64), 1.1), 'ak': ('AK-47/C_36P.wav', (.64, 4.48, 8.55), 1.4),
    'shotgun': ('Mossberg/N_26P.wav', (.78, 4.57, 7.94), 1.7), 'heavy': ('Mosin Nagant/M_26P.wav', (1.13, 6.1), 1.6)}
def sound_list():
    def dec(p, *f): return np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-i', str(p), *(['-af', f[0]] if f else []), '-ac', '1', '-ar', '48000', '-f', 'f32le', '-'], capture_output=True, check=True).stdout, '<f4').copy()
    def trim(a, sec=None, level=1):
        i = np.argmax(np.abs(a) > .02 * np.abs(a).max()); a = a[max(0, i - 48):]
        if sec: a = a[:int(sec * 48000)]
        n = min(len(a) // 3, 9600); a = a * level / max(1e-6, np.abs(a).max()); a[-n:] *= np.linspace(1, 0, n) ** 2
        return a
    S, out = SRC / 'snd', []
    lib = S / 'the-free-firearm-sound-library/Prepared SFX Library'
    for n, (f, starts, sec) in SHOTS.items():
        a = dec(lib / f)
        for k, t in enumerate(starts): out.append((f'{n}{k}', trim(a[int((t - .05) * 48000):int((t + sec) * 48000)], sec, .95)))
    slow = lambda a, k: np.interp(np.arange(0, len(a) - 1, k), np.arange(len(a)), a)
    boom = slow(dec(lib / 'Mosin Nagant/M_26P.wav')[int(6.05 * 48000):int(8.4 * 48000)], .42); boom2 = dec(S / 'chunky-explosion/Chunky_Explosion.mp3')
    t = np.arange(len(boom)) / 48000; sub = np.sin(2 * np.pi * (28 * t + 34 * (1 - np.exp(-t * 7)) / 7)) * np.exp(-t * 2.6)
    boom = boom / np.abs(boom).max() * .8 + sub * .8; n = min(len(boom), len(boom2)); boom[:n] += boom2[:n] / np.abs(boom2).max() * .5
    out.append(('boom', trim(np.tanh(boom * 1.4), 4)))
    for k in range(1, 9): out.append((f'metal{k - 1}', trim(dec(S / f'100-cc0-sfx/metal_{k:02d}.ogg'), .8, .8)))
    for k, f in enumerate(('clink1_0', 'clink2', 'clink3')): out.append((f'casing{k}', trim(dec(S / f'metal-impact-sounds/{f}.wav'), .5, .6)))
    for k, f in enumerate(('thud2', 'thud3')): out.append((f'thud{k}', trim(dec(S / f'metal-impact-sounds/{f}.wav'), .5, .8)))
    for k in range(4): out.append((f'hit{k}', trim(dec(S / f'100-cc0-sfx/hit_{k + 1:02d}.ogg'), .5, .8)))
    out.append(('reload', trim(dec(S / 'gun-reload-sounds/gunreload1.wav'), 1.3, .8))); out.append(('reload_rifle', trim(dec(S / 'gun-reload-sounds/assaultriflereload1_0.wav'), 1.5, .8))); out.append(('pump', trim(dec(S / 'gun-reload-sounds/shotguncock_0.wav'), 1, .8)))
    out.append(('switch', trim(dec(S / '100-cc0-sfx/switch_01.ogg'), .3, .7)))
    for k in range(1, 7): out.append((f'gull{k - 1}', trim(dec(S / f'solo-seagull-sound-effects/Seagull_Ambient_{k}.wav'), None, .7)))
    def loop(a, fade=24000):
        a = a / np.abs(a).max() * .8; b = a[:-fade].copy(); w = np.linspace(0, 1, fade); b[:fade] = b[:fade] * np.sqrt(w) + a[-fade:] * np.sqrt(1 - w); return b
    for k in (1, 3): out.append((f'sea{k // 2}', loop(dec(next((S / 'beach-ocean-waves').glob(f'wave_0{k}*'))))))
    out.append(('rotor', loop(dec(S / 'helicopter-sounds/helicopter.mp3'))))
    for n, a in out: assert len(a) > 500, n
    return out

def main():
    meta, geo = json.loads((OUT / 'geo.json').read_text()), np.load(OUT / 'geo.npz')
    rows = materials(meta)
    # compress what changed
    recipe = hashlib.sha1((HERE / 'pack.py').read_bytes()).hexdigest()[:8] if '--all' in sys.argv else 'v1'
    jobs, infos = [], []
    for key, kind, make in textures:
        f = CACHE / f'{key}.{recipe}.bc'; j = f.with_suffix('.json')
        if not f.exists() or not j.exists():
            a = make(); h, w = a.shape[:2]; w4, h4 = w // 4 * 4, h // 4 * 4; a = a[:h4, :w4]
            raw = CACHE / f'{key}.raw'; (a.clip(0, 1) * 255 + .5).astype('u1').tofile(raw); jobs.append(f'{w4} {h4} {kind} {raw} {f}'); j.write_text(json.dumps([w4, h4]))
        infos.append((key, kind, f, j))
    if jobs: print('compressing', len(jobs), 'textures'); subprocess.run([ROOT / 'texc'], input='\n'.join(jobs), text=True, check=True); [p.unlink() for p in CACHE.glob('*.raw')]
    blob, blobs = 0, []
    def put(b):
        nonlocal blob
        at = blob; blobs.append(b); pad = -len(b) % 256; blobs.append(b'\0' * pad); blob += len(b) + pad; return at
    ti = []
    for key, kind, f, j in infos:
        w, h = json.loads(j.read_text()); b = f.read_bytes(); ti.append(struct.pack('<32s4I2Q', key.encode()[:31], 'cdn'.index(kind), w, h, int(math.log2(max(w, h))) + 1, put(b), len(b)))
    cache = OUT / 'sky.npz'
    if not cache.exists(): u, c, s = sky(); np.savez(cache, up=u.astype('f4'), chain=np.array(c, 'f4'), sh=s.astype('f4'))
    z = np.load(cache); up, chain, sh = z['up'], z['chain'], z['sh']
    env = np.ones((*chain.shape[:3], 4), '<f2'); env[..., :3] = chain
    sky_at, env_at = put(e5(up).tobytes()), put(env.tobytes())
    v, i = geo['verts'], geo['indices']
    # indices are per sub-mesh; vertices stay in place
    v_at, i_at = put(v.tobytes()), put(i.astype('<u4').tobytes())
    mesh = b''.join(struct.pack('<24s3I6f', m['name'].encode()[:23], m['sub'], m['subs'], m['skel'] & 0xffffffff, *m['lo'], *m['hi']) for m in meta['meshes'])
    names = [m['name'] for m in meta['mats']]
    sub = b''.join(struct.pack('<4I', s['first'], s['count'], s['base'], names.index(s['mat'])) for s in meta['subs'])
    bones = b''.join(struct.pack('<24si3f4f12f', b['name'].encode()[:23], b['parent'], *b['t'], *b['q'], *b['inv']) for s in meta['skeletons'] for b in s)
    clip = b''.join(struct.pack('<16sIQ', n.encode(), len(geo['clip_' + n]), put(geo['clip_' + n].astype('<f4').tobytes())) for n in meta['clips'])
    snd = b''.join(struct.pack('<16sIQ', n.encode(), len(a), put((a.clip(-1, 1) * 32000).astype('<i2').tobytes())) for n, a in sound_list())
    glyphs, atlas, font_h = fonts()
    font_at = put(atlas)
    tables = [glyphs, mesh, sub, b''.join(rows), b''.join(ti), bones, clip, snd]
    counts = [len(meta['meshes']), len(meta['subs']), len(rows), len(ti), len(meta['skeletons'][0]), len(meta['clips']), len(snd) // 28, len(v), len(i), up.shape[1], up.shape[0], chain.shape[0]]
    head = struct.pack('<8s14I5Q27f', b'CVLPAK03', *counts, font_h, 0, v_at, i_at, sky_at, env_at, font_at, *sh.ravel()) + b''.join(tables)
    head = struct.pack('<Q', (len(head) + 8 + 255) // 256 * 256) + head; head += b'\0' * (-len(head) % 256)
    out = HERE.parent / 'build/coverline.pak'; out.parent.mkdir(exist_ok=True)
    with open(out, 'wb') as f: f.write(head); [f.write(b) for b in blobs]
    print(out, out.stat().st_size >> 20, 'MB;', dict(zip('meshes subs mats textures bones clips sounds verts indices'.split(), counts)))
main()
