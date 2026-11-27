"""Skyfield RC - turns the valley landscape into a Nanite mesh (run after build_skyfield_level.py).

Separate from the level script because the Nanite build needs most of the PC's memory: run it in
an editor that has loaded nothing else. It uses landscape LOD 1 (3 m vertex spacing): a full
resolution build of the 4033 x 4033 landscape runs out of memory with 16 GB RAM.
Without this step the landscape still renders, just slower (classic landscape LODs).
"""
import unreal

MAP_PATH = '/Game/Maps/Airfield'

les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
les.load_level(MAP_PATH)
world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
unreal.log('[SkyfieldRC] building the Nanite landscape (a few minutes)')
n = unreal.RCEditorTools.enable_landscape_nanite(world, 1)
les.save_current_level()
unreal.log('[SkyfieldRC] Nanite landscape built for {} landscape proxies; level saved'.format(n))
