"""Skyfield RC - real 3D buildings from swisstopo swissBUILDINGS3D 2.0 (DXF tiles), with facade detail.

usage: python build_buildings.py <area> <project>
  <area>/buildings/*.dxf   swissBUILDINGS3D 2.0 tiles (polyface meshes, LV95 + LN02 heights); the
                           layer of each mesh is its building type (house, chapel, barn, tank ...)

Writes into <project>/Content/Raw (read by Content/Python/build_skyfield_level.py):
  Valley_Buildings.bin   the buildings' shells (RCB2), in 750 m chunks: walls and roofs as in the
                         data, plus a roof thickness - an edge board along the free roof edges and
                         a board underside, so the overhangs look like real eaves. Walls and roofs get
                         texture coordinates in metres (along the wall / up the wall, along the eave /
                         down the slope), their height above the ground, and the building's style
  Building_Parts.bin     window, door and chimney meshes (RCB2), modelled here in metres
  Valley_Facades.bin     where the parts go (RCF1): windows per storey and bay where they fit in the
                         real wall shape and above the ground, a front door per house, chimneys
  Valley_BuildingFootprints.json   circles the trees keep clear of
  Valley_BuildingViews.json        viewpoints for the in-game photo test (RCViewTour)

Each building is moved onto the game's terrain (the swissBUILDINGS3D heights come out ~3 m below
swissALTI3D here) and its wall bottoms reach 2 m into the ground, so slopes show no gap.

RCB2 (little endian): b'RCB2', int32 slot count, per slot: string name, uint8 solid (collision);
int32 mesh count, per mesh: string name, int32 triangle count, per triangle: uint8 slot, then three
corners of float32 x, y, z (Unreal cm: X north, Y east, Z up), u0, v0, u1, v1 and uint8 r, g, b, a.
Strings are int32 length + utf-8. Corners are written in Unreal's winding (front face outside).

RCF1: b'RCF1', int32 part count, per part: string mesh name, int32 instance count, per instance
10 float32: x, y, z (cm), yaw (deg), scale x, y, z, custom data 0..2 (colour choice, random, frame).
"""
import array
import glob
import json
import math
import os
import struct
import sys

CHUNK_M = 750.0
SKIRT_M = 2.0
ROOF_T = 0.2  # roof thickness: edge board height and underside offset, m

# building styles (vertex colour red = style * 17, read back in M_RCBldWall)
PLASTER, WALSER, MODERN, CHURCH, TOWER, BARN, STONE, CONCRETE, METAL, CANOPY, ANNEX = range(11)
STYLE_NAMES = ['plaster', 'walser', 'modern', 'church', 'tower', 'barn', 'stone', 'concrete', 'metal', 'canopy', 'annex']

SHELL_SLOTS = [('Wall', 1), ('Roof', 1), ('Trim', 1)]
PART_SLOTS = [('Frame', 0), ('Glass', 0), ('Shutter', 0), ('Sill', 0), ('DoorLeaf', 0), ('Wall', 0)]


# ------------------------------------------------------------------ small vector helpers

def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def norm(a):
    l = math.sqrt(dot(a, a))
    return (a[0] / l, a[1] / l, a[2] / l) if l > 1e-12 else (0.0, 0.0, 0.0)


def hash01(*vals):
    """Deterministic 0..1 from numbers."""
    h = 2166136261
    for v in vals:
        for b in struct.pack('<d', float(v)):
            h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    h ^= h >> 13
    h = (h * 0x5BD1E995) & 0xFFFFFFFF
    h ^= h >> 15
    return (h & 0xFFFFFF) / float(0x1000000)


# ------------------------------------------------------------------ mesh files

class Tri:
    """A triangle: slot and three corners (x, y, z metres, u0, v0, u1, v1, (r, g, b, a)).
    The corners run so that cross(b - a, c - a) points to the outside."""
    __slots__ = ('slot', 'v')

    def __init__(self, slot, v):
        self.slot = slot
        self.v = v


def face(tris, slot, pts, outward, uv0, uv1=None, color=(255, 255, 255, 255)):
    """Adds a planar polygon (3 or 4 corners, either winding) facing `outward`."""
    n = cross(sub(pts[1], pts[0]), sub(pts[2], pts[0]))
    if dot(n, outward) < 0:
        pts, uv0 = pts[::-1], uv0[::-1]
        uv1 = uv1[::-1] if uv1 else None
    uv1 = uv1 or [(0.0, 0.0)] * len(pts)
    v = [(p[0], p[1], p[2], t[0], t[1], q[0], q[1], color) for p, t, q in zip(pts, uv0, uv1)]
    tris.append(Tri(slot, (v[0], v[1], v[2])))
    if len(v) == 4:
        tris.append(Tri(slot, (v[0], v[2], v[3])))


def box(tris, slot, lo, hi, faces='+x-x+y-y+z-z', uvmode='planar', color=(255, 255, 255, 255), uv1=None):
    """Axis-aligned box lo..hi (local metres); faces like '+x+y-y' (outward directions)."""
    x0, y0, z0 = lo
    x1, y1, z1 = hi
    q = {
        '+x': ([(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)], (1, 0, 0)),
        '-x': ([(x0, y0, z0), (x0, y1, z0), (x0, y1, z1), (x0, y0, z1)], (-1, 0, 0)),
        '+y': ([(x0, y1, z0), (x1, y1, z0), (x1, y1, z1), (x0, y1, z1)], (0, 1, 0)),
        '-y': ([(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)], (0, -1, 0)),
        '+z': ([(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)], (0, 0, 1)),
        '-z': ([(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0)], (0, 0, -1)),
    }
    for k in range(0, len(faces), 2):
        key = faces[k:k + 2]
        pts, n = q[key]
        if uvmode == 'planar':
            if key in ('+x', '-x'):
                uv = [(p[1], p[2]) for p in pts]
            elif key in ('+y', '-y'):
                uv = [(p[0], p[2]) for p in pts]
            else:
                uv = [(p[1], p[0]) for p in pts]
        else:  # 'unit': 0..1 across the face, height in metres (shutter louvres)
            if key in ('+x', '-x'):
                uv = [((p[1] - y0) / max(1e-6, y1 - y0), p[2] - z0) for p in pts]
            else:
                uv = [(0.0, p[2] - z0) for p in pts]
        face(tris, slot, pts, n, uv, uv1 and [uv1] * 4, color)


