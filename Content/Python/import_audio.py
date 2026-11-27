"""Skyfield RC - imports only the menu music and UI sounds (quicker than the full level build).

UnrealEditor-Cmd.exe SkyfieldRC.uproject -run=pythonscript -script=<project>/Content/Python/import_audio.py -unattended
"""
import importlib

import skyfield_audio

importlib.reload(skyfield_audio)
skyfield_audio.import_all()
