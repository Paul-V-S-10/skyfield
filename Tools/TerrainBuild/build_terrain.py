"""Skyfield RC - builds the valley from real survey data (swisstopo open data, (c) swisstopo).

Input (1 km tiles, LV95 / EPSG:2056, named <east km>-<north km> after their south-west corner):
    SourceArt/Terrain/<area>/dem/*.tif     swissALTI3D 2 m terrain model (float32 metres)
    SourceArt/Terrain/<area>/ortho/*.tif   SWISSIMAGE 2 m aerial photo (RGB)

Output (Content/Raw):
    Valley_Heightmap.r16 / .png / .json    4033 x 4033 heights, 1.5 m apart, read by the flight model
                                           (FRCEnvironment), the landscape import and the level script
    Valley_Photo.png                       4096 x 4096 aerial photo over the same square
    Valley_Forest.r8                       1024 x 1024 forest density (0-255) from the photo, for trees
    Valley_PhotoDetail.jpg                 ('detail' mode) 16384 x 16384 photo of the 2.4 km around the
                                           airfield from SWISSIMAGE 10 cm tiles in <area>/ortho10

The game's square is rotated: its 'north' (+X) points to azimuth --azimuth, so the valley axis can
run along the runway (east-west in the game). Heights are relative to the ground at --center.

usage:
    python build_terrain.py preview <area-dir> <out.png>
    python build_terrain.py build <area-dir> <project-dir> --center E N --azimuth DEG [--ridge x y]
"""
import argparse
import glob
import json
import math
import os

import numpy as np
from PIL import Image

SIZE = 4033            # landscape vertices per side (32 components x 2 sections x 63 quads + 1)
SPACING = 1.5          # metres between vertices
PHOTO = 4096
FOREST = 1024
Image.MAX_IMAGE_PIXELS = None  # 10 cm tiles are 10000 x 10000: not a decompression bomb


def load_tiles(folder, kind):
    """Mosaics all tiles. Returns (array, east0, north_top, gsd); row 0 = north."""
    files = sorted(glob.glob(os.path.join(folder, kind, '*.tif')))
    keys = [tuple(int(v) for v in os.path.basename(f)[:-4].split('-')) for f in files]
    e_min, e_max = min(k[0] for k in keys), max(k[0] for k in keys)
    n_min, n_max = min(k[1] for k in keys), max(k[1] for k in keys)
    first = np.asarray(Image.open(files[0]))
    px = first.shape[0]
    gsd = 1000.0 / px
    shape = ((n_max - n_min + 1) * px, (e_max - e_min + 1) * px) + first.shape[2:]
    out = np.full(shape, np.nan if kind == 'dem' else 0, dtype=np.float32 if kind == 'dem' else np.uint8)
    for f, (e, n) in zip(files, keys):
        a = np.asarray(Image.open(f), dtype=out.dtype)
        r0 = (n_max - n) * px
        c0 = (e - e_min) * px
        out[r0:r0 + px, c0:c0 + px] = a
    return out, e_min * 1000.0, (n_max + 1) * 1000.0, gsd


def bilinear(img, rows, cols):
    r0 = np.clip(np.floor(rows).astype(np.int64), 0, img.shape[0] - 2)
    c0 = np.clip(np.floor(cols).astype(np.int64), 0, img.shape[1] - 2)
    fr = np.clip(rows - r0, 0, 1)
    fc = np.clip(cols - c0, 0, 1)
    if img.ndim == 3:
        fr = fr[..., None]
        fc = fc[..., None]
    a = img[r0, c0] * (1 - fc) + img[r0, c0 + 1] * fc
    b = img[r0 + 1, c0] * (1 - fc) + img[r0 + 1, c0 + 1] * fc
    return a * (1 - fr) + b * fr


def hillshade(dem, gsd):
    gy, gx = np.gradient(np.nan_to_num(dem, nan=float(np.nanmin(dem))), gsd)
    az, alt = math.radians(315), math.radians(45)
    slope = np.arctan(np.hypot(gx, gy))
    aspect = np.arctan2(-gx, gy)
    shade = np.sin(alt) * np.cos(slope) + np.cos(alt) * np.sin(slope) * np.cos(az - aspect)
    return np.clip(shade, 0, 1)


