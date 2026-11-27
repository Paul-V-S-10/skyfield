"""Skyfield RC - rebuilds only the buildings in /Game/Maps/Airfield (materials, shells, windows,
doors, chimneys) after Tools/TerrainBuild/build_buildings.py - minutes instead of the whole level.

UnrealEditor-Cmd.exe SkyfieldRC.uproject -run=pythonscript -script=<project>/Content/Python/import_buildings.py -unattended

(Unreal reads escapes such as \\r, \\n and \\t in a -script= path written with backslashes, which is why
this file is not called rebuild_....py.)
"""
import importlib
import os
import sys

os.environ['SKYFIELD_BUILDINGS_ONLY'] = '1'
try:
    if 'build_skyfield_level' in sys.modules:
        importlib.reload(sys.modules['build_skyfield_level'])
    else:
        import build_skyfield_level  # noqa: F401 - runs the buildings-only build
finally:
    os.environ.pop('SKYFIELD_BUILDINGS_ONLY', None)
