"""Skyfield RC - builds the Airfield level in the Unreal editor.

Run it from the editor: Tools > Execute Python Script... and pick this file
(or in the Output Log's Python console: import build_skyfield_level).
It is safe to run again: everything it creates is rebuilt.

What it does
  * imports the ground textures (SourceArt/Textures, Poly Haven CC0)
  * imports the menu music and UI sounds (SourceArt/Audio -> /Game/SkyfieldRC/Audio)
  * the real buildings (Tools/TerrainBuild/build_buildings.py output): shells, windows, doors,
    chimneys and their materials; Content/Python/import_buildings.py redoes only those
  * creates the materials the game code loads:
      /Game/SkyfieldRC/Materials/M_RCPaint     aircraft paint (clear coat)
      /Game/SkyfieldRC/Materials/M_RCPropDisc  propeller blur disc
      /Game/SkyfieldRC/Materials/M_RCLandscape auto ground material (slope / lake shore / distance)
      /Game/SkyfieldRC/Materials/M_RCAsphalt, M_RCWater
  * creates /Game/Maps/Airfield with a physically based sky (sky atmosphere,
    volumetric clouds, height fog), sun, sky light, post process, runway,
    lake and the player start
  * if a landscape is present: puts it at the right place and gives it the
    ground material

  * creates the valley landscape from Content/Raw/Valley_Heightmap.r16 if the
    level has none (C++ helper URCEditorTools, Unreal has no Python API for it)
"""
import json
import math
import os
import struct

import unreal

import importlib

import skyfield_audio as audio
import skyfield_vegetation as vegetation

importlib.reload(vegetation)  # pick up edits when run twice in one editor session
importlib.reload(audio)

MAT_DIR = '/Game/SkyfieldRC/Materials'
TEX_DIR = '/Game/SkyfieldRC/Textures'
MAP_PATH = '/Game/Maps/Airfield'
GENERATED_TAG = 'SkyfieldGenerated'

PROJECT_DIR = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
RAW_DIR = os.path.join(PROJECT_DIR, 'Content', 'Raw')
TEXTURE_SRC = os.path.join(PROJECT_DIR, 'SourceArt', 'Textures')

mel = unreal.MaterialEditingLibrary
eal = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()

# world layout (metres, north / east) - must match Source/SkyfieldRC/Sim/RCEnvironment.h
AIRFIELD_PILOT = (-30.0, 0.0)
RUNWAY_LENGTH, RUNWAY_WIDTH = 150.0, 12.0
MOWN_HALF_N, MOWN_HALF_E = 45.0, 125.0  # mown strip around the runway (pilot station inside), metres
with open(os.path.join(RAW_DIR, 'Valley_Heightmap.json'), 'r') as _f:
    META = json.load(_f)
# The fictional valley had a lake; real terrain from Tools/TerrainBuild has "waterLevelM": null.
HAS_LAKE = META.get('waterLevelM') is not None
LAKE_CENTER, LAKE_RADIUS = (-330.0, -700.0), 230.0
WATER_LEVEL = META['waterLevelM'] if HAS_LAKE else -1.0e6
HAS_PHOTO = 'photo' in META and os.path.exists(os.path.join(RAW_DIR, META['photo']['file']))
TERRAIN_HALF_CM = (META['size'] - 1) * 0.5 * META['spacingM'] * 100.0
# sharp photo of the square around the airfield (build_terrain.py detail, SWISSIMAGE 10 cm)
HAS_PHOTO_DETAIL = HAS_PHOTO and 'photoDetail' in META and os.path.exists(os.path.join(RAW_DIR, META['photoDetail']['file']))
DETAIL_HALF_CM = META['photoDetail']['halfM'] * 100.0 if HAS_PHOTO_DETAIL else 0.0


def log(msg):
    unreal.log('[SkyfieldRC] ' + msg)


# ------------------------------------------------------------------ terrain heights

class Heightmap:
    """Reads Content/Raw/Valley_Heightmap.r16 like the game does (for placing actors)."""

    def __init__(self):
        with open(os.path.join(RAW_DIR, 'Valley_Heightmap.json'), 'r') as f:
            self.meta = json.load(f)
        self.size = self.meta['size']
        self.spacing = self.meta['spacingM']
        self.zscale = self.meta['zScale']
        self.half = (self.size - 1) * 0.5 * self.spacing
        self.f = open(os.path.join(RAW_DIR, 'Valley_Heightmap.r16'), 'rb')

    def vertex(self, col, row):
        col = max(0, min(self.size - 1, col))
        row = max(0, min(self.size - 1, row))
        self.f.seek((row * self.size + col) * 2)
        (v,) = struct.unpack('<H', self.f.read(2))
        return (v - 32768) * self.zscale / 128.0 / 100.0

    def height(self, north, east):
        gx = (north + self.half) / self.spacing
        gy = (east + self.half) / self.spacing
        i, j = int(gx), int(gy)
        fx, fy = gx - i, gy - j
        h00, h10 = self.vertex(i, j), self.vertex(i + 1, j)
        h01, h11 = self.vertex(i, j + 1), self.vertex(i + 1, j + 1)
        if fx >= fy:
            h = h00 + (h10 - h00) * fx + (h11 - h10) * fy
        else:
            h = h00 + (h01 - h00) * fy + (h11 - h01) * fx
        return max(h, WATER_LEVEL)


# ------------------------------------------------------------------ textures

def import_texture(layer, kind):
    """kind: 'diff' (sRGB colour), 'nor' (OpenGL normal map), 'arm' (AO / roughness / metal)."""
    name = 'T_{}_{}'.format(layer.capitalize(), kind)
    path = '{}/{}'.format(TEX_DIR, name)
    src = os.path.join(TEXTURE_SRC, layer, kind + '.jpg')
    if not eal.does_asset_exist(path):
        if not os.path.exists(src):
            unreal.log_warning('[SkyfieldRC] missing texture ' + src)
            return None
        task = unreal.AssetImportTask()
        task.set_editor_property('filename', src)
        task.set_editor_property('destination_path', TEX_DIR)
        task.set_editor_property('destination_name', name)
        task.set_editor_property('automated', True)
        task.set_editor_property('replace_existing', True)
        task.set_editor_property('save', False)
        tools.import_asset_tasks([task])
    tex = unreal.load_asset(path)
    if kind == 'nor':
        tex.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_NORMALMAP)
        tex.set_editor_property('srgb', False)
        tex.set_editor_property('flip_green_channel', True)  # Poly Haven OpenGL -> Unreal DirectX
    elif kind == 'arm':
        tex.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_MASKS)
        tex.set_editor_property('srgb', False)
    eal.save_loaded_asset(tex)
    return tex


FAB_SURFACES = '/Game/Fab/Megascans/Surfaces'
# Off: the Megascans 'Rock Cliff' surface tried here is a dark slate wall (half the contrast of the
# Poly Haven rock); seen from the pilot station 300 m+ away its fine cracks average out and the scree
# slopes turn to smears. The Poly Haven rock's large light crags read better at that distance and
# match the light gneiss scree of Urseren. Set True to use a Fab rock surface for the ground.
USE_FAB_ROCK = False


def fab_rock():
    """A Megascans rock surface added from Fab (e.g. 'Rock Cliff'): {'diff', 'nor', 'arm'} textures plus
    tint and tile size, or None. Its _B / _N / _ORM maps have the same layout as the Poly Haven
    diff / nor / arm (AO, roughness, metal), with a DirectX normal map."""
    if not eal.does_directory_exist(FAB_SURFACES):
        return None
    found = {}
    for path in sorted(eal.list_assets(FAB_SURFACES, recursive=True, include_folder=False)):
        if 'rock' not in path.lower():
            continue
        name = path.rsplit('.', 1)[-1] if '.' in path.rsplit('/', 1)[-1] else path.rsplit('/', 1)[-1]
        for suffix, kind in (('_B', 'diff'), ('_N', 'nor'), ('_ORM', 'arm')):
            if name.endswith(suffix) and kind not in found:
                found[kind] = path.split('.')[0]
    if len(found) < 3:
        return None
    out = {}
    for kind, path in found.items():
        tex = unreal.load_asset(path)
        if not isinstance(tex, unreal.Texture2D):
            return None
        # the landscape samples these with plain (non-virtual) colour / normal / mask samplers
        setp(tex, 'virtual_texture_streaming', False)
        if kind == 'nor':
            tex.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_NORMALMAP)
            tex.set_editor_property('srgb', False)
        elif kind == 'arm':
            tex.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_MASKS)
            tex.set_editor_property('srgb', False)
        else:
            tex.set_editor_property('srgb', True)
        eal.save_loaded_asset(tex)
        out[kind] = tex
    log('rock: Megascans surface from Fab ({})'.format(found['diff'].rsplit('/', 1)[-1]))
    # photoscanned cliff: no colour correction, brightness normalised in the material; a scan covers a few metres
    out.update(tint=(1.0, 1.0, 1.0), tile=6.0, side_tile=8.0, normalize=True)
    return out


def import_photo():
    """Content/Raw/Valley_Photo.png (aerial photo of the terrain square) -> T_ValleyPhoto, re-imported
    every run because Tools/TerrainBuild may have changed it."""
    task = unreal.AssetImportTask()
    task.set_editor_property('filename', os.path.join(RAW_DIR, META['photo']['file']))
    task.set_editor_property('destination_path', TEX_DIR)
    task.set_editor_property('destination_name', 'T_ValleyPhoto')
    task.set_editor_property('automated', True)
    task.set_editor_property('replace_existing', True)
    task.set_editor_property('save', False)
    tools.import_asset_tasks([task])
    tex = unreal.load_asset(TEX_DIR + '/T_ValleyPhoto')
    tex.set_editor_property('srgb', True)
    tex.set_editor_property('address_x', unreal.TextureAddress.TA_CLAMP)
    tex.set_editor_property('address_y', unreal.TextureAddress.TA_CLAMP)
    tex.set_editor_property('lod_group', unreal.TextureGroup.TEXTUREGROUP_WORLD)
    setp(tex, 'max_texture_size', 4096)
    eal.save_loaded_asset(tex)
    return tex


def import_photo_detail():
    """Content/Raw/Valley_PhotoDetail.jpg (16384 x 16384, ~15 cm per pixel around the airfield) ->
    T_ValleyPhotoDetail as a streaming virtual texture: only the tiles in view are loaded. Imported
    again only when the file changed (compressing it takes a few minutes)."""
    src = os.path.join(RAW_DIR, META['photoDetail']['file'])
    stamp = '{:.0f}'.format(os.path.getmtime(src))
    path = TEX_DIR + '/T_ValleyPhotoDetail'
    if eal.does_asset_exist(path):
        tex = unreal.load_asset(path)
        if eal.get_metadata_tag(tex, 'SourceMTime') == stamp:
            return tex
    task = unreal.AssetImportTask()
    task.set_editor_property('filename', src)
    task.set_editor_property('destination_path', TEX_DIR)
    task.set_editor_property('destination_name', 'T_ValleyPhotoDetail')
    task.set_editor_property('automated', True)
    task.set_editor_property('replace_existing', True)
    task.set_editor_property('save', False)
    tools.import_asset_tasks([task])
    tex = unreal.load_asset(path)
    tex.set_editor_property('srgb', True)
    tex.set_editor_property('address_x', unreal.TextureAddress.TA_CLAMP)
    tex.set_editor_property('address_y', unreal.TextureAddress.TA_CLAMP)
    tex.set_editor_property('lod_group', unreal.TextureGroup.TEXTUREGROUP_WORLD)
    setp(tex, 'max_texture_size', 0)
    tex.set_editor_property('virtual_texture_streaming', True)
    eal.set_metadata_tag(tex, 'SourceMTime', stamp)
    eal.save_loaded_asset(tex)
    log('detail photo imported: {} px virtual texture'.format(META['photoDetail']['size']))
    return tex