def write_rcb2(path, slots, meshes):
    """meshes: [(name, [Tri])], positions in metres."""
    pk = struct.Struct('<fffffff4B')
    with open(path, 'wb') as f:
        f.write(b'RCB2')
        f.write(struct.pack('<i', len(slots)))
        for name, solid in slots:
            b = name.encode('utf-8')
            f.write(struct.pack('<i', len(b)) + b + struct.pack('<B', solid))
        f.write(struct.pack('<i', len(meshes)))
        for name, tris in meshes:
            b = name.encode('utf-8')
            f.write(struct.pack('<i', len(b)) + b)
            f.write(struct.pack('<i', len(tris)))
            buf = bytearray()
            for t in tris:
                buf += struct.pack('<B', t.slot)
                # Unreal is left-handed (X north, Y east, Z up): mirror the winding
                for x, y, z, u0, v0, u1, v1, c in (t.v[0], t.v[2], t.v[1]):
                    buf += pk.pack(x * 100.0, y * 100.0, z * 100.0, u0, v0, u1, v1, *c)
            f.write(buf)


# ------------------------------------------------------------------ the parts

def window_part(w, h, frame=0.10, depth=0.09, glass_in=0.025, bars=(1, 1), shutters=False):
    """A window on a wall at x = 0 facing +x, centred on y = z = 0: a frame (casing) standing out
    `depth` from the wall around a glass pane set back in it, glazing bars, a sill and optional
    open shutters beside it."""
    T = []
    F, G, SH, SL = 0, 1, 2, 3
    W, H = w + 2 * frame, h + 2 * frame
    hw, hh, HW, HH = w / 2, h / 2, W / 2, H / 2
    d = depth
    # front of the frame (a ring of four bands)
    face(T, F, [(d, -HW, hh), (d, HW, hh), (d, HW, HH), (d, -HW, HH)], (1, 0, 0), [(-HW, hh), (HW, hh), (HW, HH), (-HW, HH)])
    face(T, F, [(d, -HW, -HH), (d, HW, -HH), (d, HW, -hh), (d, -HW, -hh)], (1, 0, 0), [(-HW, -HH), (HW, -HH), (HW, -hh), (-HW, -hh)])
    face(T, F, [(d, -HW, -hh), (d, -hw, -hh), (d, -hw, hh), (d, -HW, hh)], (1, 0, 0), [(-HW, -hh), (-hw, -hh), (-hw, hh), (-HW, hh)])
    face(T, F, [(d, hw, -hh), (d, HW, -hh), (d, HW, hh), (d, hw, hh)], (1, 0, 0), [(hw, -hh), (HW, -hh), (HW, hh), (hw, hh)])
    # outer sides, wall to front
    face(T, F, [(0, -HW, HH), (d, -HW, HH), (d, HW, HH), (0, HW, HH)], (0, 0, 1), [(0, -HW), (d, -HW), (d, HW), (0, HW)])
    face(T, F, [(0, -HW, -HH), (d, -HW, -HH), (d, HW, -HH), (0, HW, -HH)], (0, 0, -1), [(0, -HW), (d, -HW), (d, HW), (0, HW)])
    face(T, F, [(0, -HW, -HH), (d, -HW, -HH), (d, -HW, HH), (0, -HW, HH)], (0, -1, 0), [(0, -HH), (d, -HH), (d, HH), (0, HH)])
    face(T, F, [(0, HW, -HH), (d, HW, -HH), (d, HW, HH), (0, HW, HH)], (0, 1, 0), [(0, -HH), (d, -HH), (d, HH), (0, HH)])
    # reveal: the inner sides from the glass out to the front
    g = glass_in
    face(T, F, [(g, -hw, hh), (d, -hw, hh), (d, hw, hh), (g, hw, hh)], (0, 0, -1), [(g, -hw), (d, -hw), (d, hw), (g, hw)])
    face(T, F, [(g, -hw, -hh), (d, -hw, -hh), (d, hw, -hh), (g, hw, -hh)], (0, 0, 1), [(g, -hw), (d, -hw), (d, hw), (g, hw)])
    face(T, F, [(g, -hw, -hh), (d, -hw, -hh), (d, -hw, hh), (g, -hw, hh)], (0, 1, 0), [(g, -hh), (d, -hh), (d, hh), (g, hh)])
    face(T, F, [(g, hw, -hh), (d, hw, -hh), (d, hw, hh), (g, hw, hh)], (0, -1, 0), [(g, -hh), (d, -hh), (d, hh), (g, hh)])
    # glass: u, v 0..1 across the pane (curtains, reflections)
    face(T, G, [(g, -hw, -hh), (g, hw, -hh), (g, hw, hh), (g, -hw, hh)], (1, 0, 0), [(0, 0), (1, 0), (1, 1), (0, 1)])
    # glazing bars: vertical bars split the width, horizontal ones the height
    bw, bd = 0.045, 0.035
    nv, nh = bars
    for i in range(1, nv + 1):
        y = -hw + w * i / (nv + 1)
        box(T, F, (g, y - bw / 2, -hh), (g + bd, y + bw / 2, hh), '+x+y-y')
    for i in range(1, nh + 1):
        z = -hh + h * (0.58 if nh == 1 else i / (nh + 1))
        box(T, F, (g, -hw, z - bw / 2), (g + bd, hw, z + bw / 2), '+x+z-z')
    # sill under the frame
    box(T, SL, (0, -HW - 0.04, -HH - 0.055), (d + 0.08, HW + 0.04, -HH + 0.005), '+x+y-y+z-z')
    if shutters:
        sw = w / 2 + 0.04
        for side in (-1, 1):
            y0, y1 = (side * (HW + 0.01), side * (HW + 0.01 + sw))
            box(T, SH, (0.015, min(y0, y1), -hh - 0.04), (0.055, max(y0, y1), hh + 0.04), '+x+y-y+z-z', uvmode='unit')
    return T


