"""Skyfield RC - trees, shrubs and grass. Used by build_skyfield_level.py.

Models: Poly Haven (CC0) glTF files in SourceArt/Models/<id>/<id>.gltf, imported once into
/Game/SkyfieldRC/Vegetation/<id>/ as Nanite static meshes.

  * grass: two LandscapeGrassType assets (short mown grass everywhere, taller meadow grass and
    dandelions away from the airfield). The ground material feeds them through a
    LandscapeGrassOutput node, so grass is generated around the camera at runtime.
  * trees and shrubs: scattered over the valley into an ARCVegetation actor (hierarchical
    instanced static meshes). Broadleaf trees on the valley floor, firs higher up the slopes,
    forest patches from two octaves of value noise; none on the airfield, the runway, in the lake
    or on rock. Trees get simple collision so the aircraft can hit them.
  * Megaplants (Fab, free; added in the editor with the Fab button into /Game/Megaplant_Library):
    when the Norway spruce and silver birch are there they replace the Poly Haven fir. They are
    skeletal meshes, drawn as instanced skinned meshes and bent by the DynamicWind plugin; each
    gets an invisible fir (spruce) or broadleaf tree (birch) of the same size as its collision.
"""
import array
import math
import os
import random

import unreal

VEG_DIR = '/Game/SkyfieldRC/Vegetation'

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()

GRASS_MODELS = ('grass_bermuda_01', 'grass_medium_01', 'grass_medium_02', 'dandelion_01')
SHRUB_MODELS = ('shrub_02', 'shrub_04')
BROADLEAF_MODELS = ('island_tree_01', 'island_tree_02', 'island_tree_03', 'tree_small_02')
FIR_MODELS = ('fir_tree_01',)

# Megaplants trees: four pre-built variants (A tallest .. D smallest) each
MEGAPLANTS = {
    'spruce': '/Game/Megaplant_Library/Tree_Norway_Spruce/Tree_Norway_Spruce_01/Tree_Norway_Spruce_01_{}',
    'birch': '/Game/Megaplant_Library/Tree_Silver_Birch/Tree_Silver_Birch_01/Tree_Silver_Birch_01_{}',
}
TREE_WIND = VEG_DIR + '/DW_TreeWind'


def log(msg):
    unreal.log('[SkyfieldRC] ' + msg)


def load_megaplants():
    """{'spruce': [(skeletal mesh, height m), ...], 'birch': [...]} for the trees that are in the project."""
    plants = {}
    for kind, pattern in MEGAPLANTS.items():
        variants = []
        for v in 'ABCD':
            path = pattern.format(v)
            mesh = unreal.load_asset(path) if eal.does_asset_exist(path) else None
            if isinstance(mesh, unreal.SkeletalMesh):
                variants.append((mesh, max(1.0, size_m(mesh)[2])))
        if variants:
            plants[kind] = variants
            log('Megaplants {}: {}'.format(kind, ', '.join('{} {:.1f} m'.format(m.get_name(), h) for m, h in variants)))
    return plants


def tree_wind():
    """The DynamicWind animation source shared by every Megaplants tree."""
    if eal.does_asset_exist(TREE_WIND):
        return unreal.load_asset(TREE_WIND)
    dw = tools.create_asset('DW_TreeWind', VEG_DIR, unreal.DynamicWindData, unreal.DynamicWindDataFactory())
    eal.save_loaded_asset(dw)
    return dw


# ------------------------------------------------------------------ import