# ------------------------------------------------------------------ material helpers

def new_material(name):
    path = '{}/{}'.format(MAT_DIR, name)
    if eal.does_asset_exist(path):
        mat = unreal.load_asset(path)
        mel.delete_all_material_expressions(mat)
        return mat
    return tools.create_asset(name, MAT_DIR, unreal.Material, unreal.MaterialFactoryNew())


class Graph:
    """Small helper to build material graphs left to right."""

    def __init__(self, mat):
        self.mat = mat
        self.y = 0

    def node(self, cls, x=-600, y=None, **props):
        if y is None:
            y = self.y
            self.y += 140
        e = mel.create_material_expression(self.mat, cls, x, y)
        for k, v in props.items():
            e.set_editor_property(k, v)
        return e

    def const(self, value, x=-900):
        return self.node(unreal.MaterialExpressionConstant, x, r=value)

    def scalar_param(self, name, value, x=-900):
        return self.node(unreal.MaterialExpressionScalarParameter, x, parameter_name=name, default_value=value)

    def op(self, cls, a, b, x=-500, a_out='', b_out=''):
        e = self.node(cls, x)
        mel.connect_material_expressions(a, a_out, e, 'A')
        mel.connect_material_expressions(b, b_out, e, 'B')
        return e

    def mul(self, a, b, **kw):
        return self.op(unreal.MaterialExpressionMultiply, a, b, **kw)

    def add(self, a, b, **kw):
        return self.op(unreal.MaterialExpressionAdd, a, b, **kw)

    def sub(self, a, b, **kw):
        return self.op(unreal.MaterialExpressionSubtract, a, b, **kw)

    def saturate(self, a, x=-400):
        e = self.node(unreal.MaterialExpressionSaturate, x)
        mel.connect_material_expressions(a, '', e, '')
        return e

    def lerp(self, a, b, alpha, x=-300):
        e = self.node(unreal.MaterialExpressionLinearInterpolate, x)
        mel.connect_material_expressions(a, '', e, 'A')
        mel.connect_material_expressions(b, '', e, 'B')
        mel.connect_material_expressions(alpha, '', e, 'Alpha')
        return e

    def mask(self, src, r=False, g=False, b=False, a=False, x=-800):
        e = self.node(unreal.MaterialExpressionComponentMask, x, r=r, g=g, b=b, a=a)
        mel.connect_material_expressions(src, '', e, '')
        return e

    def sample(self, tex, uv, sampler, x=-700):
        # shared wrap sampler: the landscape material samples more textures than the 16 hardware samplers
        e = self.node(unreal.MaterialExpressionTextureSample, x, texture=tex, sampler_type=sampler,
                      sampler_source=unreal.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS)
        if uv is not None:
            mel.connect_material_expressions(uv, '', e, 'UVs')
        return e

    def out(self, expr, prop, output=''):
        mel.connect_material_property(expr, output, prop)


def finish(mat):
    mel.layout_material_expressions(mat)
    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    return mat


# ------------------------------------------------------------------ materials