def door_part(w=1.0, h=2.15, frame=0.12, depth=0.10):
    """A front door on a wall at x = 0 facing +x; origin at the threshold (bottom centre)."""
    T = []
    F, SL, DL = 0, 3, 4
    hw, HW, H = w / 2, w / 2 + frame, h + frame
    d = depth
    face(T, F, [(d, -HW, h), (d, HW, h), (d, HW, H), (d, -HW, H)], (1, 0, 0), [(-HW, h), (HW, h), (HW, H), (-HW, H)])
    face(T, F, [(d, -HW, 0), (d, -hw, 0), (d, -hw, h), (d, -HW, h)], (1, 0, 0), [(-HW, 0), (-hw, 0), (-hw, h), (-HW, h)])
    face(T, F, [(d, hw, 0), (d, HW, 0), (d, HW, h), (d, hw, h)], (1, 0, 0), [(hw, 0), (HW, 0), (HW, h), (hw, h)])
    face(T, F, [(0, -HW, H), (d, -HW, H), (d, HW, H), (0, HW, H)], (0, 0, 1), [(0, -HW), (d, -HW), (d, HW), (0, HW)])
    face(T, F, [(0, -HW, 0), (d, -HW, 0), (d, -HW, H), (0, -HW, H)], (0, -1, 0), [(0, 0), (d, 0), (d, H), (0, H)])
    face(T, F, [(0, HW, 0), (d, HW, 0), (d, HW, H), (0, HW, H)], (0, 1, 0), [(0, 0), (d, 0), (d, H), (0, H)])
    g = 0.03
    face(T, F, [(g, -hw, h), (d, -hw, h), (d, hw, h), (g, hw, h)], (0, 0, -1), [(g, -hw), (d, -hw), (d, hw), (g, hw)])
    face(T, F, [(g, -hw, 0), (d, -hw, 0), (d, -hw, h), (g, -hw, h)], (0, 1, 0), [(g, 0), (d, 0), (d, h), (g, h)])
    face(T, F, [(g, hw, 0), (d, hw, 0), (d, hw, h), (g, hw, h)], (0, -1, 0), [(g, 0), (d, 0), (d, h), (g, h)])
    face(T, DL, [(g, -hw, 0), (g, hw, 0), (g, hw, h), (g, -hw, h)], (1, 0, 0), [(-hw, 0), (hw, 0), (hw, h), (-hw, h)])
    # a small canopy roof over the door
    box(T, SL, (0, -HW - 0.25, H + 0.05), (0.62, HW + 0.25, H + 0.12), '+x+y-y+z-z')
    return T


def chimney_part():
    """A plastered chimney with a sheet-metal cap; origin at the bottom centre (sunk into the roof)."""
    T = []
    WALL, SL = 5, 3
    plaster = (PLASTER * 17, 230, 0, 255)  # style plaster, a light colour
    box(T, WALL, (-0.28, -0.28, 0.0), (0.28, 0.28, 1.5), '+x-x+y-y', color=plaster, uv1=(9.0, 9.0))
    box(T, SL, (-0.38, -0.38, 1.5), (0.38, 0.38, 1.56), '+x-x+y-y+z-z')
    box(T, SL, (-0.14, -0.14, 1.56), (0.14, 0.14, 1.72), '+x-x+y-y+z')
    return T


PARTS = {
    'SM_Part_WinTrad': lambda: window_part(0.9, 1.2, shutters=True),
    'SM_Part_WinPlain': lambda: window_part(1.1, 1.35, bars=(1, 1)),
    'SM_Part_WinWide': lambda: window_part(1.8, 1.5, frame=0.07, depth=0.07, bars=(1, 0)),
    'SM_Part_WinChurch': lambda: window_part(1.1, 3.0, frame=0.16, depth=0.14, bars=(1, 3)),
    'SM_Part_Door': door_part,
    'SM_Part_Chimney': chimney_part,
}
# size of each window's frame (for fitting it into a wall), m: width, height
PART_SIZE = {'SM_Part_WinTrad': (2.1, 1.4), 'SM_Part_WinPlain': (1.3, 1.55), 'SM_Part_WinWide': (1.94, 1.64),
             'SM_Part_WinChurch': (1.42, 3.32), 'SM_Part_Door': (1.24, 2.27)}


# ------------------------------------------------------------------ terrain and data