def import_model(project_dir, asset_id):
    """Imports SourceArt/Models/<id>/<id>.gltf once. Returns its static meshes sorted by name."""
    dest = '{}/{}'.format(VEG_DIR, asset_id)
    reg = unreal.AssetRegistryHelpers.get_asset_registry()

    def meshes():
        found = [a.get_asset() for a in reg.get_assets_by_path(dest, recursive=True)
                 if str(a.asset_class_path.asset_name) == 'StaticMesh']
        return sorted(found, key=lambda m: m.get_name())

    have = meshes()
    if not have:
        src = os.path.join(project_dir, 'SourceArt', 'Models', asset_id, asset_id + '.gltf')
        if not os.path.exists(src):
            unreal.log_warning('[SkyfieldRC] missing model ' + src)
            return []
        log('importing ' + asset_id + ' (large trees take a few minutes)')
        task = unreal.AssetImportTask()
        task.set_editor_property('filename', src)
        task.set_editor_property('destination_path', dest)
        task.set_editor_property('automated', True)
        task.set_editor_property('replace_existing', True)
        task.set_editor_property('save', True)
        tools.import_asset_tasks([task])
        have = meshes()

    return have


def _instances(match):
    reg = unreal.AssetRegistryHelpers.get_asset_registry()
    out = []
    for a in reg.get_assets_by_path(VEG_DIR, recursive=True):
        if str(a.asset_class_path.asset_name) != 'MaterialInstanceConstant':
            continue
        mi = a.get_asset()
        parent = mi.get_editor_property('parent')
        if match(parent.get_name() if parent else ''):
            out.append(mi)
    return out


def foliage_instances():
    """Material instances of leaves, needles and grass: glTF 'BLEND'/'MASK' materials, or ones
    already moved to M_RCFoliage."""
    return _instances(lambda p: 'Blend' in p or 'Mask' in p or p == 'M_RCFoliage')


def bark_instances():
    """Trunks and branches: glTF 'OPAQUE' materials, or ones already moved to M_RCBark (tree models only)."""
    return [mi for mi in _instances(lambda p: 'Opaque' in p or p == 'M_RCBark')
            if any(k in mi.get_path_name() for k in BROADLEAF_MODELS + FIR_MODELS)]


def sample_textures():
    """(base colour, normal, roughness) textures of one foliage instance, used as the master's defaults"""
    for mi in foliage_instances():
        tex = {str(p.parameter_info.name): p.parameter_value for p in mi.get_editor_property('texture_parameter_values')}
        if all(tex.get(k) for k in ('BaseColorTexture', 'NormalTexture', 'MetallicRoughnessTexture')):
            return tex['BaseColorTexture'], tex['NormalTexture'], tex['MetallicRoughnessTexture']
    return None


def _reparent(instances, master, what):
    moved = 0
    for mi in instances():
        if mi.get_editor_property('parent') != master:
            mi.set_editor_property('parent', master)
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi)
            moved += 1
    still = [mi.get_name() for mi in instances() if mi.get_editor_property('parent') != master]
    log('{} material: {} instances moved{}'.format(what, moved, '; NOT moved: ' + ', '.join(still) if still else ''))


# Wind sway per plant (see sway_offset in build_skyfield_level.py):
#   (name contains, SwayHeight m, SwayAmount cm per m/s at that height, Flutter cm per m/s)
# Leaves and bark of a tree use the same height and amount so they bend together.
# SwayHeight is the model's own height (before instance scaling): bend = (local height / SwayHeight)^2.
#   (name contains, SwayHeight m, SwayAmount cm per m/s at that height, Flutter cm per m/s, SwaySpeed)
SWAY = (
    (('grass', 'dandelion'), 0.2, 3.0, 0.3, 2.6),
    (('shrub',), 1.5, 1.8, 0.2, 1.6),
    (('fir',), 16.0, 4.0, 0.08, 0.7),
    (('island_tree',), 4.0, 3.5, 0.15, 1.0),
    (('tree_small',), 4.5, 3.5, 0.15, 1.0),
)

# Grass and dandelion tufts are dark against the lawn from above: lighten them a little.
GRASS_TINT = unreal.LinearColor(1.25, 1.3, 1.1, 1.0)


