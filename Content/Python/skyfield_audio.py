"""Skyfield RC - imports the menu music and the UI click sounds (SourceArt/Audio) as
SoundWave assets in /Game/SkyfieldRC/Audio; the player controller loads them by name.

Music: two CC0 tracks by Joth (opengameart.org), see SourceArt/Audio/Music/CREDITS.txt.
UI sounds: synthesized for the game (SourceArt/Audio/UI).

Run on its own (import_audio.py) or as part of build_skyfield_level.py. A sound is
imported again only when its file changed.
"""
import os

import unreal

AUDIO_DIR = '/Game/SkyfieldRC/Audio'

# asset name, file under SourceArt/Audio, looping
SOUNDS = [
    ('MUS_Title', 'Music/8Bit_Title_Screen_Joth_CC0_loop.wav', True),
    ('MUS_Hangar', 'Music/Dreaming_of_Victory_Joth_CC0_loop.wav', True),
    ('UI_Hover', 'UI/ui_hover.wav', False),
    ('UI_Click', 'UI/ui_click.wav', False),
    ('UI_Swipe', 'UI/ui_swipe.wav', False),
    ('UI_Back', 'UI/ui_back.wav', False),
    ('UI_Start', 'UI/ui_start.wav', False),
]


def log(msg):
    unreal.log('[SkyfieldRC] ' + msg)


def import_all(project_dir=None):
    if project_dir is None:
        project_dir = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    eal = unreal.EditorAssetLibrary
    count = 0
    for name, rel, loop in SOUNDS:
        src = os.path.join(project_dir, 'SourceArt', 'Audio', *rel.split('/'))
        if not os.path.isfile(src):
            unreal.log_warning('[SkyfieldRC] sound file missing: ' + src)
            continue
        path = AUDIO_DIR + '/' + name
        stamp = '{:.0f}'.format(os.path.getmtime(src))
        if eal.does_asset_exist(path):
            snd = unreal.load_asset(path)
            if snd and eal.get_metadata_tag(snd, 'SourceMTime') == stamp and bool(snd.get_editor_property('looping')) == loop:
                continue
        task = unreal.AssetImportTask()
        task.set_editor_property('filename', src)
        task.set_editor_property('destination_path', AUDIO_DIR)
        task.set_editor_property('destination_name', name)
        task.set_editor_property('automated', True)
        task.set_editor_property('replace_existing', True)
        task.set_editor_property('save', False)
        tools.import_asset_tasks([task])
        snd = unreal.load_asset(path)
        if snd is None:
            unreal.log_warning('[SkyfieldRC] could not import ' + src)
            continue
        snd.set_editor_property('looping', loop)
        eal.set_metadata_tag(snd, 'SourceMTime', stamp)
        eal.save_loaded_asset(snd)
        count += 1
        log('sound imported: {} <- {}{}'.format(path, rel, ' (loop)' if loop else ''))
    log('sounds: {} imported, {} up to date'.format(count, len(SOUNDS) - count))