def read_dxf_meshes(path):
    """Yields (layer, vertices [(e, n, h)], faces [(i, j, k[, l])]) per polyface mesh."""
    with open(path, encoding='latin-1') as f:
        lines = f.read().splitlines()
    it = iter(range(0, len(lines) - 1, 2))
    pairs = [(lines[i].strip(), lines[i + 1].strip()) for i in it]
    i = 0
    n = len(pairs)
    while i < n:
        code, val = pairs[i]
        if code == '0' and val == 'POLYLINE':
            layer, verts, faces = '', [], []
            i += 1
            while i < n and pairs[i][0] != '0':
                if pairs[i][0] == '8':
                    layer = pairs[i][1]
                i += 1
            while i < n and pairs[i] == ('0', 'VERTEX'):
                i += 1
                rec = {}
                while i < n and pairs[i][0] != '0':
                    rec[pairs[i][0]] = pairs[i][1]
                    i += 1
                flags = int(rec.get('70', '0'))
                if flags & 128 and not flags & 64:  # face record
                    idx = [abs(int(rec[c])) for c in ('71', '72', '73', '74') if c in rec and int(rec[c]) != 0]
                    if len(idx) >= 3:
                        faces.append(idx)
                else:
                    verts.append((float(rec['10']), float(rec['20']), float(rec['30'])))
            if verts and faces:
                yield layer, verts, faces
        else:
            i += 1


class Terrain:
    """The game's own heightmap (what the Nanite landscape draws), metres relative to the airfield."""

    def __init__(self, raw, meta):
        self.size, self.sp, self.zs = meta['size'], meta['spacingM'], meta['zScale']
        self.half = (self.size - 1) * 0.5 * self.sp
        self.h = array.array('H')
        self.h.frombytes(open(os.path.join(raw, 'Valley_Heightmap.r16'), 'rb').read())

    def height(self, x, y):
        gx, gy = (x + self.half) / self.sp, (y + self.half) / self.sp
        i, j = int(gx), int(gy)
        fx, fy = gx - i, gy - j
        n = self.size - 1

        def v(c, r):
            return (self.h[min(n, r) * self.size + min(n, c)] - 32768) * self.zs / 128.0 / 100.0
        return (v(i, j) * (1 - fx) + v(i + 1, j) * fx) * (1 - fy) + (v(i, j + 1) * (1 - fx) + v(i + 1, j + 1) * fx) * fy


def convex_hull(points):
    pts = sorted(set(points))
    if len(pts) < 3:
        return pts

    def turn(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])
    lower, upper = [], []
    for p in pts:
        while len(lower) >= 2 and turn(lower[-2], lower[-1], p) <= 0:
            lower.pop()
        lower.append(p)
    for p in reversed(pts):
        while len(upper) >= 2 and turn(upper[-2], upper[-1], p) <= 0:
            upper.pop()
        upper.append(p)
    return lower[:-1] + upper[:-1]


def in_hull(hull, x, y):
    if len(hull) < 3:
        return False
    for k in range(len(hull)):
        a, b = hull[k], hull[(k + 1) % len(hull)]
        if (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]) < 0:
            return False
    return True