def set_sway(instances):
    done = 0
    for mi in instances:
        name = mi.get_name()
        for keys, height, amount, flutter, speed in SWAY:
            if any(k in name for k in keys):
                mel.set_material_instance_scalar_parameter_value(mi, 'SwayHeight', height)
                mel.set_material_instance_scalar_parameter_value(mi, 'SwayAmount', amount)
                mel.set_material_instance_scalar_parameter_value(mi, 'Flutter', flutter)
                mel.set_material_instance_scalar_parameter_value(mi, 'SwaySpeed', speed)
                mel.set_material_instance_scalar_parameter_value(mi, 'WindBias', 0.0)
                if 'grass' in keys:
                    mel.set_material_instance_vector_parameter_value(mi, 'Tint', GRASS_TINT)
                eal.save_loaded_asset(mi)
                done += 1
                break
    log('wind sway set on {} materials'.format(done))


def use_foliage_material(master):
    """glTF leaves come in translucent (unlit-looking, no shadows, slow): move them to the masked,
    two-sided foliage master. The texture parameters have the same names, so they carry over."""
    _reparent(foliage_instances, master, 'foliage')


def use_bark_material(master):
    """The glTF importer's opaque parent lives in an engine plugin and lacks the Nanite and
    instanced-mesh usage flags, so in a game the trunks would render with the default material."""
    _reparent(bark_instances, master, 'bark')


def prepare_mesh(mesh, foliage=True, obstacle=False):
    changed = False
    ns = mesh.get_editor_property('nanite_settings')
    if not ns.get_editor_property('enabled'):
        ns.set_editor_property('enabled', True)
        changed = True
    if foliage and ns.get_editor_property('shape_preservation') != unreal.NaniteShapePreservation.PRESERVE_AREA:
        # keeps thin leaves and blades from thinning out as Nanite simplifies them with distance
        ns.set_editor_property('shape_preservation', unreal.NaniteShapePreservation.PRESERVE_AREA)
        changed = True
    if changed:
        mesh.set_editor_property('nanite_settings', ns)
    if obstacle:
        # Trunk capsule + crown spheres fitted to the bounds (C++: the editor scripting collision
        # functions return -1 and do nothing in a commandlet, so the trees used to have no collision).
        body = mesh.get_editor_property('body_setup')
        has_shapes = body is not None and (len(body.get_editor_property('agg_geom').get_editor_property('sphere_elems')) > 0)
        if not has_shapes:
            shapes = unreal.RCEditorTools.set_tree_collision(mesh, any(k in mesh.get_name() for k in FIR_MODELS))
            log('{}: tree collision, {} shapes'.format(mesh.get_name(), shapes))
            changed = True
    if changed:
        eal.save_loaded_asset(mesh)


def pivot_offset(mesh):
    """glTF variants sit side by side; the importer bakes that offset into each mesh.
    Returns the XY offset of the mesh's footprint centre from its origin."""
    b = mesh.get_bounds()
    return (b.origin.x, b.origin.y)


def size_m(mesh):
    b = mesh.get_bounds()
    return (b.box_extent.x * 2 / 100.0, b.box_extent.y * 2 / 100.0, (b.origin.z + b.box_extent.z) / 100.0)


def import_all(project_dir):
    models = {}
    for mid in GRASS_MODELS + SHRUB_MODELS + BROADLEAF_MODELS + FIR_MODELS:
        ms = import_model(project_dir, mid)
        is_tree = mid in BROADLEAF_MODELS + FIR_MODELS
        for m in ms:
            prepare_mesh(m, foliage=True, obstacle=is_tree)
        models[mid] = ms
        log('{}: {} meshes {}'.format(mid, len(ms), ', '.join('{} {:.1f}x{:.1f}x{:.1f} m'.format(m.get_name(), *size_m(m)) for m in ms[:6])))
    return models


# ------------------------------------------------------------------ grass

def per_platform_float(v):
    p = unreal.PerPlatformFloat()
    p.set_editor_property('default', v)
    return p


def per_platform_int(v):
    p = unreal.PerPlatformInt()
    p.set_editor_property('default', int(v))
    return p