def preview(area, out):
    dem, e0, n_top, gsd = load_tiles(area, 'dem')
    step = 4
    d = dem[::step, ::step]
    shade = hillshade(d, gsd * step)
    lo, hi = np.nanpercentile(d, 2), np.nanpercentile(d, 98)
    t = np.clip((d - lo) / (hi - lo), 0, 1)
    rgb = np.stack([0.35 + 0.65 * t, 0.55 + 0.25 * t, 0.35 + 0.1 * t], axis=-1) * shade[..., None]
    img = (np.nan_to_num(rgb) * 255).astype(np.uint8)
    px_per_km = 1000.0 / (gsd * step)
    for k in range(int(img.shape[1] / px_per_km) + 1):  # km grid
        img[:, min(img.shape[1] - 1, int(k * px_per_km))] = (255, 255, 255)
    for k in range(int(img.shape[0] / px_per_km) + 1):
        img[min(img.shape[0] - 1, int(k * px_per_km)), :] = (255, 255, 255)
    Image.fromarray(img).save(out)
    print('preview %dx%d, E %.0f..%.0f, N %.0f..%.0f, height %.0f..%.0f m, grid 1 km' % (
        img.shape[1], img.shape[0], e0, e0 + dem.shape[1] * gsd, n_top - dem.shape[0] * gsd, n_top, np.nanmin(dem), np.nanmax(dem)))


def sample_grid(n_side, half, center, az):
    """LV95 (east, north) of an n_side x n_side grid: column -> game +X (north), row -> game +Y (east)."""
    s, c = math.sin(az), math.cos(az)
    k = np.linspace(-half, half, n_side)
    x = k[None, :]   # game north offset (column)
    y = k[:, None]   # game east offset (row)
    east = center[0] + x * s + y * c
    north = center[1] + x * c - y * s
    return east, north


def grade_airfield(rel):
    """Levels the runway (150 x 12 m, east-west at the centre) to exactly 0 m and smooths the mown
    strip around it (|north| < 45 m, |east| < 125 m), blending out over 15-20 m, like a graded field.
    rel: [row = game east, column = game north], metres relative to the centre."""
    from scipy.ndimage import gaussian_filter
    k = np.linspace(-(SIZE - 1) * 0.5 * SPACING, (SIZE - 1) * 0.5 * SPACING, SIZE)
    x = np.abs(k)[None, :]  # |north|
    y = np.abs(k)[:, None]  # |east|

    def inside(d, inner, outer):
        return np.clip((outer - d) / (outer - inner), 0.0, 1.0)

    w_mown = 0.7 * inside(x, 45, 65) * inside(y, 125, 145)
    smooth = gaussian_filter(rel, sigma=10.0 / SPACING)
    rel = rel * (1 - w_mown) + smooth * w_mown
    w_runway = inside(x, 8, 23) * inside(y, 77, 92)
    return (rel * (1 - w_runway)).astype(np.float32)