def in_tri2(p, a, b, c, eps=0.0):
    d1 = (p[0] - b[0]) * (a[1] - b[1]) - (a[0] - b[0]) * (p[1] - b[1])
    d2 = (p[0] - c[0]) * (b[1] - c[1]) - (b[0] - c[0]) * (p[1] - c[1])
    d3 = (p[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (p[1] - a[1])
    neg = d1 < -eps or d2 < -eps or d3 < -eps
    pos = d1 > eps or d2 > eps or d3 > eps
    return not (neg and pos)


# ------------------------------------------------------------------ buildings

class Building:
    def __init__(self, layer, pts, tris, terrain):
        self.layer = layer
        self.pts = pts
        self.tris = tris  # [a, b, c] with cross(b - a, c - a) outward
        self.terrain = terrain
        xs = [p[0] for p in pts]
        ys = [p[1] for p in pts]
        self.cx, self.cy = sum(xs) / len(xs), sum(ys) / len(ys)
        self.hull = convex_hull([(round(p[0], 2), round(p[1], 2)) for p in pts])
        self.area = 0.0
        for k in range(len(self.hull)):
            a, b = self.hull[k], self.hull[(k + 1) % len(self.hull)]
            self.area += a[0] * b[1] - b[0] * a[1]
        self.area = abs(self.area) / 2
        self.bbox = (min(xs), max(xs), min(ys), max(ys))
        self.seed = hash01(round(self.cx, 1), round(self.cy, 1))
        self.walls, self.roofs, self.others = [], [], []
        for t in tris:
            n = norm(cross(sub(t[1], t[0]), sub(t[2], t[0])))
            # the real walls are plumb (|nz| < 0.005); faces leaning back more than ~3 degrees are
            # roofs - church spires and steep hips are 70-85 degrees
            if -0.2 < n[2] < 0.05:
                self.walls.append((t, n))
            elif n[2] >= 0.05:
                self.roofs.append((t, n))
            else:
                self.others.append((t, n))
        # floor zero: the highest ground along the building (the uphill side's ground floor)
        samples = [terrain.height(p[0], p[1]) for p in self.hull] or [terrain.height(self.cx, self.cy)]
        self.z0 = max(samples)
        self.zmin_ground = min(samples)
        self.ztop = max(p[2] for p in pts)
        flat = all(n[2] > 0.97 for _, n in self.roofs) if self.roofs else True
        self.style = self.classify(flat)

    def classify(self, flat_roof):
        L = self.layer
        height = self.ztop - self.z0
        if L == 'Gebaeude Einzelhaus':
            if flat_roof:
                # many flat-roofed 'houses' are garages and annexes next to a house
                return ANNEX if height < 4.5 or self.area < 60 else MODERN
            if self.area < 220 and self.seed < 0.38 and height < 14:
                return WALSER
            return PLASTER
        if L in ('Sakrales Gebaeude', 'Kapelle'):
            return CHURCH
        if L in ('Sakraler Turm', 'Turm'):
            return TOWER
        if L == 'Offenes Gebaeude':
            return BARN
        if L == 'Mauer gross':
            return STONE
        if L in ('Im Bau', 'Lueftungsschacht'):
            return CONCRETE
        if L == 'Lagertank':
            return METAL
        if L in ('Flugdach', 'Bruecke gedeckt') or L.startswith('Verbindungsbr'):
            return CANOPY
        return PLASTER

    def color(self):
        return (self.style * 17, int(self.seed * 255), int(hash01(self.seed, 7) * 255), 255)

    # --- shell ---------------------------------------------------------------------------

    def shell(self):
        out = []
        col = self.color()
        H = self.terrain.height
        for t, n in self.walls:
            tl = math.hypot(n[0], n[1]) or 1.0
            tx, ty = -n[1] / tl, n[0] / tl
            v = []
            for p in t:
                s = p[0] * tx + p[1] * ty
                v.append((p[0], p[1], p[2], s, p[2], p[2] - H(p[0], p[1]), p[2] - self.z0, col))
            out.append(Tri(0, tuple(v)))
        for t, n in self.others:  # bottoms, overhangs facing down: wall material, never seen much
            v = [(p[0], p[1], p[2], p[0], p[1], p[2] - H(p[0], p[1]), p[2] - self.z0, col) for p in t]
            out.append(Tri(0, tuple(v)))
        for t, n in self.roofs:
            uvs = self.roof_uv(t, n)
            v = [(p[0], p[1], p[2], uv[0], uv[1], p[2] - H(p[0], p[1]), p[2] - self.z0, col) for p, uv in zip(t, uvs)]
            out.append(Tri(1, tuple(v)))
        out += self.roof_thickness(col)
        return out

    @staticmethod
    def roof_uv(t, n):
        hx, hy = n[0], n[1]
        hl = math.hypot(hx, hy)
        if hl < 0.05:  # flat roof
            return [(p[0], p[1]) for p in t]
        dx, dy = hx / hl, hy / hl  # downhill
        c = max(0.05, n[2])  # metres down the slope = horizontal distance / cos(slope)
        return [(p[0] * -dy + p[1] * dx, (p[0] * dx + p[1] * dy) / c) for p in t]

    def on_wall(self, m):
        """Is point m (x, y, z) in the plane of one of this building's walls, within it?"""
        for t, n in self.walls:
            if abs(dot(sub(m, t[0]), n)) > 0.06:
                continue
            tl = math.hypot(n[0], n[1]) or 1.0
            tx, ty = -n[1] / tl, n[0] / tl
            q = [(p[0] * tx + p[1] * ty, p[2]) for p in t]
            if in_tri2((m[0] * tx + m[1] * ty, m[2]), q[0], q[1], q[2], eps=1e-3):
                return True
        return False

    def roof_thickness(self, col):
        """Edge boards along the free roof edges and a board underside 20 cm below the roof."""
        out = []
        H = self.terrain.height
        key = lambda p: (round(p[0], 2), round(p[1], 2), round(p[2], 2))
        count = {}
        for t, n in self.roofs:
            for k in range(3):
                a, b = key(t[k]), key(t[(k + 1) % 3])
                e = (a, b) if a < b else (b, a)
                count[e] = count.get(e, 0) + 1
        for t, n in self.roofs:
            uvs = self.roof_uv(t, n)
            low = [(p[0], p[1], p[2] - ROOF_T) for p in t]
            # underside: the roof turned over, ROOF_T lower
            v = [(p[0], p[1], p[2], uv[0], uv[1], p[2] - H(p[0], p[1]), p[2] - self.z0, col) for p, uv in zip(low, uvs)]
            out.append(Tri(2, (v[0], v[2], v[1])))
            cxt = sum(p[0] for p in t) / 3
            cyt = sum(p[1] for p in t) / 3
            for k in range(3):
                a, b = t[k], t[(k + 1) % 3]
                ka, kb = key(a), key(b)
                if count.get((ka, kb) if ka < kb else (kb, ka), 0) != 1:
                    continue  # ridge, hip or valley: shared with another roof face
                mid = ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2)
                if self.on_wall(mid) or self.on_wall((mid[0], mid[1], mid[2] - ROOF_T * 0.5)):
                    continue  # the roof meets a wall here: no edge board against it
                outward = (mid[0] - cxt, mid[1] - cyt, 0.0)
                el = math.hypot(b[0] - a[0], b[1] - a[1])
                pts = [a, b, (b[0], b[1], b[2] - ROOF_T), (a[0], a[1], a[2] - ROOF_T)]
                uv0 = [(0.0, a[2]), (el, b[2]), (el, b[2] - ROOF_T), (0.0, a[2] - ROOF_T)]
                uv1 = [(p[2] - H(p[0], p[1]), p[2] - self.z0) for p in pts]
                face(out, 2, pts, outward, uv0, uv1, col)
        return out

    # --- facade ---------------------------------------------------------------------------

    def wall_planes(self):
        """Wall triangles grouped by plane: [(n (unit, horizontal), offset d, [2D triangles (s, z)])]."""
        groups = {}
        for t, n in self.walls:
            hl = math.hypot(n[0], n[1])
            nx, ny = n[0] / hl, n[1] / hl
            ang = round(math.degrees(math.atan2(ny, nx)) / 3.0)
            d = t[0][0] * nx + t[0][1] * ny
            k = (ang, round(d / 0.25))
            g = groups.setdefault(k, [nx, ny, d, [], 0])
            tx, ty = -ny, nx
            g[3].append([(p[0] * tx + p[1] * ty, p[2]) for p in t])
        return [(g[0], g[1], g[2], g[3]) for g in groups.values()]

    def facade(self, neighbours):
        """Window, door and chimney placements: {part: [(x, y, z, yaw, sx, sy, sz, c0, c1, c2)]}."""
        st = self.style
        plan = {
            PLASTER: dict(part='SM_Part_WinTrad' if self.seed < 0.74 and self.ztop - self.z0 < 14 else 'SM_Part_WinPlain', bay=2.9, floor=2.85,
                          sill=0.95, scale=1.0),
            WALSER: dict(part='SM_Part_WinTrad', bay=2.5, floor=2.6, sill=0.9, scale=0.9),
            MODERN: dict(part='SM_Part_WinWide' if self.seed < 0.6 else 'SM_Part_WinPlain', bay=2.5, floor=3.0, sill=0.9, scale=1.0),
            CHURCH: dict(part='SM_Part_WinChurch', bay=3.8, floor=99.0, sill=2.4, scale=1.0),
            TOWER: dict(part='SM_Part_WinChurch', bay=99.0, floor=99.0, sill=None, scale=0.8),
        }.get(st)
        out = {}
        if plan is None:
            return out
        H = self.terrain.height
        # per building: shutter / door colour, frame style (0 white, 0.5 anthracite, 1 wood)
        c0 = hash01(self.seed, 3)
        frame = 1.0 if st == WALSER else (0.5 if st == MODERN else (1.0 if hash01(self.seed, 5) < 0.18 else 0.0))
        part = plan['part']
        sc = plan['scale']
        pw, ph = PART_SIZE[part]
        pw, ph = pw * sc, ph * sc
        walls = self.wall_planes()
        placed = []

        def fits(tris, s, z, hw, hh):
            for q in ((s - hw, z - hh), (s + hw, z - hh), (s + hw, z + hh), (s - hw, z + hh), (s, z)):
                if not any(in_tri2(q, t[0], t[1], t[2], eps=1e-4) for t in tris):
                    return False
            return True

        def outside_free(nx, ny, x, y):
            ox, oy = x + nx * 0.4, y + ny * 0.4
            return not any(in_hull(o.hull, ox, oy) for o in neighbours)

        doors = []
        if st in (PLASTER, WALSER, MODERN, CHURCH):
            # the front door: the longest wall (churches: the shortest, the gable end)
            cand = []
            for nx, ny, d, tris in walls:
                s0 = min(p[0] for t in tris for p in t)
                s1 = max(p[0] for t in tris for p in t)
                if s1 - s0 >= 3.0:
                    cand.append((s1 - s0, nx, ny, d, tris, s0, s1))
            if cand:
                cand.sort(key=lambda c: c[0], reverse=st != CHURCH)
                L, nx, ny, d, tris, s0, s1 = cand[0]
                tx, ty = -ny, nx
                ds = 1.3 if st == CHURCH else 1.0
                s = (s0 + s1) / 2 + (hash01(self.seed, 11) - 0.5) * max(0.0, L - 3.0) * 0.6
                x, y = nx * d + tx * s, ny * d + ty * s
                g = H(x, y)
                if fits(tris, s, g + 1.2 * ds, 0.66 * ds, 1.18 * ds) and outside_free(nx, ny, x, y):
                    doors.append((nx, ny, d, s, g, ds))
                    out.setdefault('SM_Part_Door', []).append(
                        (x, y, g + 0.01, math.degrees(math.atan2(ny, nx)), ds, ds, ds, c0, hash01(self.seed, 13), frame))
        for nx, ny, d, tris in walls:
            s0 = min(p[0] for t in tris for p in t)
            s1 = max(p[0] for t in tris for p in t)
            L = s1 - s0
            if L < pw + 0.8:
                continue
            tx, ty = -ny, nx
            yaw = math.degrees(math.atan2(ny, nx))
            top = max(p[1] for t in tris for p in t)
            if plan['sill'] is None:  # tower: one opening high up per wall
                rows = [top - 2.6 - ph / 2]
            else:
                rows = []
                z = self.z0 + plan['sill'] + ph / 2
                while z + ph / 2 < top - 0.35 and len(rows) < 12:
                    rows.append(z)
                    z += plan['floor']
            n = max(1, int((L - 1.2 - pw) / plan['bay']) + 1)
            total = (n - 1) * plan['bay']
            if total + pw > L - 0.8:
                n, total = 1, 0.0
            for zc in rows:
                for i in range(n):
                    s = (s0 + s1) / 2 - total / 2 + i * plan['bay']
                    x, y = nx * d + tx * s, ny * d + ty * s
                    if zc - ph / 2 < H(x, y) + 0.5:
                        continue  # below or too near the ground here
                    if not fits(tris, s, zc, pw / 2 + 0.12, ph / 2 + 0.12):
                        continue
                    if any(abs(dd - d) < 0.3 and dnx * nx + dny * ny > 0.99 and abs(s - ds_) < (pw / 2 + 0.75 * dsc + 0.3) and zc - ph / 2 < g_ + 2.4 * dsc
                           for dnx, dny, dd, ds_, g_, dsc in doors):
                        continue  # the door is here
                    if not outside_free(nx, ny, x, y):
                        continue  # against the neighbour's wall
                    placed.append((x, y, zc, yaw, sc, sc, sc, c0, hash01(x, y), frame))
        if placed:
            out[part] = placed
        if st in (PLASTER, WALSER) and self.area >= 50:
            out['SM_Part_Chimney'] = self.chimneys()
        return out

    def chimneys(self):
        sloped = [(t, n) for t, n in self.roofs if n[2] < 0.97]
        if not sloped:
            return []
        ridge = max(p[2] for t, _ in sloped for p in t)
        x0, x1, y0, y1 = self.bbox
        main = max(self.walls, key=lambda tn: math.hypot(tn[0][1][0] - tn[0][0][0], tn[0][1][1] - tn[0][0][1]), default=None)
        yaw = math.degrees(math.atan2(main[1][1], main[1][0])) if main else 0.0
        want = 2 if self.area > 260 else 1
        res = []
        for k in range(40):
            if len(res) >= want:
                break
            x = x0 + (x1 - x0) * (0.2 + 0.6 * hash01(self.seed, k, 1))
            y = y0 + (y1 - y0) * (0.2 + 0.6 * hash01(self.seed, k, 2))
            z = None
            for t, n in sloped:
                if in_tri2((x, y), (t[0][0], t[0][1]), (t[1][0], t[1][1]), (t[2][0], t[2][1])):
                    # height of the roof plane at (x, y)
                    zz = t[0][2] - (n[0] * (x - t[0][0]) + n[1] * (y - t[0][1])) / n[2]
                    z = zz if z is None else max(z, zz)
            if z is None or z < ridge - 1.6 or z > ridge - 0.3:
                continue
            if any(math.hypot(x - r[0], y - r[1]) < 4.0 for r in res):
                continue
            res.append((x, y, z - 0.35, yaw, 1.0, 1.0, 1.0, 0.0, hash01(x, y), 0.0))
        return res


# ------------------------------------------------------------------ main

def main():
    area, project = sys.argv[1], sys.argv[2]
    raw = os.path.join(project, 'Content', 'Raw')
    meta = json.load(open(os.path.join(raw, 'Valley_Heightmap.json')))
    e0, n0 = meta['source']['centerLV95']
    h0 = meta['source']['groundElevationM']
    th = math.radians(meta['source']['azimuthDeg'])
    s, c = math.sin(th), math.cos(th)
    half = (meta['size'] - 1) * 0.5 * meta['spacingM']
    terrain = Terrain(raw, meta)
    shifts = []
    buildings = []
    for path in sorted(glob.glob(os.path.join(area, 'buildings', '*.dxf'))):
        for layer, verts, faces in read_dxf_meshes(path):
            if layer.startswith('Unterirdisch'):
                continue  # underground: not visible
            # LV95 -> game frame (inverse of build_terrain.sample_grid): x north, y east, metres
            pts = []
            for e, nn, h in verts:
                de, dn = e - e0, nn - n0
                pts.append((de * s + dn * c, de * c - dn * s, h - h0))
            cx = sum(p[0] for p in pts) / len(pts)
            cy = sum(p[1] for p in pts) / len(pts)
            if abs(cx) > half - 20 or abs(cy) > half - 20:
                continue
            # Sit the building on the game's terrain: its base goes to the lowest ground under its
            # walls; every wall bottom then reaches down to the ground below it (plus SKIRT_M).
            zmin = min(p[2] for p in pts)
            bottom = [k for k, p in enumerate(pts) if p[2] < zmin + 0.05]
            ground = {k: terrain.height(pts[k][0], pts[k][1]) for k in bottom}
            shift = min(ground.values()) - zmin
            shifts.append(shift)
            pts = [(x, y, z + shift) for x, y, z in pts]
            for k in bottom:
                x, y, z = pts[k]
                pts[k] = (x, y, min(z, ground[k]) - SKIRT_M)
            tris = []
            for f in faces:
                for k in range(1, len(f) - 1):
                    tris.append([pts[f[0] - 1], pts[f[k] - 1], pts[f[k + 1] - 1]])
            # Orient every face outward on its own (the source faces are not consistently wound):
            # its normal must point away from the building's centre line.
            zc = sum(p[2] for p in pts) / len(pts)
            fixed = []
            for a, b, d in tris:
                n = cross(sub(b, a), sub(d, a))
                if dot(n, n) < 1e-10:
                    continue
                f = ((a[0] + b[0] + d[0]) / 3 - cx, (a[1] + b[1] + d[1]) / 3 - cy, (a[2] + b[2] + d[2]) / 3 - zc)
                if abs(n[2]) > 0.7 * math.sqrt(dot(n, n)):
                    out = n[2] * f[2]  # roofs and floors: up / down from the middle
                else:
                    out = n[0] * f[0] + n[1] * f[1]  # walls: away from the centre line
                fixed.append([a, b, d] if out >= 0 else [a, d, b])
            buildings.append(Building(layer, pts, fixed, terrain))

    # neighbours for the facade check (a 60 m grid)
    grid = {}
    for b in buildings:
        grid.setdefault((int(b.cx // 60), int(b.cy // 60)), []).append(b)

    chunks = {}
    parts = {}
    footprints = []
    styles = {}
    for b in buildings:
        key = (int(math.floor(b.cx / CHUNK_M)), int(math.floor(b.cy / CHUNK_M)))
        chunks.setdefault(key, []).extend(b.shell())
        near = [o for i in (-1, 0, 1) for j in (-1, 0, 1) for o in grid.get((int(b.cx // 60) + i, int(b.cy // 60) + j), []) if o is not b]
        for part, inst in b.facade(near).items():
            parts.setdefault(part, []).extend(inst)
        rad = max(math.hypot(p[0] - b.cx, p[1] - b.cy) for p in b.pts)
        footprints.append([round(b.cx, 1), round(b.cy, 1), round(rad + 3.0, 1)])  # trees keep clear
        styles[STYLE_NAMES[b.style]] = styles.get(STYLE_NAMES[b.style], 0) + 1

    shells = [('SM_Buildings_{}_{}'.format(i, j).replace('-', 'm'), t) for (i, j), t in sorted(chunks.items())]
    write_rcb2(os.path.join(raw, 'Valley_Buildings.bin'), SHELL_SLOTS, shells)
    write_rcb2(os.path.join(raw, 'Building_Parts.bin'), PART_SLOTS, [(name, make()) for name, make in PARTS.items()])
    with open(os.path.join(raw, 'Valley_Facades.bin'), 'wb') as f:
        f.write(b'RCF1')
        f.write(struct.pack('<i', len(parts)))
        for name, inst in sorted(parts.items()):
            bname = name.encode('utf-8')
            f.write(struct.pack('<i', len(bname)) + bname + struct.pack('<i', len(inst)))
            buf = bytearray()
            for x, y, z, yaw, sx, sy, sz, a0, a1, a2 in inst:
                buf += struct.pack('<10f', x * 100.0, y * 100.0, z * 100.0, yaw, sx, sy, sz, a0, a1, a2)
            f.write(buf)
    json.dump(footprints, open(os.path.join(raw, 'Valley_BuildingFootprints.json'), 'w'))
    json.dump(viewpoints(buildings, terrain), open(os.path.join(raw, 'Valley_BuildingViews.json'), 'w'), indent=1)

    ntri = sum(len(t) for _, t in shells)
    print('%d buildings, %d shell triangles in %d chunks' % (len(buildings), ntri, len(shells)))
    print('styles: ' + ', '.join('%s %d' % kv for kv in sorted(styles.items(), key=lambda kv: -kv[1])))
    print('parts: ' + ', '.join('%s %d' % (k.replace('SM_Part_', ''), len(v)) for k, v in sorted(parts.items())))
    shifts.sort()
    print('moved onto the terrain: median %+.1f m (%+.1f .. %+.1f)' % (shifts[len(shifts) // 2], shifts[0], shifts[-1]))
    meta['buildings'] = {'file': 'Valley_Buildings.bin', 'parts': 'Building_Parts.bin', 'facades': 'Valley_Facades.bin',
                         'footprints': 'Valley_BuildingFootprints.json', 'count': len(buildings),
                         'source': 'swissBUILDINGS3D 2.0 (2023), (c) swisstopo'}
    json.dump(meta, open(os.path.join(raw, 'Valley_Heightmap.json'), 'w'), indent=2)


def viewpoints(buildings, terrain):
    """A few close-ups and an overview for the in-game photo test (RCViewTour)."""
    H = terrain.height

    def free(x, y):
        return not any(in_hull(b.hull, x, y) for b in buildings if abs(b.cx - x) < 60 and abs(b.cy - y) < 60)

    def clear_sight(b, eye, target):
        """No other building between the eye and the target building."""
        for k in range(1, 20):
            t = k / 20.0
            px, py, pz = (eye[0] + (target[0] - eye[0]) * t, eye[1] + (target[1] - eye[1]) * t, eye[2] + (target[2] - eye[2]) * t)
            for o in buildings:
                if o is not b and abs(o.cx - px) < 50 and abs(o.cy - py) < 50 and pz < o.ztop and in_hull(o.hull, px, py):
                    return False
        return True

    def look_at(name, b, dist, up=1.7, fov=50):
        tz = b.z0 + min(6.0, (b.ztop - b.z0) * 0.45)
        best = None
        for k in range(32):
            a = math.radians(225 + k * 22.5)  # from the south-west first: the sunny side
            dd = dist * (1.0 if k < 16 else 1.6)
            x, y = b.cx + math.cos(a) * dd, b.cy + math.sin(a) * dd
            if free(x, y) and clear_sight(b, (x, y, H(x, y) + up), (b.cx, b.cy, tz)):
                best = (x, y)
                break
        if best is None:
            return None
        x, y = best
        return {'name': name, 'eye': [round(x, 2), round(y, 2), round(H(x, y) + up, 2)], 'target': [round(b.cx, 2), round(b.cy, 2), round(tz, 2)], 'fov': fov}

    near = lambda b: math.hypot(b.cx, b.cy)
    by = lambda st: sorted([b for b in buildings if b.style == st], key=near)
    out = []
    houses = [b for b in buildings if b.style in (PLASTER, WALSER)]
    if houses:
        dense = max(houses, key=lambda b: sum(1 for o in houses if abs(o.cx - b.cx) < 70 and abs(o.cy - b.cy) < 70))
        v = look_at('village', dense, 34.0, up=2.0, fov=55)
        if v:
            out.append(v)
        out.append({'name': 'village_air', 'eye': [round(dense.cx - 110, 2), round(dense.cy - 110, 2), round(H(dense.cx, dense.cy) + 70, 2)],
                    'target': [round(dense.cx, 2), round(dense.cy, 2), round(H(dense.cx, dense.cy) + 4, 2)], 'fov': 45})
        out.append({'name': 'from_pilot', 'eye': [-30.0, 0.0, round(H(-30.0, 0.0) + 1.7, 2)],
                    'target': [round(dense.cx, 2), round(dense.cy, 2), round(H(dense.cx, dense.cy) + 5, 2)], 'fov': 14})
    for st, name, dist in ((WALSER, 'walser', 16.0), (PLASTER, 'plaster', 20.0), (CHURCH, 'church', 40.0), (MODERN, 'modern', 42.0)):
        cands = by(st)
        if cands:
            v = look_at(name, cands[0], dist, fov=50)
            if v:
                out.append(v)
    return out


if __name__ == '__main__':
    main()