def grass_type(name, varieties):
    """varieties: (mesh, density per 10 m2, cull distance m, min scale, max scale, shadow)"""
    path = '{}/{}'.format(VEG_DIR, name)
    gt = unreal.load_asset(path) if eal.does_asset_exist(path) else None
    if gt is None:
        factory = unreal.LandscapeGrassTypeFactory() if hasattr(unreal, 'LandscapeGrassTypeFactory') else None
        gt = tools.create_asset(name, VEG_DIR, unreal.LandscapeGrassType, factory)
    out = []
    for mesh, density, cull, smin, smax, shadow in varieties:
        v = unreal.GrassVariety()
        v.set_editor_property('grass_mesh', mesh)
        v.set_editor_property('grass_density', per_platform_float(density))
        v.set_editor_property('use_grid', False)
        v.set_editor_property('placement_jitter', 1.0)
        v.set_editor_property('start_cull_distance', per_platform_int(cull * 100 * 0.7))
        v.set_editor_property('end_cull_distance', per_platform_int(cull * 100))
        v.set_editor_property('scaling', unreal.GrassScaling.UNIFORM)
        v.set_editor_property('scale_x', unreal.FloatInterval(smin, smax))
        v.set_editor_property('random_rotation', True)
        v.set_editor_property('align_to_surface', True)
        v.set_editor_property('cast_dynamic_shadow', shadow)
        v.set_editor_property('cast_contact_shadow', True)
        v.set_editor_property('use_landscape_lightmap', False)
        # sway only near the camera, and keep cached shadows still (see ARCVegetation::AddSet)
        try:
            v.set_editor_property('instance_world_position_offset_disable_distance', int(cull * 100 * 0.6))
            v.set_editor_property('shadow_cache_invalidation_behavior', unreal.ShadowCacheInvalidationBehavior.STATIC)
        except Exception as e:  # noqa: BLE001
            unreal.log_warning('[SkyfieldRC] grass sway settings: {}'.format(e))
        out.append(v)
    gt.set_editor_property('grass_varieties', out)
    eal.save_loaded_asset(gt)
    return gt


def build_grass_types(models):
    def pick(mid, *keys):
        return [m for m in models.get(mid, []) if any(k in m.get_name() for k in keys)]

    # Poly Haven tufts are real size (10-20 cm). Mown airfield grass uses them as they are, densely;
    # the meadow scales the larger tufts up to 25-45 cm. Densities are instances per 10 m2.
    # the tiny/small tufts (5-15 cm) vanish against the ground; the wide 'large' and 'mid' clumps
    # scaled up make a continuous mown sward
    short = []
    for m in pick('grass_medium_01', 'large'):
        short.append((m, 22.0, 40, 1.8, 2.8, False))
    for m in pick('grass_medium_01', 'mid'):
        short.append((m, 14.0, 35, 1.3, 2.0, False))
    meadow = []
    for m in pick('grass_medium_01', 'mid', 'tall', 'large'):
        meadow.append((m, 11.0, 80, 1.6, 2.8, True))
    for m in pick('grass_medium_02', '_'):
        meadow.append((m, 6.0, 60, 1.2, 2.0, False))
    for m in models.get('dandelion_01', []):
        meadow.append((m, 0.6, 50, 1.0, 1.5, False))
    # mown strip: dense 5-10 cm turf tufts; the lawn texture underneath does most of the work.
    # (grass_bermuda_01 is not used: its opaque material shows its black texture background.)
    mown = []
    for m in pick('grass_medium_01', 'tiny', 'small', 'mid'):
        mown.append((m, 9.0, 25, 0.55, 0.85, False))
    gts = {}
    if mown:
        gts['Mown'] = grass_type('LGT_MownGrass', mown)
    if short:
        gts['Short'] = grass_type('LGT_ShortGrass', short)
    if meadow:
        gts['Meadow'] = grass_type('LGT_Meadow', meadow)
    log('grass types: ' + ', '.join('{} ({} varieties)'.format(k, len(v.get_editor_property('grass_varieties'))) for k, v in gts.items()))
    return gts