def build_paint():
    """Aircraft paint (clear coat). Scheme 0: plain colour (control surfaces, struts, prop, tyres).
    Scheme 1, fuselage (UV u = nose 0 -> tail 1, v = around: 0 belly, 0.25 / 0.75 sides, 0.5 top):
    trim-coloured nose cowl and tail, a cheat-line stripe down each side, a trim belly, faint panel
    lines. Scheme 2, wings and tail planes (u = span 0 left tip -> 1 right tip, v = around the
    airfoil: 0..0.5 top, 0.5..1 bottom): trim tips with an accent pinstripe, rib lines showing through
    the film covering, and a trim underside with two primary stripes - RC pilots paint undersides in
    a contrasting pattern so they can tell which way up the model is."""
    mat = new_material('M_RCPaint')
    mat.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_CLEAR_COAT)
    g = Graph(mat)
    color = g.node(unreal.MaterialExpressionVectorParameter, parameter_name='Color', default_value=unreal.LinearColor(0.8, 0.8, 0.8, 1.0))
    trim = g.node(unreal.MaterialExpressionVectorParameter, parameter_name='TrimColor', default_value=unreal.LinearColor(0.6, 0.05, 0.03, 1.0))
    accent = g.node(unreal.MaterialExpressionVectorParameter, parameter_name='AccentColor', default_value=unreal.LinearColor(0.02, 0.02, 0.03, 1.0))
    scheme = g.scalar_param('Scheme', 0.0)
    uvn = g.node(unreal.MaterialExpressionTextureCoordinate, -1600)
    u = g.mask(uvn, r=True)
    v = g.mask(uvn, g=True)

    def step(x, edge, sharp=400.0):  # 0 below edge, 1 above (anti-aliased by a steep ramp)
        return g.saturate(g.mul(g.sub(x, g.const(edge)), g.const(sharp)))

    def band(x, centre, half):  # 1 within |x - centre| < half
        d = g.node(unreal.MaterialExpressionAbs, -900)
        mel.connect_material_expressions(g.sub(x, g.const(centre)), '', d, '')
        return g.sub(g.const(1.0), step(d, half))

    def lines(x, count, width):  # thin periodic lines
        f = g.node(unreal.MaterialExpressionFrac, -900)
        mel.connect_material_expressions(g.mul(x, g.const(count)), '', f, '')
        return g.op(unreal.MaterialExpressionMax, g.sub(g.const(1.0), step(f, width, 2000.0)), step(f, 1.0 - width, 2000.0))

    # --- fuselage
    f_trim = g.op(unreal.MaterialExpressionMax, g.op(unreal.MaterialExpressionMax, g.sub(g.const(1.0), step(u, 0.11)), step(u, 0.84)),
                  g.op(unreal.MaterialExpressionMax, g.sub(g.const(1.0), step(v, 0.1)), step(v, 0.9)))
    f_stripe = g.op(unreal.MaterialExpressionMax, band(v, 0.27, 0.022), band(v, 0.73, 0.022))
    f_col = g.lerp(g.lerp(color, trim, f_trim), accent, g.mul(f_stripe, g.sub(g.const(1.0), f_trim)))
    f_col = g.mul(f_col, g.lerp(g.const(1.0), g.const(0.82), g.mul(lines(u, 9.0, 0.004), g.const(1.0))))
    # --- wings and tail planes
    tipd = g.node(unreal.MaterialExpressionAbs, -900)
    mel.connect_material_expressions(g.sub(u, g.const(0.5)), '', tipd, '')
    w_tip = step(tipd, 0.39)
    w_pin = band(tipd, 0.375, 0.008)
    bottom = step(v, 0.5, 200.0)
    w_bot_stripes = g.op(unreal.MaterialExpressionMax, band(u, 0.3, 0.045), band(u, 0.7, 0.045))
    top_col = g.lerp(g.lerp(color, trim, w_tip), accent, w_pin)
    bot_col = g.lerp(trim, color, g.op(unreal.MaterialExpressionMax, w_bot_stripes, w_tip))
    w_col = g.lerp(top_col, bot_col, bottom)
    w_col = g.mul(w_col, g.lerp(g.const(1.0), g.const(0.9), lines(u, 34.0, 0.006)))  # ribs through the covering
    is_f = band(scheme, 1.0, 0.5)
    is_w = band(scheme, 2.0, 0.5)
    out = g.lerp(g.lerp(color, f_col, is_f), w_col, is_w)
    g.out(out, unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(g.scalar_param('Roughness', 0.32), unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(g.scalar_param('Metallic', 0.0), unreal.MaterialProperty.MP_METALLIC)
    # the Clear Coat pins are not exposed to Python; unconnected they default to a full, glossy
    # coat (clear coat 1, clear coat roughness 0.1), which is what we want
    return finish(mat)


def build_glass():
    """Tinted canopy glass: see-through (the pilot shows), with sharp sky reflections."""
    mat = new_material('M_RCGlass')
    mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
    setp(mat, 'two_sided', False)
    setp(mat, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    g = Graph(mat)
    g.out(g.node(unreal.MaterialExpressionConstant3Vector, constant=unreal.LinearColor(0.01, 0.015, 0.025, 1.0)), unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(g.const(0.04), unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(g.const(1.0), unreal.MaterialProperty.MP_SPECULAR)
    # more opaque at grazing angles, like real glass (Fresnel)
    fres = g.node(unreal.MaterialExpressionFresnel, -600)
    g.out(g.lerp(g.const(0.45), g.const(0.9), fres), unreal.MaterialProperty.MP_OPACITY)
    return finish(mat)


def build_prop_disc():
    mat = new_material('M_RCPropDisc')
    mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property('two_sided', True)
    g = Graph(mat)
    g.out(g.node(unreal.MaterialExpressionConstant3Vector, constant=unreal.LinearColor(0.02, 0.02, 0.02, 1.0)),
          unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    uv = g.node(unreal.MaterialExpressionTextureCoordinate, -1100)
    centre = g.node(unreal.MaterialExpressionConstant2Vector, -1100, r=0.5, g=0.5)
    dist = g.op(unreal.MaterialExpressionDistance, uv, centre, x=-900)
    # soft outer edge, slightly denser near the hub
    edge = g.saturate(g.mul(g.sub(g.const(0.5), dist), g.const(25.0)))
    body = g.sub(g.const(0.38), g.mul(dist, g.const(0.4)))
    opacity = g.mul(g.mul(edge, body), g.scalar_param('Opacity', 1.0), x=-200)
    g.out(opacity, unreal.MaterialProperty.MP_OPACITY)
    return finish(mat)


def build_wind_mpc():
    """MPC_RCWind: the simulator's wind for the sway materials (ARCGameMode::ApplyWind updates it)."""
    path = MAT_DIR + '/MPC_RCWind'
    if eal.does_asset_exist(path):
        return unreal.load_asset(path)  # keep its parameter ids: materials reference them
    mpc = tools.create_asset('MPC_RCWind', MAT_DIR, unreal.MaterialParameterCollection,
                             unreal.MaterialParameterCollectionFactoryNew())
    scalars = []
    for name, value in (('WindSpeed', 3.0), ('Turbulence', 0.4)):
        p = unreal.CollectionScalarParameter()
        p.set_editor_property('parameter_name', name)
        p.set_editor_property('default_value', value)
        scalars.append(p)
    v = unreal.CollectionVectorParameter()
    v.set_editor_property('parameter_name', 'WindDir')
    v.set_editor_property('default_value', unreal.LinearColor(0.0, 1.0, 0.0, 0.0))  # from the west, blowing east
    mpc.set_editor_property('scalar_parameters', scalars)
    mpc.set_editor_property('vector_parameters', [v])
    eal.save_loaded_asset(mpc)
    return mpc


def sway_offset(g, mpc, flutter):
    """World position offset for wind sway, in cm. Bends downwind by
    WindSpeed * SwayAmount * (height above the mesh pivot / SwayHeight)^2, oscillating with two
    slow waves whose phase travels across the valley, stronger with turbulence. With flutter, leaves
    and blades also shiver up and down (Flutter, cm per m/s). Trees use the same bend in their leaf
    and bark materials, so leaves stay on their branches."""
    def coll(name):
        return g.node(unreal.MaterialExpressionCollectionParameter, -1900, collection=mpc, parameter_name=name)

    def sine(arg):
        e = g.node(unreal.MaterialExpressionSine, -1100, period=6.2831853)
        mel.connect_material_expressions(arg, '', e, '')
        return e

    ap = g.node(unreal.MaterialExpressionWorldPosition, -1900)
    op = g.node(unreal.MaterialExpressionObjectPositionWS, -1900)  # instance bounds centre: only for the wave phase
    # height above the mesh's own pivot (its base), in model units: ObjectPosition is the bounds
    # centre for instances, which made grass bend around its middle by a fraction of a millimetre
    lp = g.node(unreal.MaterialExpressionLocalPosition, -1900)
    setp(lp, 'included_offsets', unreal.PositionIncludedOffsets.EXCLUDE_OFFSETS)
    h = g.mul(g.mask(lp, b=True, x=-1600), g.const(0.01, x=-1700), x=-1500)  # m above pivot (model scale)
    hn = g.op(unreal.MaterialExpressionDivide, h, g.scalar_param('SwayHeight', 1.0, x=-1700), x=-1400)
    hn = g.op(unreal.MaterialExpressionMin, g.op(unreal.MaterialExpressionMax, hn, g.const(0.0), x=-1300), g.const(1.6), x=-1200)
    bend = g.mul(hn, hn, x=-1100)
    phase = g.op(unreal.MaterialExpressionDotProduct, g.mask(op, r=True, g=True, x=-1700),
                 g.node(unreal.MaterialExpressionConstant2Vector, -1700, r=0.0011, g=0.0013), x=-1500)
    # SwaySpeed: how fast this plant moves (grass flickers, trees rock slowly); gust waves sweep
    # across the valley at the same rate
    t = g.mul(g.node(unreal.MaterialExpressionTime, -1700), g.scalar_param('SwaySpeed', 1.0, x=-1800), x=-1600)
    phase = g.mul(phase, g.scalar_param('SwaySpeed', 1.0, x=-1800), x=-1400)
    wave_a = sine(g.add(g.mul(t, g.const(2.1)), phase, x=-1200))
    wave_b = sine(g.add(g.mul(t, g.const(0.7)), g.mul(phase, g.const(0.7)), x=-1200))
    waves = g.add(g.mul(wave_a, g.const(0.4)), g.mul(wave_b, g.const(0.35)), x=-1000)
    # a steady downwind lean plus gusts; turbulence makes the gusts stronger
    osc = g.add(g.const(0.45), g.mul(waves, g.add(g.const(0.8), coll('Turbulence'))), x=-900)
    # WindBias: extra wind speed (m/s) per material instance, normally 0 (diagnostics / always-moving plants)
    speed = g.add(coll('WindSpeed'), g.scalar_param('WindBias', 0.0), x=-1000)
    mag = g.mul(g.mul(g.mul(speed, g.scalar_param('SwayAmount', 1.0)), bend, x=-800), osc, x=-700)
    wdir = g.op(unreal.MaterialExpressionAppendVector, g.mask(coll('WindDir'), r=True, g=True), g.const(0.0), x=-800)
    disp = g.mul(wdir, mag, x=-600)
    if flutter:
        shiver = sine(g.add(g.mul(t, g.const(7.3)),
                            g.op(unreal.MaterialExpressionDotProduct, ap,
                                 g.node(unreal.MaterialExpressionConstant3Vector, -1700,
                                        constant=unreal.LinearColor(0.031, 0.027, 0.043, 0.0))), x=-1200))
        fz = g.mul(g.mul(g.mul(shiver, g.scalar_param('Flutter', 0.0)), coll('WindSpeed')), hn, x=-700)
        disp = g.add(disp, g.op(unreal.MaterialExpressionAppendVector,
                                g.node(unreal.MaterialExpressionConstant2Vector, -800, r=0.0, g=0.0), fz), x=-500)
    return disp


def build_foliage(defaults, mpc=None):
    """Master for leaves, needles and grass blades: masked (cut-out), two-sided, foliage shading
    (light passes through thin leaves when the sun is behind them). Its texture parameters use
    the glTF importer's names, so imported material instances can simply be re-parented to it."""
    base_t, nor_t, mr_t = defaults
    mat = new_material('M_RCFoliage')
    mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
    mat.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    mat.set_editor_property('two_sided', True)
    setp(mat, 'opacity_mask_clip_value', 0.4)
    setp(mat, 'used_with_instanced_static_meshes', True)
    setp(mat, 'used_with_nanite', True)
    g = Graph(mat)
    st = unreal.MaterialSamplerType
    base = g.node(unreal.MaterialExpressionTextureSampleParameter2D, -800, parameter_name='BaseColorTexture',
                  texture=base_t, sampler_type=st.SAMPLERTYPE_COLOR)
    nor = g.node(unreal.MaterialExpressionTextureSampleParameter2D, -800, parameter_name='NormalTexture',
                 texture=nor_t, sampler_type=st.SAMPLERTYPE_NORMAL)
    mr = g.node(unreal.MaterialExpressionTextureSampleParameter2D, -800, parameter_name='MetallicRoughnessTexture',
                texture=mr_t, sampler_type=st.SAMPLERTYPE_LINEAR_COLOR)
    tint = g.node(unreal.MaterialExpressionVectorParameter, -800, parameter_name='Tint',
                  default_value=unreal.LinearColor(1.0, 1.0, 1.0, 1.0))
    color = g.mul(g.mask(base, r=True, g=True, b=True), g.mask(tint, r=True, g=True, b=True))
    g.out(color, unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(nor, unreal.MaterialProperty.MP_NORMAL)
    g.out(g.mask(mr, g=True), unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(base, unreal.MaterialProperty.MP_OPACITY_MASK, 'A')
    g.out(g.mul(color, g.const(0.75)), unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    g.out(g.const(0.35), unreal.MaterialProperty.MP_SPECULAR)
    if mpc:
        g.out(sway_offset(g, mpc, flutter=True), unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        setp(mat, 'max_world_position_offset_displacement', 60.0)  # Nanite culling bounds margin, cm
    return finish(mat)


def build_bark(defaults, mpc=None):
    """Master for trunks and branches (opaque). Same parameter names as the glTF importer's, including
    the UV offset/scale some branch materials use (OffsetScale = offset u, offset v, scale u, scale v)."""
    base_t, nor_t, mr_t = defaults
    mat = new_material('M_RCBark')
    mat.set_editor_property('two_sided', True)
    setp(mat, 'used_with_instanced_static_meshes', True)
    setp(mat, 'used_with_nanite', True)
    g = Graph(mat)
    st = unreal.MaterialSamplerType
    os_param = g.node(unreal.MaterialExpressionVectorParameter, -1300, parameter_name='BaseColorTexture_OffsetScale',
                      default_value=unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
    scale = g.op(unreal.MaterialExpressionAppendVector, os_param, os_param, x=-1100, a_out='B', b_out='A')
    offset = g.op(unreal.MaterialExpressionAppendVector, os_param, os_param, x=-1100, a_out='R', b_out='G')
    uv = g.add(g.mul(g.node(unreal.MaterialExpressionTextureCoordinate, -1300), scale, x=-1000), offset, x=-900)

    def tex(name, t, sampler):
        e = g.node(unreal.MaterialExpressionTextureSampleParameter2D, -800, parameter_name=name, texture=t, sampler_type=sampler)
        mel.connect_material_expressions(uv, '', e, 'UVs')
        return e

    base = tex('BaseColorTexture', base_t, st.SAMPLERTYPE_COLOR)
    g.out(base, unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(tex('NormalTexture', nor_t, st.SAMPLERTYPE_NORMAL), unreal.MaterialProperty.MP_NORMAL)
    g.out(g.mask(tex('MetallicRoughnessTexture', mr_t, st.SAMPLERTYPE_LINEAR_COLOR), g=True), unreal.MaterialProperty.MP_ROUGHNESS)
    if mpc:
        g.out(sway_offset(g, mpc, flutter=False), unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        setp(mat, 'max_world_position_offset_displacement', 60.0)
    return finish(mat)


def build_landscape(t, grass_types=None, photo_tex=None, detail_tex=None):
    """Auto material: grass near the airfield, meadow further out, rock on steep slopes, sand on the lake shore.
    grass_types: {'Short': LandscapeGrassType, 'Meadow': ...} fed through a LandscapeGrassOutput.
    photo_tex: aerial photo of the whole terrain square (real valleys), see Tools/TerrainBuild.
    detail_tex: sharp photo of the square around the airfield (virtual texture), blended over photo_tex."""
    mat = new_material('M_RCLandscape')
    setp(mat, 'used_with_nanite', True)  # the landscape is rendered as a Nanite mesh (build_landscape_nanite.py)
    g = Graph(mat)
    wp = g.node(unreal.MaterialExpressionWorldPosition, -1600)
    xy = g.mask(wp, r=True, g=True, x=-1400)

    def uv(tile_m):
        return g.mul(xy, g.const(1.0 / (tile_m * 100.0)), x=-1200)

    # Each layer is sampled at its detail scale and at a ~6x larger scale, cross-faded with camera
    # distance (25 m -> 115 m). Without this the repeat of a 4-10 m texture shows as a grid across
    # the valley.
    depth = g.node(unreal.MaterialExpressionPixelDepth, -1600)
    far_a = g.saturate(g.mul(g.sub(depth, g.const(2500.0)), g.const(1.0 / 9000.0)))
    kinds = (('diff', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR),
             ('nor', unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL),
             ('arm', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS))
    layers = {}
    for name, tile in (('grass', 4.0), ('meadow', 9.0), ('rock', t['rock'].get('tile', 10.0)), ('sand', 4.0)):
        near_uv, far_uv = uv(tile), uv(tile * 6.3)
        layers[name] = tuple(
            g.lerp(g.sample(t[name][k], near_uv, st), g.sample(t[name][k], far_uv, st), far_a)
            for k, st in kinds)
    # the Poly Haven grass and meadow textures are dry, late-summer fields: pull them towards green;
    # the Poly Haven rock is red-brown and reads pink in the afternoon sun: cool it to grey granite
    for name, rgb in (('grass', (0.72, 0.95, 0.55)), ('meadow', (0.78, 0.92, 0.62)),
                      ('rock', t['rock'].get('tint', (0.86, 0.88, 0.95)))):
        tint = g.node(unreal.MaterialExpressionConstant3Vector, -500, constant=unreal.LinearColor(rgb[0], rgb[1], rgb[2], 1.0))
        layers[name] = (g.mul(layers[name][0], tint),) + layers[name][1:]
    # The photo detail below is tuned for textures averaging ~0.1 brightness (Poly Haven). Scale the
    # rock to that from its own average colour (its smallest mip), so a brighter scan (the Megascans
    # cliff) doesn't bleach the cliffs.
    rock_avg = g.node(unreal.MaterialExpressionTextureSample, -700, texture=t['rock']['diff'],
                      sampler_type=unreal.MaterialSamplerType.SAMPLERTYPE_COLOR,
                      sampler_source=unreal.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS,
                      mip_value_mode=unreal.TextureMipValueMode.TMVM_MIP_LEVEL, const_mip_value=14)
    rock_avg_lum = g.op(unreal.MaterialExpressionDotProduct, g.mask(rock_avg, r=True, g=True, b=True),
                        g.node(unreal.MaterialExpressionConstant3Vector, -900,
                               constant=unreal.LinearColor(0.3, 0.59, 0.11, 1.0)))
    rock_norm = g.op(unreal.MaterialExpressionDivide, g.const(0.1),
                     g.op(unreal.MaterialExpressionMax, rock_avg_lum, g.const(0.02)))
    if not t['rock'].get('normalize'):
        rock_norm = g.const(1.0)  # the Poly Haven rock is what the detail contrast was tuned on
    layers['rock'] = (g.mul(layers['rock'][0], rock_norm),) + layers['rock'][1:]

    # masks
    nz = g.mask(g.node(unreal.MaterialExpressionVertexNormalWS, -1600), b=True)
    rock_m = g.saturate(g.mul(g.sub(g.const(0.84), nz), g.const(9.0)))
    origin = g.node(unreal.MaterialExpressionConstant2Vector, -1400, r=0.0, g=0.0)
    far = g.op(unreal.MaterialExpressionDistance, xy, origin, x=-1000)
    meadow_m = g.saturate(g.mul(g.sub(far, g.const(28000.0)), g.const(1.0 / 25000.0)))
    if HAS_LAKE:
        lake = g.node(unreal.MaterialExpressionConstant2Vector, -1400, r=LAKE_CENTER[0] * 100.0, g=LAKE_CENTER[1] * 100.0)
        lake_d = g.op(unreal.MaterialExpressionDistance, xy, lake, x=-1000)
        sand_m = g.saturate(g.mul(g.sub(g.const((LAKE_RADIUS + 22.0) * 100.0), lake_d), g.const(1.0 / 2500.0)))
    else:
        sand_m = g.const(0.0)

    def blend(idx):
        v = g.lerp(layers['grass'][idx], layers['meadow'][idx], meadow_m)
        v = g.lerp(v, layers['rock'][idx], rock_m)
        return g.lerp(v, layers['sand'][idx], sand_m)

    color = blend(0)
    # break up tiling with a very large, faint variation
    # two unrelated large scales multiplied, so the variation itself does not visibly repeat
    macro_a = g.mask(g.sample(t['meadow']['diff'], uv(173.0), unreal.MaterialSamplerType.SAMPLERTYPE_COLOR), r=True, x=-500)
    macro_b = g.mask(g.sample(t['rock']['diff'], uv(61.0), unreal.MaterialSamplerType.SAMPLERTYPE_COLOR), g=True, x=-500)
    macro = g.saturate(g.mul(g.mul(macro_a, macro_b), g.const(4.0)))
    variation = g.lerp(g.const(0.72), g.const(1.22), macro)
    ground = g.mul(color, variation, x=-100)

    green_m = None
    if photo_tex:
        # Real valley: the 2 m aerial photo gives every slope its true colour (meadow, scree, rock,
        # forest, roads). The tiled detail textures add the fine structure the photo lacks: their
        # brightness modulates the photo everywhere, and right around the camera (< 30 m) the detail
        # colour itself takes over so the ground under the pilot is crisp.
        puv = g.mul(g.add(xy, g.const(TERRAIN_HALF_CM)), g.const(1.0 / (2.0 * TERRAIN_HALF_CM)), x=-1000)
        photo = g.mask(g.sample(photo_tex, puv, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR), r=True, g=True, b=True)
        detail_w = None
        if detail_tex:
            # ~15 cm photo of the 2.4 km around the airfield (SWISSIMAGE 10 cm), fading into the 2 m
            # photo over the last 150 m of its square so there is no seam
            duv = g.mul(g.add(xy, g.const(DETAIL_HALF_CM)), g.const(1.0 / (2.0 * DETAIL_HALF_CM)), x=-1000)
            dsample = g.node(unreal.MaterialExpressionTextureSample, -700, texture=detail_tex,
                             sampler_type=unreal.MaterialSamplerType.SAMPLERTYPE_VIRTUAL_COLOR)
            mel.connect_material_expressions(duv, '', dsample, 'UVs')
            ax_d = g.node(unreal.MaterialExpressionAbs, -900)
            mel.connect_material_expressions(g.mask(wp, r=True), '', ax_d, '')
            ay_d = g.node(unreal.MaterialExpressionAbs, -900)
            mel.connect_material_expressions(g.mask(wp, g=True), '', ay_d, '')
            edge = g.op(unreal.MaterialExpressionMax, ax_d, ay_d)
            detail_w = g.saturate(g.mul(g.sub(g.const(DETAIL_HALF_CM), edge), g.const(1.0 / 15000.0)))
            photo = g.lerp(photo, g.mask(dsample, r=True, g=True, b=True), detail_w)
        # On steep slopes the top-down photo and the XY-mapped detail both stretch into streaks:
        # take the detail from the rock texture projected from the side (triplanar, 12 m tiles).
        wn = g.node(unreal.MaterialExpressionVertexNormalWS, -1600)
        nx = g.node(unreal.MaterialExpressionAbs, -1400)
        mel.connect_material_expressions(g.mask(wn, r=True), '', nx, '')
        ny = g.node(unreal.MaterialExpressionAbs, -1400)
        mel.connect_material_expressions(g.mask(wn, g=True), '', ny, '')
        side_w = g.saturate(g.op(unreal.MaterialExpressionDivide, ny, g.add(g.add(nx, ny), g.const(0.001))))
        wz = g.mask(wp, b=True)
        side_cm = t['rock'].get('side_tile', 12.0) * 100.0
        uv_xz = g.mul(g.op(unreal.MaterialExpressionAppendVector, g.mask(wp, r=True), wz), g.const(1.0 / side_cm))
        uv_yz = g.mul(g.op(unreal.MaterialExpressionAppendVector, g.mask(wp, g=True), wz), g.const(1.0 / side_cm))
        rock_side = g.lerp(g.sample(t['rock']['diff'], uv_xz, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR),
                           g.sample(t['rock']['diff'], uv_yz, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR), side_w)
        rock_side = g.mul(g.mask(rock_side, r=True, g=True, b=True), rock_norm)
        # grass grows where the photo is green (meadows), not on scree, rock or roads
        greenness = g.sub(g.mask(photo, g=True), g.mul(g.add(g.mask(photo, r=True), g.mask(photo, b=True)), g.const(0.5)))
        green_m = g.saturate(g.mul(g.sub(greenness, g.const(0.008)), g.const(30.0)))
        # rock detail only on steep ground that the photo shows as grey/brown, not on steep meadows
        rock_photo = g.mul(rock_m, g.sub(g.const(1.0), g.mul(green_m, g.const(0.85))))
        detail_src = g.lerp(color, rock_side, rock_photo)
        lum = g.op(unreal.MaterialExpressionDotProduct, detail_src,
                   g.node(unreal.MaterialExpressionConstant3Vector, -700, constant=unreal.LinearColor(0.3, 0.59, 0.11, 1.0)))
        # brightness of the tiled detail (around 0.1) modulates the photo: strongly, so the 2 m photo
        # pixels disappear under grass clumps, stones and rock cracks
        contrast = g.node(unreal.MaterialExpressionPower, -600)
        mel.connect_material_expressions(g.mul(lum, g.const(10.0)), '', contrast, 'Base')
        mel.connect_material_expressions(g.const(1.5), '', contrast, 'Exponent')
        detail = g.op(unreal.MaterialExpressionMin, g.op(unreal.MaterialExpressionMax, contrast, g.const(0.45)), g.const(1.9))
        # near the camera the detail texture's own colour takes over: fully within 20 m, gone at 120 m
        near = g.saturate(g.sub(g.const(1.0), g.mul(g.sub(depth, g.const(2000.0)), g.const(1.0 / 10000.0))))
        near = g.mul(near, g.const(0.75))
        if detail_w is not None:
            # the sharp photo has its own fine detail: modulate it less, and let the tiled texture take
            # over only right around the camera (fully within 15 m, gone at 60 m)
            detail = g.lerp(detail, g.add(g.const(0.55), g.mul(detail, g.const(0.45))), detail_w)
            near_d = g.saturate(g.sub(g.const(1.0), g.mul(g.sub(depth, g.const(1500.0)), g.const(1.0 / 4500.0))))
            near = g.lerp(near, g.mul(near_d, g.const(0.7)), detail_w)
        ground = g.lerp(g.mul(photo, detail), ground, near)

    # Mown strip: the flying field around the runway, |X| < MOWN_HALF_N, |Y| < MOWN_HALF_E (runway runs
    # east-west along Y). Lawn green with mower stripes 5 m wide running along the runway.
    ax = g.node(unreal.MaterialExpressionAbs, -900)
    mel.connect_material_expressions(g.mask(wp, r=True), '', ax, '')
    ay = g.node(unreal.MaterialExpressionAbs, -900)
    mel.connect_material_expressions(g.mask(wp, g=True), '', ay, '')
    mown_m = g.mul(g.saturate(g.mul(g.sub(g.const(MOWN_HALF_N * 100.0), ax), g.const(1.0 / 150.0))),
                   g.saturate(g.mul(g.sub(g.const(MOWN_HALF_E * 100.0), ay), g.const(1.0 / 150.0))))
    stripe_sin = g.node(unreal.MaterialExpressionSine, -700, period=1000.0)  # period in cm
    mel.connect_material_expressions(g.mask(wp, r=True), '', stripe_sin, '')
    stripe = g.add(g.const(1.0), g.mul(g.op(unreal.MaterialExpressionMin, g.op(unreal.MaterialExpressionMax,
                                                                                  g.mul(stripe_sin, g.const(3.0)), g.const(-1.0)),
                                            g.const(1.0)), g.const(0.09)))
    lawn_green = g.node(unreal.MaterialExpressionConstant3Vector, -600, constant=unreal.LinearColor(0.06, 0.115, 0.03, 1.0))
    lawn = g.lerp(layers['grass'][0], lawn_green, g.const(0.4))
    lawn = g.mul(g.mul(lawn, stripe), g.lerp(g.const(0.9), g.const(1.08), macro))
    g.out(g.lerp(ground, lawn, mown_m), unreal.MaterialProperty.MP_BASE_COLOR)
    flat = g.node(unreal.MaterialExpressionConstant3Vector, -600, constant=unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
    g.out(g.lerp(blend(1), flat, g.mul(mown_m, g.const(0.5))), unreal.MaterialProperty.MP_NORMAL)
    arm = blend(2)  # a Lerp node: no R/G outputs, so split with masks
    g.out(g.mask(arm, r=True, x=-150), unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
    g.out(g.mask(arm, g=True, x=-150), unreal.MaterialProperty.MP_ROUGHNESS)

    if grass_types:
        # no grass on rock, sand or the runway (east-west: |X| < 8 m, |Y| < 78 m incl. a margin)
        off_x = g.saturate(g.mul(g.sub(ax, g.const(800.0)), g.const(1.0 / 60.0)))
        off_y = g.saturate(g.mul(g.sub(ay, g.const(7800.0)), g.const(1.0 / 60.0)))
        off_runway = g.op(unreal.MaterialExpressionMax, off_x, off_y)
        open_ground = g.mul(g.mul(g.sub(g.const(1.0), rock_m), g.sub(g.const(1.0), sand_m)), off_runway)
        wild = open_ground if green_m is None else g.mul(open_ground, green_m)
        rough = g.mul(wild, g.sub(g.const(1.0), mown_m))
        # outside the mown strip: tussocks, turning into taller patchy meadow from ~45 m out
        tall = g.saturate(g.mul(g.sub(far, g.const(4500.0)), g.const(1.0 / 2500.0)))
        weights = {
            'Mown': g.mul(open_ground, mown_m),
            'Short': g.mul(rough, g.sub(g.const(1.0), g.mul(tall, g.const(0.5)))),
            'Meadow': g.mul(g.mul(rough, tall), g.lerp(g.const(0.45), g.const(1.0), macro)),
        }
        out = g.node(unreal.MaterialExpressionLandscapeGrassOutput, 200, 0)
        inputs = []
        for name, gt in grass_types.items():
            gi = unreal.GrassInput()
            gi.set_editor_property('name', name)
            gi.set_editor_property('grass_type', gt)
            inputs.append(gi)
        out.set_editor_property('grass_types', inputs)
        for name in grass_types:
            if name in weights:
                mel.connect_material_expressions(weights[name], '', out, name)
    return finish(mat)


def build_asphalt(t):
    mat = new_material('M_RCAsphalt')
    g = Graph(mat)
    # the runway plane is scaled 12 m x 150 m: tile every 3 m
    uv = g.node(unreal.MaterialExpressionTextureCoordinate, -1000, u_tiling=RUNWAY_WIDTH / 3.0, v_tiling=RUNWAY_LENGTH / 3.0)
    # the texture is light concrete-grey: darken to weathered asphalt
    base = g.sample(t['asphalt']['diff'], uv, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    g.out(g.mul(base, g.const(0.5)), unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(g.sample(t['asphalt']['nor'], uv, unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL), unreal.MaterialProperty.MP_NORMAL)
    arm = g.sample(t['asphalt']['arm'], uv, unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
    g.out(arm, unreal.MaterialProperty.MP_AMBIENT_OCCLUSION, 'R')
    g.out(arm, unreal.MaterialProperty.MP_ROUGHNESS, 'G')
    return finish(mat)


def build_water():
    mat = new_material('M_RCWater')
    g = Graph(mat)
    g.out(g.node(unreal.MaterialExpressionConstant3Vector, constant=unreal.LinearColor(0.012, 0.03, 0.034, 1.0)),
          unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(g.const(0.05), unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(g.const(0.5), unreal.MaterialProperty.MP_SPECULAR)
    return finish(mat)


BLD_DIR = '/Game/SkyfieldRC/Buildings'
# styles written by Tools/TerrainBuild/build_buildings.py (vertex colour red = style * 17)
ST_WALSER, ST_MODERN, ST_CHURCH, ST_TOWER, ST_BARN, ST_STONE, ST_CONCRETE, ST_METAL, ST_CANOPY, ST_ANNEX = 1, 2, 3, 4, 5, 6, 7, 8, 9, 10
SAND_LUM, ROCK_LUM = 0.18, 0.114  # mean linear brightness of the sand / rock textures


class BG:
    """Building-material helpers on top of Graph: maths nodes, colours, hashes."""

    def __init__(self, mat):
        self.g = Graph(mat)

    def f1(self, cls, a, **props):
        e = self.g.node(cls, -500, **props)
        mel.connect_material_expressions(a, '', e, '')
        return e

    def c(self, v):
        return self.g.const(v)

    def rgb(self, r, gg, b):
        return self.g.node(unreal.MaterialExpressionConstant3Vector, -800, constant=unreal.LinearColor(r, gg, b, 1.0))

    def v2(self, a, b):
        return self.g.node(unreal.MaterialExpressionConstant2Vector, -800, r=a, g=b)

    def frac(self, a):
        return self.f1(unreal.MaterialExpressionFrac, a)

    def floor(self, a):
        return self.f1(unreal.MaterialExpressionFloor, a)

    def abs(self, a):
        return self.f1(unreal.MaterialExpressionAbs, a)

    def sin(self, a):
        return self.f1(unreal.MaterialExpressionSine, a, period=6.2831853)

    def normalize(self, a):
        return self.f1(unreal.MaterialExpressionNormalize, a)

    def append(self, a, b):
        return self.g.op(unreal.MaterialExpressionAppendVector, a, b)

    def dot(self, a, b):
        return self.g.op(unreal.MaterialExpressionDotProduct, a, b)

    def mx(self, a, b):
        return self.g.op(unreal.MaterialExpressionMax, a, b)

    def mn(self, a, b):
        return self.g.op(unreal.MaterialExpressionMin, a, b)

    def step(self, edge, x):
        """0 below edge, 1 above (edge: a number or an expression)."""
        e = self.c(edge) if isinstance(edge, (int, float)) else edge
        return self.g.saturate(self.g.mul(self.g.sub(x, e), self.c(1000.0)))

    def smooth(self, lo, hi, x):
        return self.g.saturate(self.g.mul(self.g.sub(x, self.c(lo)), self.c(1.0 / (hi - lo))))

    def eq(self, a, k):
        return self.g.sub(self.c(1.0), self.g.saturate(self.abs(self.g.sub(a, self.c(float(k))))))

    def hash(self, v2):
        """0..1 from a 2-vector."""
        d = self.dot(v2, self.v2(12.9898, 78.233))
        return self.frac(self.g.mul(self.sin(d), self.c(43758.5453)))

    def uv(self, index):
        return self.g.node(unreal.MaterialExpressionTextureCoordinate, -1600, coordinate_index=index)

    def lum(self, rgb_expr, mean):
        """Brightness of a texture relative to its mean (around 1)."""
        return self.g.mul(self.dot(rgb_expr, self.g.node(unreal.MaterialExpressionConstant3Vector, -800,
                                                             constant=unreal.LinearColor(0.3, 0.59, 0.11, 1.0))), self.c(1.0 / mean))

    def palette(self, x, edges_colors):
        """edges_colors: [(None, c0), (edge1, c1), ...]: c_i where x >= edge_i (step-wise)."""
        out = self.rgb(*edges_colors[0][1])
        for edge, col in edges_colors[1:]:
            out = self.g.lerp(out, self.rgb(*col), self.step(edge, x))
        return out

    def flat_normal(self):
        return self.rgb(0.0, 0.0, 1.0)

    def custom(self, index, default=0.0):
        return self.g.node(unreal.MaterialExpressionPerInstanceCustomData, -1600, data_index=index, const_default_value=default)


def bld_material(name, instanced=False, two_sided=True):
    mat = new_material(name)
    setp(mat, 'used_with_nanite', True)
    setp(mat, 'two_sided', two_sided)
    if instanced:
        setp(mat, 'used_with_instanced_static_meshes', True)
    return mat


def build_wall_material(textures):
    """M_RCBldWall: walls by style - plaster in alpine colours over a stone plinth, Walser houses' dark
    larch logs above a plastered ground floor, weathered barn boards, stone, concrete, sheet metal.
    UV0 = metres along / up the wall, UV1 = (height above the ground, height above the ground floor),
    vertex colour = (style / 15, building seed, second seed)."""
    mat = bld_material('M_RCBldWall', instanced=True)  # instanced too: the chimneys
    b = BG(mat)
    g = b.g
    uv0 = b.uv(0)
    uv1 = b.uv(1)
    s = g.mask(uv0, r=True)
    z = g.mask(uv0, g=True)
    hag = g.mask(uv1, r=True)
    hbase = g.mask(uv1, g=True)
    vc = g.node(unreal.MaterialExpressionVertexColor, -1600)
    style = b.floor(g.add(g.mul(g.mask(vc, r=True), b.c(15.0)), b.c(0.5)))
    seed = g.mask(vc, g=True)
    seed2 = g.mask(vc, b=True)

    sand_d, sand_n = textures['sand']['diff'], textures['sand']['nor']
    rock_d, rock_n = textures['rock']['diff'], textures['rock']['nor']
    COLOR, NORMAL = unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL

    # plaster: alpine colours, mostly whites; fine grain and large weathering blotches from the sand texture
    plaster = b.palette(seed, [(None, (0.70, 0.68, 0.62)), (0.42, (0.68, 0.62, 0.50)), (0.58, (0.66, 0.53, 0.36)),
                               (0.68, (0.58, 0.58, 0.56)), (0.80, (0.68, 0.56, 0.51)), (0.88, (0.61, 0.64, 0.66)),
                               (0.95, (0.74, 0.73, 0.69))])
    white = b.rgb(0.78, 0.77, 0.73)
    is_white = g.add(b.eq(style, ST_CHURCH), b.eq(style, ST_TOWER))
    plaster = g.lerp(plaster, white, g.saturate(is_white))
    uvp = g.mul(uv0, b.c(1.0 / 1.6))
    grain = b.lum(g.mask(g.sample(sand_d, uvp, COLOR), r=True, g=True, b=True), SAND_LUM)
    blotch = b.lum(g.mask(g.sample(sand_d, g.mul(uv0, b.c(1.0 / 11.0)), COLOR), r=True, g=True, b=True), SAND_LUM)
    streak = b.lum(g.mask(g.sample(sand_d, g.mul(uv0, b.v2(1.0 / 2.5, 1.0 / 30.0)), COLOR), r=True, g=True, b=True), SAND_LUM)
    pmod = g.mul(g.mul(g.lerp(b.c(1.0), grain, b.c(0.16)), g.lerp(b.c(1.0), blotch, b.c(0.10))), g.lerp(b.c(1.0), streak, b.c(0.08)))
    plaster = g.mul(plaster, pmod)

    # stone: plinth, walls, the rock texture greyed
    rock = g.mask(g.sample(rock_d, g.mul(uv0, b.c(1.0 / 2.4)), COLOR), r=True, g=True, b=True)
    rock_grey = g.mul(b.lum(rock, ROCK_LUM), b.rgb(0.30, 0.29, 0.27))
    stone = g.lerp(rock_grey, g.mul(rock, b.c(0.9)), b.c(0.35))

    # Walser larch logs: horizontal, 18 cm, each its own shade, rounded, dark gaps, grain streaks
    lf = b.frac(g.mul(z, b.c(1.0 / 0.18)))
    lidx = b.floor(g.mul(z, b.c(1.0 / 0.18)))
    ltint = b.hash(b.append(lidx, seed))
    logcol = g.lerp(b.rgb(0.085, 0.050, 0.030), b.rgb(0.17, 0.10, 0.058), ltint)
    lround = g.add(b.c(0.62), g.mul(b.sin(g.mul(lf, b.c(math.pi))), b.c(0.38)))  # rounded: sin(pi * f)
    lgap = g.lerp(b.c(0.35), b.c(1.0), b.smooth(0.03, 0.08, lf))
    lgrain = b.lum(g.mask(g.sample(sand_d, g.mul(uv0, b.v2(1.0 / 2.2, 1.0 / 0.05)), COLOR), r=True, g=True, b=True), SAND_LUM)
    logs = g.mul(g.mul(g.mul(logcol, lround), lgap), g.lerp(b.c(1.0), lgrain, b.c(0.3)))

    # barn / canopy boards: vertical, 19 cm, weathered grey-brown
    bf = b.frac(g.mul(s, b.c(1.0 / 0.19)))
    bidx = b.floor(g.mul(s, b.c(1.0 / 0.19)))
    btint = b.hash(b.append(bidx, g.add(seed, b.c(3.1))))
    boardcol = g.lerp(b.rgb(0.13, 0.10, 0.075), b.rgb(0.24, 0.19, 0.14), btint)
    bgap = g.lerp(b.c(0.3), b.c(1.0), b.smooth(0.02, 0.06, bf))
    bgrain = b.lum(g.mask(g.sample(sand_d, g.mul(uv0, b.v2(1.0 / 0.05, 1.0 / 2.0)), COLOR), r=True, g=True, b=True), SAND_LUM)
    boards = g.mul(g.mul(boardcol, bgap), g.lerp(b.c(1.0), bgrain, b.c(0.3)))

    # concrete with formwork lines; sheet metal with seams
    form = g.lerp(b.c(0.82), b.c(1.0), g.mul(b.smooth(0.0, 0.01, b.frac(g.mul(z, b.c(1.0 / 1.5)))),
                                             b.smooth(0.0, 0.006, b.frac(g.mul(s, b.c(1.0 / 3.0))))))
    concrete = g.mul(g.mul(b.rgb(0.43, 0.43, 0.41), g.lerp(b.c(1.0), grain, b.c(0.25))), form)
    seam = g.lerp(b.c(0.75), b.c(1.0), b.smooth(0.0, 0.012, b.frac(g.mul(s, b.c(1.0 / 1.2)))))
    metal = g.mul(b.rgb(0.55, 0.57, 0.58), seam)

    # assemble by style
    is_walser = b.eq(style, ST_WALSER)
    is_wood = g.saturate(g.add(g.add(b.eq(style, ST_BARN), b.eq(style, ST_CANOPY)), b.c(0.0)))
    is_stone = b.eq(style, ST_STONE)
    is_conc = b.eq(style, ST_CONCRETE)
    is_metal = b.eq(style, ST_METAL)
    is_modern = b.eq(style, ST_MODERN)
    base = plaster
    upper = g.mul(is_walser, b.step(g.add(b.c(2.6), g.mul(seed2, b.c(0.5))), hbase))  # Walser: logs above the ground floor
    base = g.lerp(base, logs, upper)
    base = g.lerp(base, boards, is_wood)
    base = g.lerp(base, stone, is_stone)
    base = g.lerp(base, concrete, is_conc)
    base = g.lerp(base, metal, is_metal)
    # plinth: stone (concrete on modern blocks) up to 0.5-0.85 m above the ground
    plinth_h = g.add(b.c(0.5), g.mul(seed2, b.c(0.35)))
    has_plinth = g.sub(b.c(1.0), g.saturate(g.add(g.add(is_wood, is_metal), g.add(is_stone, is_conc))))
    plinth = g.mul(has_plinth, g.sub(b.c(1.0), b.step(plinth_h, hag)))
    base = g.lerp(base, g.lerp(stone, concrete, is_modern), plinth)
    # grime near the ground
    grime = g.lerp(b.c(0.62), b.c(1.0), b.smooth(-0.1, 1.1, hag))
    base = g.mul(base, grime)
    g.out(base, unreal.MaterialProperty.MP_BASE_COLOR)

    rough = g.lerp(b.c(0.92), b.c(0.82), g.saturate(g.add(upper, is_wood)))
    rough = g.lerp(rough, b.c(0.38), is_metal)
    g.out(rough, unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(g.mul(is_metal, b.c(0.6)), unreal.MaterialProperty.MP_METALLIC)

    # normals: sand grain on plaster, rock on stone, rounded logs, board gaps
    n_sand = g.sample(sand_n, uvp, NORMAL)
    n_plaster = g.lerp(b.flat_normal(), g.mask(n_sand, r=True, g=True, b=True), b.c(0.35))
    n_rock = g.mask(g.sample(rock_n, g.mul(uv0, b.c(1.0 / 2.4)), NORMAL), r=True, g=True, b=True)
    tilt = g.mul(b.sin(g.add(g.mul(lf, b.c(math.pi)), b.c(math.pi / 2))), b.c(-0.5))  # -cos(pi * f) / 2
    n_logs = b.normalize(g.add(b.rgb(0.0, 0.0, 1.0), b.append(b.append(b.c(0.0), tilt), b.c(0.0))))
    n = g.lerp(n_plaster, n_logs, upper)
    n = g.lerp(n, n_rock, g.saturate(g.add(is_stone, g.mul(plinth, g.sub(b.c(1.0), is_modern)))))
    g.out(n, unreal.MaterialProperty.MP_NORMAL)
    return finish(mat)


def build_roof_material(photo_tex, detail_tex, textures):
    """M_RCBldRoof: the real roof colour from the aerial photo, with roofing: tile / slate courses
    (30 cm, staggered joints, each tile its own shade) or standing-seam sheet metal, gravel on flat
    roofs. UV0 = metres along the eave / down the slope."""
    mat = bld_material('M_RCBldRoof')
    b = BG(mat)
    g = b.g
    wp = g.node(unreal.MaterialExpressionWorldPosition, -1600)
    xy = g.mask(wp, r=True, g=True)
    uv0 = b.uv(0)
    u = g.mask(uv0, r=True)
    v = g.mask(uv0, g=True)
    vc = g.node(unreal.MaterialExpressionVertexColor, -1600)
    style = b.floor(g.add(g.mul(g.mask(vc, r=True), b.c(15.0)), b.c(0.5)))
    seed2 = g.mask(vc, b=True)
    nz = g.mask(g.node(unreal.MaterialExpressionVertexNormalWS, -1600), b=True)
    flat = b.smooth(0.95, 0.985, nz)
    COLOR = unreal.MaterialSamplerType.SAMPLERTYPE_COLOR

    roof = b.rgb(0.22, 0.21, 0.20)
    if photo_tex:
        puv = g.mul(g.add(xy, b.c(TERRAIN_HALF_CM)), b.c(1.0 / (2.0 * TERRAIN_HALF_CM)))
        roof = g.mask(g.sample(photo_tex, puv, COLOR), r=True, g=True, b=True)
        if detail_tex:
            duv = g.mul(g.add(xy, b.c(DETAIL_HALF_CM)), b.c(1.0 / (2.0 * DETAIL_HALF_CM)))
            ds = g.node(unreal.MaterialExpressionTextureSample, -700, texture=detail_tex,
                        sampler_type=unreal.MaterialSamplerType.SAMPLERTYPE_VIRTUAL_COLOR)
            mel.connect_material_expressions(duv, '', ds, '')
            inside = g.saturate(g.mul(g.sub(b.c(DETAIL_HALF_CM), b.mx(b.abs(g.mask(wp, r=True)), b.abs(g.mask(wp, g=True)))),
                                      b.c(1.0 / 15000.0)))
            roof = g.lerp(roof, g.mask(ds, r=True, g=True, b=True), inside)

    # tiles / slate: 30 cm courses, 28 cm wide, joints staggered every other course
    row = b.floor(g.mul(v, b.c(1.0 / 0.30)))
    cf = b.frac(g.mul(v, b.c(1.0 / 0.30)))
    stagger = g.mul(b.frac(g.mul(row, b.c(0.5))), b.c(1.0))
    tu = g.add(g.mul(u, b.c(1.0 / 0.28)), stagger)
    jf = b.frac(tu)
    tint = b.hash(b.append(b.floor(tu), row))
    course = g.add(b.c(0.80), g.mul(cf, b.c(0.24)))  # the course's top lies in the shadow of the one above
    joint = g.lerp(b.c(0.62), b.c(1.0), g.mul(b.smooth(0.0, 0.05, jf), b.smooth(0.0, 0.04, g.sub(b.c(1.0), cf))))
    tiles = g.mul(g.mul(course, joint), g.lerp(b.c(0.86), b.c(1.12), tint))
    # standing seams every 52 cm down the slope
    sf = b.frac(g.mul(u, b.c(1.0 / 0.52)))
    seams = g.lerp(b.c(1.25), g.lerp(b.c(0.78), b.c(1.0), b.smooth(0.03, 0.07, sf)), b.smooth(0.0, 0.025, sf))
    # gravel on flat roofs
    gravel = b.lum(g.mask(g.sample(textures['sand']['diff'], g.mul(xy, b.c(1.0 / 180.0)), COLOR), r=True, g=True, b=True), SAND_LUM)
    gravel = g.lerp(b.c(1.0), gravel, b.c(0.35))
    metal_roof = g.saturate(g.add(g.add(b.eq(style, ST_BARN), b.eq(style, ST_CANOPY)), b.step(0.58, seed2)))
    pattern = g.lerp(tiles, seams, metal_roof)
    pattern = g.lerp(pattern, gravel, flat)
    g.out(g.mul(roof, pattern), unreal.MaterialProperty.MP_BASE_COLOR)
    rough = g.lerp(g.lerp(b.c(0.72), b.c(0.45), metal_roof), b.c(0.88), flat)
    g.out(rough, unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(g.mul(g.mul(metal_roof, g.sub(b.c(1.0), flat)), b.c(0.35)), unreal.MaterialProperty.MP_METALLIC)
    # tiles tilt a little steeper than the roof; seams stand up
    ty = g.mul(g.sub(cf, b.c(0.5)), b.c(-0.35))
    n_tiles = b.normalize(g.add(b.rgb(0.0, 0.0, 1.0), b.append(b.append(b.c(0.0), ty), b.c(0.0))))
    n = g.lerp(n_tiles, b.flat_normal(), g.saturate(g.add(metal_roof, flat)))
    g.out(n, unreal.MaterialProperty.MP_NORMAL)
    return finish(mat)


def build_trim_material():
    """M_RCBldTrim: roof edge boards and the boards under the eaves: dark stained wood (painted white
    or grey on modern blocks, churches and annexes)."""
    mat = bld_material('M_RCBldTrim')
    b = BG(mat)
    g = b.g
    uv0 = b.uv(0)
    vc = g.node(unreal.MaterialExpressionVertexColor, -1600)
    style = b.floor(g.add(g.mul(g.mask(vc, r=True), b.c(15.0)), b.c(0.5)))
    seed = g.mask(vc, g=True)
    bf = b.frac(g.mul(g.mask(uv0, g=True), b.c(1.0 / 0.14)))
    gap = g.lerp(b.c(0.55), b.c(1.0), b.smooth(0.0, 0.08, bf))
    wood = g.mul(g.lerp(b.rgb(0.075, 0.045, 0.028), b.rgb(0.15, 0.09, 0.05), seed), gap)
    painted = g.saturate(g.add(g.add(b.eq(style, ST_MODERN), b.eq(style, ST_CHURCH)), b.eq(style, ST_ANNEX)))
    paint = g.mul(g.lerp(b.rgb(0.62, 0.62, 0.60), b.rgb(0.20, 0.21, 0.22), b.step(0.5, seed)), gap)
    g.out(g.lerp(wood, paint, painted), unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(b.c(0.75), unreal.MaterialProperty.MP_ROUGHNESS)
    return finish(mat)


def build_frame_material():
    """M_RCWinFrame: window and door frames - white paint, anthracite or wood (per-instance data 2)."""
    mat = bld_material('M_RCWinFrame', instanced=True)
    b = BG(mat)
    g = b.g
    fs = b.custom(2)
    col = b.palette(fs, [(None, (0.72, 0.72, 0.70)), (0.25, (0.035, 0.037, 0.04)), (0.75, (0.16, 0.085, 0.045))])
    g.out(col, unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(g.lerp(b.c(0.42), b.c(0.62), b.step(0.75, fs)), unreal.MaterialProperty.MP_ROUGHNESS)
    return finish(mat)


def build_glass_material():
    """M_RCWinGlass: dark panes that mirror the sky; some with curtains behind (per-instance data 1)."""
    mat = bld_material('M_RCWinGlass', instanced=True)
    b = BG(mat)
    g = b.g
    uv0 = b.uv(0)
    u = g.mask(uv0, r=True)
    v = g.mask(uv0, g=True)
    r = b.custom(1)
    room = g.lerp(b.rgb(0.022, 0.020, 0.018), b.rgb(0.008, 0.009, 0.011), v)
    fabric = b.palette(b.hash(b.append(r, b.c(1.7))), [(None, (0.42, 0.40, 0.36)), (0.5, (0.55, 0.53, 0.50)), (0.8, (0.32, 0.22, 0.16))])
    side = g.saturate(g.add(g.sub(b.c(1.0), b.step(0.2, u)), b.step(0.8, u)))
    cafe = g.sub(b.c(1.0), b.step(0.45, v))
    drape = g.add(g.mul(b.sin(g.mul(u, b.c(14.0))), b.c(0.12)), b.c(0.88))
    curtain = g.mul(side, g.sub(b.c(1.0), b.step(0.32, r)))
    curtain = g.add(curtain, g.mul(cafe, g.mul(b.step(0.32, r), g.sub(b.c(1.0), b.step(0.48, r)))))
    col = g.lerp(room, g.mul(g.mul(fabric, drape), b.c(0.55)), g.saturate(curtain))
    g.out(col, unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(g.lerp(b.c(0.03), b.c(0.5), g.saturate(curtain)), unreal.MaterialProperty.MP_ROUGHNESS)
    g.out(g.lerp(b.c(0.85), b.c(0.5), g.saturate(curtain)), unreal.MaterialProperty.MP_SPECULAR)
    return finish(mat)


def build_shutter_material():
    """M_RCWinShutter: louvred shutters in Swiss colours (per-instance data 0)."""
    mat = bld_material('M_RCWinShutter', instanced=True)
    b = BG(mat)
    g = b.g
    uv0 = b.uv(0)
    u = g.mask(uv0, r=True)
    v = g.mask(uv0, g=True)
    c0 = b.custom(0)
    col = b.palette(c0, [(None, (0.030, 0.090, 0.040)), (0.30, (0.055, 0.15, 0.065)), (0.50, (0.15, 0.022, 0.022)),
                         (0.62, (0.15, 0.080, 0.040)), (0.76, (0.085, 0.12, 0.16)), (0.88, (0.18, 0.18, 0.17))])
    lf = b.frac(g.mul(v, b.c(1.0 / 0.055)))
    border = g.saturate(g.add(g.sub(b.c(1.0), b.step(0.09, u)), b.step(0.91, u)))
    louver = g.lerp(g.add(b.c(0.62), g.mul(lf, b.c(0.45))), b.c(1.0), border)
    g.out(g.mul(col, louver), unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(b.c(0.55), unreal.MaterialProperty.MP_ROUGHNESS)
    ty = g.mul(g.mul(g.sub(lf, b.c(0.5)), b.c(0.9)), g.sub(b.c(1.0), border))
    g.out(b.normalize(g.add(b.rgb(0.0, 0.0, 1.0), b.append(b.append(b.c(0.0), ty), b.c(0.0)))), unreal.MaterialProperty.MP_NORMAL)
    return finish(mat)


def build_sill_material():
    """M_RCWinSill: sills, the door canopies, chimney caps - light grey stone / sheet metal."""
    mat = bld_material('M_RCWinSill', instanced=True)
    b = BG(mat)
    b.g.out(b.rgb(0.36, 0.36, 0.345), unreal.MaterialProperty.MP_BASE_COLOR)
    b.g.out(b.c(0.55), unreal.MaterialProperty.MP_ROUGHNESS)
    return finish(mat)


def build_door_material():
    """M_RCDoor: plank doors, natural wood or painted (per-instance data 0)."""
    mat = bld_material('M_RCDoor', instanced=True)
    b = BG(mat)
    g = b.g
    uv0 = b.uv(0)
    c0 = b.custom(0)
    col = b.palette(c0, [(None, (0.16, 0.085, 0.040)), (0.55, (0.035, 0.085, 0.045)), (0.72, (0.13, 0.025, 0.025)),
                         (0.86, (0.04, 0.042, 0.045))])
    pf = b.frac(g.mul(g.mask(uv0, r=True), b.c(1.0 / 0.12)))
    plank = g.lerp(b.c(0.55), b.c(1.0), b.smooth(0.0, 0.07, pf))
    g.out(g.mul(col, plank), unreal.MaterialProperty.MP_BASE_COLOR)
    g.out(b.c(0.6), unreal.MaterialProperty.MP_ROUGHNESS)
    return finish(mat)


def build_building_materials(photo_tex, detail_tex, textures):
    """Slot name (as written by build_buildings.py) -> material."""
    return {
        'Wall': build_wall_material(textures),
        'Roof': build_roof_material(photo_tex, detail_tex, textures),
        'Trim': build_trim_material(),
        'Frame': build_frame_material(),
        'Glass': build_glass_material(),
        'Shutter': build_shutter_material(),
        'Sill': build_sill_material(),
        'DoorLeaf': build_door_material(),
    }


def read_facades():
    """Content/Raw/Valley_Facades.bin -> {part mesh name: (transforms, custom data)}."""
    path = os.path.join(RAW_DIR, META['buildings'].get('facades', 'Valley_Facades.bin'))
    out = {}
    if not os.path.exists(path):
        return out
    data = open(path, 'rb').read()
    if data[:4] != b'RCF1':
        unreal.log_warning('[SkyfieldRC] {} is not an RCF1 file'.format(path))
        return out
    pos = 4
    (count,) = struct.unpack_from('<i', data, pos)
    pos += 4
    for _ in range(count):
        (ln,) = struct.unpack_from('<i', data, pos)
        pos += 4
        name = data[pos:pos + ln].decode('utf-8')
        pos += ln
        (n,) = struct.unpack_from('<i', data, pos)
        pos += 4
        transforms, custom = [], []
        for k in range(n):
            x, y, z, yaw, sx, sy, sz, c0, c1, c2 = struct.unpack_from('<10f', data, pos)
            pos += 40
            transforms.append(unreal.Transform(unreal.Vector(x, y, z), unreal.Rotator(roll=0.0, pitch=0.0, yaw=yaw),
                                               unreal.Vector(sx, sy, sz)))
            custom += [c0, c1, c2]
        out[name] = (transforms, custom)
    return out


def build_buildings(mats):
    """Real buildings (Tools/TerrainBuild/build_buildings.py): one Nanite mesh per 750 m chunk of the
    buildings' shells (obstacles for the aircraft: 'hit a building'), and one actor holding the
    windows, doors and chimneys as instances."""
    if 'buildings' not in META or not os.path.exists(os.path.join(RAW_DIR, META['buildings']['file'])):
        return
    names = list(mats.keys())
    mlist = [mats[k] for k in names]
    meshes = unreal.RCEditorTools.import_mesh_file(META['buildings']['file'], BLD_DIR, names, mlist)
    for m in meshes:
        eal.save_loaded_asset(m)
        a = spawn(unreal.StaticMeshActor, m.get_name().replace('SM_', ''))
        smc = a.static_mesh_component
        smc.set_static_mesh(m)
        smc.set_collision_profile_name('BlockAll')
        smc.set_collision_enabled(unreal.CollisionEnabled.QUERY_ONLY)
        a.set_editor_property('tags', [unreal.Name(GENERATED_TAG), unreal.Name('RCBuilding')])
    nparts = 0
    if META['buildings'].get('parts') and os.path.exists(os.path.join(RAW_DIR, META['buildings']['parts'])):
        parts = {m.get_name(): m for m in unreal.RCEditorTools.import_mesh_file(META['buildings']['parts'], BLD_DIR + '/Parts', names, mlist)}
        for m in parts.values():
            eal.save_loaded_asset(m)
        facades = read_facades()
        holder = spawn(unreal.RCVegetation, 'BuildingDetail')
        holder.set_editor_property('tags', [unreal.Name(GENERATED_TAG), unreal.Name('RCBuildingDetail')])
        for name, (transforms, custom) in sorted(facades.items()):
            mesh = parts.get(name)
            if not mesh:
                unreal.log_warning('[SkyfieldRC] no part mesh ' + name)
                continue
            # small parts are culled beyond 1.6 km (chimneys 2.5 km); their shadows matter close up
            cull = 250000.0 if 'Chimney' in name else 160000.0
            nparts += holder.add_set_with_data(mesh, transforms, custom, 3, cull, True)
    log('buildings: {} ({} chunk meshes, {} windows / doors / chimneys)'.format(META['buildings']['count'], len(meshes), nparts))


def rebuild_buildings_only():
    """Replaces only the buildings in the existing level (materials, meshes, details): a few minutes
    instead of the whole level. Run Content/Python/import_buildings.py."""
    les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    les.load_level(MAP_PATH)
    for a in actor_subsystem().get_all_level_actors():
        tags = a.get_editor_property('tags')
        if unreal.Name('RCBuilding') in tags or unreal.Name('RCBuildingDetail') in tags:
            actor_subsystem().destroy_actor(a)
    textures = {layer: {k: import_texture(layer, k) for k in ('diff', 'nor', 'arm')} for layer in ('sand', 'rock')}
    photo = unreal.load_asset(TEX_DIR + '/T_ValleyPhoto') if eal.does_asset_exist(TEX_DIR + '/T_ValleyPhoto') else None
    photo_detail = import_photo_detail() if HAS_PHOTO_DETAIL else None
    build_buildings(build_building_materials(photo, photo_detail, textures))
    les.save_current_level()
    log('level saved with the new buildings: ' + MAP_PATH)


# ------------------------------------------------------------------ level

def actor_subsystem():
    return unreal.get_editor_subsystem(unreal.EditorActorSubsystem)


def spawn(cls, label, location=(0, 0, 0), rotation=(0, 0, 0)):
    a = actor_subsystem().spawn_actor_from_class(
        cls, unreal.Vector(*location), unreal.Rotator(roll=rotation[0], pitch=rotation[1], yaw=rotation[2]))
    a.set_actor_label(label)
    a.set_editor_property('tags', [unreal.Name(GENERATED_TAG)])
    return a


def open_or_create_level():
    les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if eal.does_asset_exist(MAP_PATH):
        les.load_level(MAP_PATH)
        # remove what this script made last time
        for a in actor_subsystem().get_all_level_actors():
            if unreal.Name(GENERATED_TAG) in a.get_editor_property('tags'):
                actor_subsystem().destroy_actor(a)
    else:
        les.new_level(MAP_PATH)
    return les


def setp(obj, name, value):
    """set_editor_property that warns instead of stopping the script if a name changed between versions"""
    try:
        obj.set_editor_property(name, value)
    except Exception as e:  # noqa: BLE001 - engine raises plain Exception
        unreal.log_warning('[SkyfieldRC] could not set {}: {}'.format(name, e))


def build_level(mats, hm, models=None, terrain=None):
    les = open_or_create_level()

    # sun: early afternoon (46 deg) from the south-west, so the pilot (looking north over the
    # runway) sees the landscape side-lit instead of flat. Much lower and the peaks throw large,
    # nearly black shadows across the far slopes.
    sun = spawn(unreal.DirectionalLight, 'Sun', (0, 0, 2000), (0, -46, 60))
    sc = sun.get_component_by_class(unreal.DirectionalLightComponent)
    sc.set_mobility(unreal.ComponentMobility.MOVABLE)
    sc.set_editor_property('atmosphere_sun_light', True)
    sc.set_editor_property('intensity', 10.0)
    setp(sc, 'use_temperature', True)
    setp(sc, 'temperature', 5600.0)
    setp(sc, 'light_source_angle', 0.53)
    setp(sc, 'contact_shadow_length', 0.04)  # grass blades and wheels touching the ground
    # the volumetric clouds cast moving shadows across the valley
    setp(sc, 'cast_cloud_shadows', True)
    setp(sc, 'cloud_shadow_strength', 0.6)

    spawn(unreal.SkyAtmosphere, 'SkyAtmosphere')
    sky = spawn(unreal.SkyLight, 'SkyLight', (0, 0, 2000))
    skc = sky.get_component_by_class(unreal.SkyLightComponent)
    skc.set_mobility(unreal.ComponentMobility.MOVABLE)
    skc.set_editor_property('real_time_capture', True)
    setp(skc, 'intensity', 1.3)  # Lumen's far field is coarse: a little more sky fill keeps distant shade from going black
    spawn(unreal.VolumetricCloud, 'VolumetricCloud')

    # light haze only: the sky atmosphere already gives distant hills their aerial perspective
    fog = spawn(unreal.ExponentialHeightFog, 'HeightFog')
    fc = fog.get_component_by_class(unreal.ExponentialHeightFogComponent)
    fc.set_editor_property('fog_density', 0.0025)
    fc.set_editor_property('fog_height_falloff', 0.2)
    fc.set_editor_property('enable_volumetric_fog', True)

    ppv = spawn(unreal.PostProcessVolume, 'PostProcess')
    ppv.set_editor_property('unbound', True)
    s = ppv.get_editor_property('settings')
    for name, value in (
            ('motion_blur_amount', 0.0),
            ('bloom_intensity', 0.3),
            # a touch of camera-like grading: more contrast and colour than the neutral default
            ('color_contrast', unreal.Vector4(1.08, 1.08, 1.08, 1.0)),
            ('color_saturation', unreal.Vector4(1.1, 1.1, 1.1, 1.0)),
            ('vignette_intensity', 0.3),
            ('ambient_occlusion_intensity', 0.65),
            ('lumen_final_gather_quality', 1.5),
            ('auto_exposure_bias', -0.3),
            # local exposure, like a modern camera: shaded slopes and bright scree both keep detail
            ('local_exposure_highlight_contrast_scale', 0.75),
            ('local_exposure_shadow_contrast_scale', 0.8),
            ('local_exposure_detail_strength', 1.15)):
        setp(s, 'override_' + name, True)
        setp(s, name, value)
    ppv.set_editor_property('settings', s)

    # runway (east-west), a couple of centimetres above the ground
    plane = unreal.load_asset('/Engine/BasicShapes/Plane')
    z = (hm.height(0.0, 0.0) if hm else 0.0) * 100.0 + 2.0
    rw = spawn(unreal.StaticMeshActor, 'Runway', (0, 0, z))
    smc = rw.static_mesh_component
    smc.set_static_mesh(plane)
    smc.set_material(0, mats['asphalt'])
    smc.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    rw.set_actor_scale3d(unreal.Vector(RUNWAY_WIDTH, RUNWAY_LENGTH, 1.0))
    rw.set_editor_property('tags', [unreal.Name(GENERATED_TAG), unreal.Name('RCIgnore')])

    # lake surface (the terrain hides the square's corners); only the fictional valley has one
    if HAS_LAKE:
        lk = spawn(unreal.StaticMeshActor, 'Lake', (LAKE_CENTER[0] * 100.0, LAKE_CENTER[1] * 100.0, WATER_LEVEL * 100.0))
        lmc = lk.static_mesh_component
        lmc.set_static_mesh(plane)
        lmc.set_material(0, mats['water'])
        lmc.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
        lk.set_actor_scale3d(unreal.Vector(LAKE_RADIUS * 2.4, LAKE_RADIUS * 2.4, 1.0))
        lk.set_editor_property('tags', [unreal.Name(GENERATED_TAG), unreal.Name('RCIgnore')])

    # player start at the pilot station (the game places the aircraft itself)
    pn, pe = AIRFIELD_PILOT
    pz = (hm.height(pn, pe) if hm else 0.0) * 100.0 + 120.0
    ps = spawn(unreal.PlayerStart, 'PilotStation', (pn * 100.0, pe * 100.0, pz), (0, 0, 0))
    ps.set_editor_property('tags', [unreal.Name(GENERATED_TAG), unreal.Name('RCIgnore')])  # not an obstacle

    # landscape: placement check and ground material
    landscapes = [a for a in actor_subsystem().get_all_level_actors() if isinstance(a, unreal.LandscapeProxy)]
    # a landscape from an older heightmap (different height scale, e.g. the fictional valley) is replaced
    stale = [ls for ls in landscapes if abs(ls.get_actor_scale3d().z - META['zScale']) > 0.5]
    for ls in stale:
        log('replacing the landscape: heightmap changed (z scale {:.0f} -> {})'.format(ls.get_actor_scale3d().z, META['zScale']))
        actor_subsystem().destroy_actor(ls)
    landscapes = [ls for ls in landscapes if ls not in stale]
    if not landscapes:
        log('importing the valley landscape (4033 x 4033, takes a minute)')
        world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
        ls = unreal.RCEditorTools.import_valley_landscape(world, mats['landscape'])
        if ls:
            landscapes = [ls]
        else:
            unreal.log_error('[SkyfieldRC] landscape import failed - see the log above')
    for ls in landscapes:
        want = unreal.Vector(-302400.0, -302400.0, 0.0)
        loc = ls.get_actor_location()
        if (loc - want).length() > 1.0:
            log('moving landscape from {} to {}'.format(loc, want))
            ls.set_actor_location(want, False, False)
        ls.set_editor_property('landscape_material', mats['landscape'])

    if landscapes and models and terrain:
        ridge = META.get('pilotStations', {}).get('ridge', {'northM': 940.0, 'eastM': 180.0})
        world = {
            'airfield_clear': 230.0,  # open flying field around the runway (m)
            'ridge': (ridge['northM'], ridge['eastM']),
            'lake': (LAKE_CENTER[0], LAKE_CENTER[1], LAKE_RADIUS) if HAS_LAKE else None,
            'limit': 2750.0,
            'water': WATER_LEVEL,
            # real valley: trees only where the aerial photo shows forest, and below the tree line
            'forest_map': os.path.join(RAW_DIR, META['forest']['file']) if 'forest' in META else None,
            'forest_size': META.get('forest', {}).get('size', 0),
            # alpine tree line ~2050 m above sea level, relative to the airfield
            'tree_line': (2050.0 - META['source']['groundElevationM']) if 'source' in META else 1.0e6,
            'buildings': (json.load(open(os.path.join(RAW_DIR, META['buildings']['footprints'])))
                          if 'footprints' in META.get('buildings', {}) else []),
        }
        vegetation.build_vegetation(actor_subsystem().get_all_level_actors(), terrain, world, models)

    if 'building' in mats:
        build_buildings(mats['building'])

    les.save_current_level()
    log('level saved: ' + MAP_PATH)


def main():
    if os.environ.get('SKYFIELD_BUILDINGS_ONLY'):
        rebuild_buildings_only()  # Content/Python/import_buildings.py
        return
    audio.import_all(PROJECT_DIR)  # menu music and UI sounds
    textures = {}
    for layer in ('grass', 'meadow', 'rock', 'sand', 'asphalt'):
        textures[layer] = {k: import_texture(layer, k) for k in ('diff', 'nor', 'arm')}
    rock = fab_rock() if USE_FAB_ROCK else None
    if rock:
        textures['rock'] = rock
    models = vegetation.import_all(PROJECT_DIR)
    defaults = vegetation.sample_textures()
    mpc = build_wind_mpc()
    if defaults:
        vegetation.use_foliage_material(build_foliage(defaults, mpc))
        vegetation.use_bark_material(build_bark(defaults, mpc))
        vegetation.set_sway(vegetation.foliage_instances() + vegetation.bark_instances())
    grass_types = vegetation.build_grass_types(models)
    photo = import_photo() if HAS_PHOTO else None
    photo_detail = import_photo_detail() if HAS_PHOTO_DETAIL else None
    mats = {
        'paint': build_paint(),
        'glass': build_glass(),
        'disc': build_prop_disc(),
        'landscape': build_landscape(textures, grass_types, photo, photo_detail),
        'asphalt': build_asphalt(textures),
        'water': build_water(),
        'building': build_building_materials(photo, photo_detail, textures),
    }
    try:
        hm = Heightmap()
        with open(os.path.join(RAW_DIR, 'Valley_Heightmap.json'), 'r') as f:
            terrain = vegetation.Terrain(RAW_DIR, json.load(f))
    except (IOError, OSError, ValueError) as e:
        unreal.log_warning('[SkyfieldRC] heightmap not readable ({}); placing actors at height 0'.format(e))
        hm = terrain = None
    build_level(mats, hm, models, terrain)
    log('done')


main()