def build(area, project, center, azimuth, ridge):
    raw = os.path.join(project, 'Content', 'Raw')
    os.makedirs(raw, exist_ok=True)
    az = math.radians(azimuth)
    half = (SIZE - 1) * 0.5 * SPACING

    dem, e0, n_top, gsd = load_tiles(area, 'dem')
    if np.isnan(dem).any():
        dem = np.where(np.isnan(dem), np.nanmin(dem), dem)
    east, north = sample_grid(SIZE, half, center, az)
    h = bilinear(dem, (n_top - north) / gsd - 0.5, (east - e0) / gsd - 0.5)
    h0 = float(bilinear(dem, np.array([(n_top - center[1]) / gsd - 0.5]), np.array([(center[0] - e0) / gsd - 0.5]))[0])
    rel = grade_airfield(h - h0)
    lo, hi = float(rel.min()), float(rel.max())
    # landscape z: value = 32768 + h_cm * 128 / zScale; pick the smallest scale that fits, with margin
    z_scale = math.ceil(max(abs(lo), abs(hi)) * 100.0 * 128.0 / 32000.0)
    vals = np.clip(np.round(32768.0 + rel * 100.0 * 128.0 / z_scale), 0, 65535).astype('<u2')
    # file layout: row = game east (Y), column = game north (X), X fastest
    vals.tofile(os.path.join(raw, 'Valley_Heightmap.r16'))
    Image.fromarray(vals.astype(np.uint16)).save(os.path.join(raw, 'Valley_Heightmap.png'))
    print('heights relative to %.1f m: %.1f .. %.1f m, zScale %d' % (h0, lo, hi, z_scale))

    photo, pe0, pn_top, pgsd = load_tiles(area, 'ortho')
    east_p, north_p = sample_grid(PHOTO, half, center, az)
    rgb = bilinear(photo.astype(np.float32), (pn_top - north_p) / pgsd - 0.5, (east_p - pe0) / pgsd - 0.5)
    # texture: u along game X (north), v along game Y (east) -> image column = X, row = Y
    Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8)).save(os.path.join(raw, 'Valley_Photo.png'))

    # forest: dark, green-dominant pixels in the photo, smoothed into a density
    small = np.asarray(Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8)).resize((FOREST, FOREST), Image.BOX), dtype=np.float32)
    r, g, b = small[..., 0], small[..., 1], small[..., 2]
    lum = 0.3 * r + 0.59 * g + 0.11 * b
    greenness = g - 0.5 * (r + b)
    forest = np.clip((70.0 - lum) / 30.0, 0, 1) * np.clip((greenness + 2.0) / 8.0, 0, 1)
    forest = np.asarray(Image.fromarray((forest * 255).astype(np.uint8)).filter(__import__('PIL.ImageFilter', fromlist=['x']).GaussianBlur(1.2)))
    forest.astype(np.uint8).tofile(os.path.join(raw, 'Valley_Forest.r8'))
    print('forest cover %.1f %%' % (100.0 * (forest > 96).mean()))

    meta_path = os.path.join(raw, 'Valley_Heightmap.json')
    meta = json.load(open(meta_path)) if os.path.exists(meta_path) else {}
    meta.update({
        'size': SIZE,
        'spacingM': SPACING,
        'zScale': z_scale,
        'location': [-half * 100.0, -half * 100.0, 0],
        'scale': [SPACING * 100.0, SPACING * 100.0, z_scale],
        'heightRangeM': [lo, hi],
        'waterLevelM': None,
        'axes': 'column -> +X (north), row -> +Y (east); value = 32768 + h_cm * 128 / zScale',
        'source': {
            'name': 'swissALTI3D 2 m, SWISSIMAGE 2 m',
            'attribution': '(c) swisstopo',
            'area': os.path.basename(os.path.normpath(area)),
            'centerLV95': list(center),
            'azimuthDeg': azimuth,
            'groundElevationM': h0,
        },
        'photo': {'file': 'Valley_Photo.png', 'size': PHOTO, 'u': '+X (north)', 'v': '+Y (east)'},
        'forest': {'file': 'Valley_Forest.r8', 'size': FOREST},
    })
    stations = meta.get('pilotStations', {})
    stations['airfield'] = {'northM': -30, 'eastM': 0}
    if ridge:
        rx, ry = ridge
        rh = float(bilinear(rel, np.array([(ry + half) / SPACING]), np.array([(rx + half) / SPACING]))[0])
        stations['ridge'] = {'northM': rx, 'eastM': ry, 'heightM': rh}
    meta['pilotStations'] = stations
    json.dump(meta, open(meta_path, 'w'), indent=2)
    print('wrote', meta_path)


DETAIL = 16384        # sharp photo around the airfield: pixels per side
DETAIL_HALF = 1200.0  # metres from the centre to its edge (2.4 km square, ~15 cm per pixel)