# ------------------------------------------------------------------ scatter

class Terrain:
    """Valley heights in memory (same data and lookup as the flight model)."""

    def __init__(self, raw_dir, meta):
        self.size = meta['size']
        self.spacing = meta['spacingM']
        self.zscale = meta['zScale']
        self.half = (self.size - 1) * 0.5 * self.spacing
        self.h = array.array('H')
        with open(os.path.join(raw_dir, 'Valley_Heightmap.r16'), 'rb') as f:
            self.h.frombytes(f.read())

    def vertex(self, col, row):
        col = min(self.size - 1, max(0, col))
        row = min(self.size - 1, max(0, row))
        return (self.h[row * self.size + col] - 32768) * self.zscale / 128.0 / 100.0

    def height(self, n, e):
        gx = (n + self.half) / self.spacing
        gy = (e + self.half) / self.spacing
        i, j = int(gx), int(gy)
        fx, fy = gx - i, gy - j
        h00, h10 = self.vertex(i, j), self.vertex(i + 1, j)
        h01, h11 = self.vertex(i, j + 1), self.vertex(i + 1, j + 1)
        if fx >= fy:
            return h00 + (h10 - h00) * fx + (h11 - h10) * fy
        return h00 + (h01 - h00) * fy + (h11 - h01) * fx

    def normal_z(self, n, e, d=3.0):
        dn = (self.height(n + d, e) - self.height(n - d, e)) / (2 * d)
        de = (self.height(n, e + d) - self.height(n, e - d)) / (2 * d)
        return 1.0 / math.sqrt(1.0 + dn * dn + de * de)


class ValueNoise:
    def __init__(self, seed, cell):
        self.seed = seed
        self.cell = cell

    def _v(self, i, j):
        h = (i * 374761393 + j * 668265263 + self.seed * 2147483647) & 0xFFFFFFFF
        h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
        return (h & 0xFFFF) / 65535.0

    def __call__(self, x, y):
        x /= self.cell
        y /= self.cell
        i, j = math.floor(x), math.floor(y)
        fx, fy = x - i, y - j
        fx = fx * fx * (3 - 2 * fx)
        fy = fy * fy * (3 - 2 * fy)
        a = self._v(i, j) + (self._v(i + 1, j) - self._v(i, j)) * fx
        b = self._v(i, j + 1) + (self._v(i + 1, j + 1) - self._v(i, j + 1)) * fx
        return a + (b - a) * fy


