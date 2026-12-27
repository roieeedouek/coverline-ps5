#!/usr/bin/env python3
"""Downloads the free art the game is built from into ps5/.toolchain/art/src (see art/CREDITS.md)."""
import concurrent.futures as cf, json, pathlib, re, urllib.parse, urllib.request, zipfile
ROOT = pathlib.Path(__file__).resolve().parent.parent / '.toolchain/art/src'
UA = {'User-Agent': 'game-asset-fetch/1.0'}

# Poly Haven, CC0. name: resolution
MODELS = {
    'service_pistol': '2k', 'ammo_box': '1k', 'wooden_military_crate': '2k', 'old_military_crate': '2k', 'wooden_crate_02': '1k',
    'Barrel_01': '2k', 'barrel_03': '1k', 'concrete_road_barrier_02': '2k', 'medical_box': '1k', 'stick_grenade': '1k',
    'modular_chainlink_fence': '1k', 'flood_lights': '1k', 'ocean_buoy': '1k', 'lifebuoy': '1k', 'portable_generator': '1k',
    'old_tyre': '1k', 'steel_frame_shelves_01': '1k', 'propane_tank': '1k', 'hand_truck': '1k', 'cardboard_box_01': '1k',
    'utility_box_01': '1k', 'rollershutter_door': '1k', 'covered_car': '2k', 'security_light': '1k', 'overhead_crane': '1k',
    'modular_industrial_pipes_01': '1k', 'metal_trash_can': '1k', 'industrial_pastic_container': '1k', 'wooden_crate_01': '1k',
    'street_lamp_01': '1k', 'cement_bag': '1k', 'metal_toolbox': '1k', 'caged_hanging_light': '1k',
}
TEXTURES = {
    'container_side': '2k', 'box_profile_metal_sheet': '2k', 'asphalt_02': '2k', 'worn_asphalt': '2k', 'concrete_floor_worn_001': '2k',
    'hangar_concrete_floor': '2k', 'corrugated_iron': '2k', 'rusty_metal_02': '2k', 'metal_plate': '2k', 'blue_metal_plate': '2k',
    'green_metal_rust': '2k', 'concrete_wall_008': '2k', 'weathered_planks': '1k', 'rusty_painted_metal': '2k', 'factory_wall': '2k',
}
SKIES = {'belfast_sunset_puresky': '4k', 'industrial_sunset_02_puresky': '4k', 'qwantani_dusk_2_puresky': '4k'}

# Everything below is CC0 on opengameart.org, except Rocketbox (MIT) and the Mi-24 (GPL-2.0 or later).
OGA = 'https://opengameart.org/content/'
SOUNDS = ['the-free-firearm-sound-library', 'solo-seagull-sound-effects', 'beach-ocean-waves', 'water-waves', 'chunky-explosion', 'dull-explosion',
          'helicopter-sfx', 'helicopter-sounds', '100-cc0-sfx', 'metal-impact-sounds', 'shotgun-reload-sound-effects', 'gun-reload-sounds']
ROCKETBOX = 'https://raw.githubusercontent.com/microsoft/Microsoft-Rocketbox/master/'
SOLDIERS = {'01': 'sm002', '03': 'sm004', '04': 'sm005'}
MOVES = {'static': ['m_crouch_idle', 'm_idle_neutral_01'], 'xy': ['m_crouch_in', 'm_crouch_out', 'm_run_fast_01', 'm_run_neutral_01']}
MI24 = 'https://svn.code.sf.net/p/flightgear/fgaddon/trunk/Aircraft/Mil-Mi-24/'

def others():
    for part in ('Read-Me.txt', 'COPYING', 'Models/mi24.ac', 'Models/mi24.xml', 'Models/texture.png'): yield MI24 + part, 'mi24/' + part.split('/')[-1]
    a = 'Assets/Animations/all_animations_max_motextr_'
    for kind, names in MOVES.items():
        for n in names: yield f'{ROCKETBOX}{a}{kind}/{n}.max.fbx', f'rocketbox/{a[7:]}{kind}/{n}.max.fbx'
    for n, sm in SOLDIERS.items():
        base = f'Assets/Avatars/Professions/Military_Male_{n}/'
        yield f'{ROCKETBOX}{base}Export/Military_Male_{n}.fbx', f'rocketbox/{base[7:]}Export/Military_Male_{n}.fbx'
        for part in ('body', 'equipment', 'head', 'helmet') + (('pistol',) if n == '03' else ()):
            for kind in ('color' + ('' if part in ('head', 'pistol') else '_acu'), 'normal', 'specular'):
                f = f'{base}Textures/{sm}_{part}_{kind}.tga'; yield ROCKETBOX + f, 'rocketbox/' + f[7:]
    def page(name): return urllib.request.urlopen(urllib.request.Request(OGA + name, headers=UA), timeout=60).read().decode('utf8', 'replace')
    for name in ['akm', *SOUNDS]:
        for url in sorted(set(re.findall(r'https://opengameart\.org/sites/default/files/[^"\']+\.(?:zip|7z|wav|ogg|flac|mp3|blend)', page(name)))):
            if 'audio_preview' in url: continue
            yield url, ('akm/' if name == 'akm' else f'snd/{name}/') + urllib.parse.unquote(url.rsplit('/', 1)[1]).replace(' ', '_')

def unpack():
    for z in (ROOT / 'snd').glob('*/*.zip'): zipfile.ZipFile(z).extractall(z.parent)
    import py7zr
    for z in (ROOT / 'snd').glob('*/Prepared*.7z'):
        if not (z.parent / 'Prepared SFX Library').exists(): py7zr.SevenZipFile(z).extractall(z.parent)

def get(url, path):
    path = ROOT / path
    if path.exists() and path.stat().st_size: return
    path.parent.mkdir(parents=True, exist_ok=True)
    for attempt in range(3):
        try:
            data = urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=120).read()
            path.write_bytes(data)
            return
        except Exception as e:
            err = e
    print('FAILED', url, err)

def files(name): return json.load(urllib.request.urlopen(urllib.request.Request('https://api.polyhaven.com/files/' + name, headers=UA), timeout=60))

def jobs():
    with cf.ThreadPoolExecutor(8) as pool: meta = dict(zip([*MODELS, *TEXTURES, *SKIES], pool.map(files, [*MODELS, *TEXTURES, *SKIES])))
    for name, res in MODELS.items():
        g = meta[name]['gltf'].get(res) or meta[name]['gltf']['1k']
        g = g['gltf']
        yield g['url'], f'ph/{name}/{name}.gltf'
        for rel, f in g['include'].items(): yield f['url'], f'ph/{name}/{rel}'
    for name, res in TEXTURES.items():
        m = meta[name]
        for kind, out in (('Diffuse', 'diff'), ('nor_gl', 'nor'), ('arm', 'arm'), ('Rough', 'rough'), ('AO', 'ao'), ('Metal', 'metal')):
            if kind in m and (kind in ('Diffuse', 'nor_gl', 'arm') or 'arm' not in m): yield m[kind][res]['jpg']['url'], f'tex/{name}_{out}.jpg'
    for name, res in SKIES.items(): yield meta[name]['hdri'][res]['hdr']['url'], f'sky/{name}.hdr'

if __name__ == '__main__':
    with cf.ThreadPoolExecutor(12) as pool: list(pool.map(lambda j: get(*j), [*jobs(), *others()]))
    unpack()
    print('art in', ROOT)