def build_detail(area, project, center, azimuth, half=DETAIL_HALF, size=DETAIL):
    """Sharp aerial photo of the square around the airfield from SWISSIMAGE 10 cm tiles in <area>/ortho10:
    Content/Raw/Valley_PhotoDetail.jpg (size x size, same layout as Valley_Photo.png: column = game X
    (north), row = game Y (east)) and 'photoDetail' in Valley_Heightmap.json. A full 10 cm tile is
    10000 x 10000 pixels (300 MB decoded), so the photo is sampled in strips with a few tiles cached."""
    from collections import OrderedDict
    files = {}
    for f in glob.glob(os.path.join(area, 'ortho10', '*.tif')):
        e, n = (int(v) for v in os.path.basename(f)[:-4].split('-'))
        files[(e, n)] = f
    if not files:
        raise SystemExit('no tiles in ' + os.path.join(area, 'ortho10'))
    cache = OrderedDict()

    def tile(key):
        if key in cache:
            cache.move_to_end(key)
            return cache[key]
        img = np.asarray(Image.open(files[key]).convert('RGB'))
        cache[key] = img
        if len(cache) > 8:
            cache.popitem(last=False)
        return img

    s, c = math.sin(math.radians(azimuth)), math.cos(math.radians(azimuth))
    k = np.linspace(-half, half, size)
    out = np.zeros((size, size, 3), np.uint8)
    strip_rows = 256
    missing = 0
    for r0 in range(0, size, strip_rows):
        x = k[None, :]                       # game north (column)
        y = k[r0:r0 + strip_rows, None]      # game east (row)
        east = center[0] + x * s + y * c
        north = center[1] + x * c - y * s
        codes = np.floor(east / 1000.0).astype(np.int64) * 100000 + np.floor(north / 1000.0).astype(np.int64)
        strip = np.zeros(east.shape + (3,), np.float32)
        for code in np.unique(codes):
            key = (int(code) // 100000, int(code) % 100000)
            m = codes == code
            if key not in files:
                missing += int(m.sum())
                continue
            img = tile(key)
            gsd = 1000.0 / img.shape[0]
            rows = ((key[1] + 1) * 1000.0 - north[m]) / gsd - 0.5
            cols = (east[m] - key[0] * 1000.0) / gsd - 0.5
            strip[m] = bilinear(img, rows, cols)
        out[r0:r0 + strip_rows] = np.clip(strip + 0.5, 0, 255).astype(np.uint8)
        if r0 % 2048 == 0:
            print('  row %d / %d' % (r0, size), flush=True)
    raw = os.path.join(project, 'Content', 'Raw')
    Image.fromarray(out).save(os.path.join(raw, 'Valley_PhotoDetail.jpg'), quality=93)
    print('detail photo %d px over %.0f m (%.1f cm/px), %d pixels without a tile' % (
        size, 2 * half, 200.0 * half / size, missing))
    meta_path = os.path.join(raw, 'Valley_Heightmap.json')
    meta = json.load(open(meta_path))
    meta['photoDetail'] = {'file': 'Valley_PhotoDetail.jpg', 'size': size, 'halfM': half,
                           'source': 'SWISSIMAGE 10 cm', 'u': '+X (north)', 'v': '+Y (east)'}
    json.dump(meta, open(meta_path, 'w'), indent=2)
    print('wrote', meta_path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('mode', choices=('preview', 'build', 'detail'))
    ap.add_argument('area')
    ap.add_argument('out')
    ap.add_argument('--center', nargs=2, type=float)
    ap.add_argument('--azimuth', type=float, default=0.0)
    ap.add_argument('--ridge', nargs=2, type=float)
    ap.add_argument('--half', type=float, default=DETAIL_HALF, help='detail: half size of the square in metres')
    a = ap.parse_args()
    if a.mode == 'preview':
        preview(a.area, a.out)
    elif a.mode == 'detail':
        build_detail(a.area, a.out, a.center, a.azimuth, a.half)
    else:
        build(a.area, a.out, a.center, a.azimuth, a.ridge)


if __name__ == '__main__':
    main()