def scatter(terrain, world, models, plants=None):
    """Returns ({mesh: [unreal.Transform, ...]} for trees and shrubs, the set of shrub meshes,
    {stand-in mesh: [transforms]} invisible collision for the Megaplants trees)."""
    rng = random.Random(1234)
    forest_a, forest_b = ValueNoise(11, 420.0), ValueNoise(23, 130.0)
    birch_groves = ValueNoise(37, 160.0)
    broadleaf = [m for mid in BROADLEAF_MODELS for m in models.get(mid, [])]
    firs = [m for mid in FIR_MODELS for m in models.get(mid, [])]
    shrubs = [m for mid in SHRUB_MODELS for m in models.get(mid, [])]
    plants = plants or {}
    spruces, birches = plants.get('spruce', []), plants.get('birch', [])
    out = {}
    proxies = {}
    offsets = {}
    heights = {}
    for m, _ in spruces + birches:
        offsets[m] = (0.0, 0.0)  # Megaplants pivots are at the foot of the trunk

    def scale_to(mesh, height_m):
        """the models are small trees (3.5-5 m); scale them to the wanted height"""
        if mesh not in heights:
            heights[mesh] = max(0.5, size_m(mesh)[2])
        return min(4.0, max(0.6, height_m / heights[mesh]))

    def place(mesh, n, e, scale, sink, into=None):
        if mesh not in offsets:
            offsets[mesh] = pivot_offset(mesh)
        ox, oy = offsets[mesh]
        yaw = rng.uniform(0.0, 360.0)
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        # rotate about the footprint centre, not the baked-in variant offset
        px = n * 100.0 - (c * ox - s * oy) * scale
        py = e * 100.0 - (s * ox + c * oy) * scale
        pz = (terrain.height(n, e) - sink) * 100.0
        rot = unreal.Rotator(roll=rng.uniform(-2.5, 2.5), pitch=rng.uniform(-2.5, 2.5), yaw=yaw)
        t = unreal.Transform(unreal.Vector(px, py, pz), rot, unreal.Vector(scale, scale, scale))
        (out if into is None else into).setdefault(mesh, []).append(t)

    def place_plant(variants, stand_ins, n, e, height_m, sink):
        """a Megaplants tree of about height_m, plus an invisible stand-in of the same size that
        the aircraft collides with"""
        fits = [(m, height_m / h) for m, h in variants if 0.72 <= height_m / h <= 1.3]
        if fits:
            m, scale = rng.choice(fits)
        else:
            m, h = min(variants, key=lambda v: abs(math.log(height_m / v[1])))
            scale = min(1.3, max(0.72, height_m / h))
        place(m, n, e, scale, sink)
        if stand_ins:
            s = rng.choice(stand_ins)
            place(s, n, e, scale_to(s, height_m), sink, into=proxies)

    # building footprints (real valley): no tree or shrub inside or right against a house
    bgrid = {}
    for bn, be, br in world.get('buildings', []):
        bgrid.setdefault((int(bn // 50), int(be // 50)), []).append((bn, be, br))

    def in_building(n, e):
        i, j = int(n // 50), int(e // 50)
        for di in (-1, 0, 1):
            for dj in (-1, 0, 1):
                for bn, be, br in bgrid.get((i + di, j + dj), ()):
                    if (n - bn) ** 2 + (e - be) ** 2 < br * br:
                        return True
        return False

    def clear(n, e, margin):
        if math.hypot(n, e) < world['airfield_clear'] + margin:
            return True
        if bgrid and in_building(n, e):
            return True
        rn, re = world['ridge']
        if math.hypot(n - rn, e - re) < 45.0 + margin:
            return True
        if world.get('lake'):
            ln, le, lr = world['lake']
            if math.hypot(n - ln, e - le) < lr + 20.0 + margin:
                return True
        return False

    # real valley: forest density from the aerial photo (Tools/TerrainBuild), row = east, col = north
    fmap, fsize = None, 0
    if world.get('forest_map') and os.path.exists(world['forest_map']):
        fsize = world['forest_size']
        with open(world['forest_map'], 'rb') as f:
            fmap = f.read()
        half = (terrain.size - 1) * 0.5 * terrain.spacing

    def forest_density(n, e):
        if fmap is None:
            forest = 0.62 * forest_a(n, e) + 0.38 * forest_b(n, e)
            return min(1.0, max(0.0, (forest - 0.48) * 3.2))
        col = int((n + half) / (2 * half) * fsize)
        row = int((e + half) / (2 * half) * fsize)
        if not (0 <= col < fsize and 0 <= row < fsize):
            return 0.0
        return fmap[row * fsize + col] / 255.0

    limit = world['limit']
    step = 7.0 if fmap is not None else 11.0  # mapped forests are denser, close-packed spruce
    tree_line = world.get('tree_line', 1.0e6)
    n = -limit
    trees = 0
    while n < limit:
        e = -limit
        while e < limit:
            tn, te = n + rng.uniform(0, step), e + rng.uniform(0, step)
            e += step
            if clear(tn, te, 0.0):
                continue
            h = terrain.height(tn, te)
            nz = terrain.normal_z(tn, te)
            if nz < 0.80 or h < world['water'] + 0.5:
                continue  # rock faces and the shore
            p = forest_density(tn, te)
            if fmap is not None:
                # Real valley: spruce only (no broadleaf 'island' trees in the Alps), where the photo
                # shows forest; shorter towards the tree line and none above it. Shrubs on forest
                # edges and scattered on the meadows.
                p *= min(1.0, max(0.0, (tree_line - h) / 120.0))
                if (spruces or firs) and p > 0.12 and rng.random() < p * 0.9:
                    stunt = 0.55 + 0.45 * min(1.0, max(0.0, (tree_line - h) / 300.0))
                    height_m = rng.uniform(12.0, 26.0) * stunt
                    if spruces:
                        place_plant(spruces, firs, tn, te, height_m, 0.3)
                    else:
                        m = rng.choice(firs)
                        place(m, tn, te, scale_to(m, height_m), 0.3)
                    trees += 1
                elif (birches and h < 70.0 and nz > 0.9 and p < 0.12 and birch_groves(tn, te) > 0.72
                      and rng.random() < 0.07):
                    # groves of birch on the valley floor: depth and scale around the airfield
                    place_plant(birches, broadleaf or firs, tn, te, rng.uniform(8.0, 16.0), 0.2)
                    trees += 1
                elif shrubs and nz > 0.86 and h < tree_line + 150 and rng.random() < 0.012 + 0.4 * p * (1.0 - p):
                    place(rng.choice(shrubs), tn, te, rng.uniform(0.7, 1.4), 0.05)
                continue
            # fictional valley: noise forests; thin out towards the airfield so the flying field stays open
            p *= min(1.0, max(0.0, (math.hypot(tn, te) - world['airfield_clear']) / 250.0))
            if rng.random() < p * 0.85:
                fir_share = min(1.0, max(0.0, (h - 25.0) / 70.0)) * min(1.0, max(0.0, (0.97 - nz) / 0.08 + 0.4))
                if firs and rng.random() < fir_share:
                    m = rng.choice(firs)
                    place(m, tn, te, scale_to(m, rng.uniform(12.0, 24.0)), 0.3)
                elif broadleaf and nz > 0.86:
                    m = rng.choice(broadleaf)
                    place(m, tn, te, scale_to(m, rng.uniform(7.0, 13.0)), 0.2)
                else:
                    continue
                trees += 1
            elif shrubs and nz > 0.86 and rng.random() < 0.05 + 0.5 * max(0.0, p - 0.05) * (1.0 - p):
                # shrubs along forest edges and a few in the open meadows
                place(rng.choice(shrubs), tn, te, rng.uniform(0.7, 1.4), 0.05)
        n += step
    log('scattered {} trees and {} shrubs'.format(trees, sum(len(v) for m, v in out.items() if m in shrubs)))
    return out, set(shrubs), proxies


def build_vegetation(level_actors, terrain, world, models):
    sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    veg = None
    for a in level_actors:
        if isinstance(a, unreal.RCVegetation):
            veg = a
    if veg is None:
        veg = sub.spawn_actor_from_class(unreal.RCVegetation, unreal.Vector(0, 0, 0))
        veg.set_actor_label('Vegetation')
    veg.clear_sets()
    plants = load_megaplants() if world.get('forest_map') else {}
    wind = tree_wind() if plants else None
    sets, shrubs, proxies = scatter(terrain, world, models, plants)
    for mesh, transforms in sets.items():
        if isinstance(mesh, unreal.SkeletalMesh):
            n = veg.add_skinned_set(mesh, wind, transforms, 0.0, True)
            log('{}: {} trees'.format(mesh.get_name(), n))
            continue
        is_shrub = mesh in shrubs
        # sway within 100 m (shrubs) / 250 m (trees); beyond that it would not be visible anyway
        veg.add_set(mesh, transforms, 30000.0 if is_shrub else 0.0, not is_shrub, True, 10000.0 if is_shrub else 25000.0)
    for mesh, transforms in proxies.items():
        veg.add_collision_set(mesh, transforms)
    log('vegetation actor: {} instances, {} collision stand-ins'.format(
        veg.num_instances(), sum(len(v) for v in proxies.values())))
    return veg
