@echo off
rem Starts Skyfield RC as a game window (no editor). Options go after the name, for example
rem   "Play SkyfieldRC.bat" -fullscreen
rem   "Play SkyfieldRC.bat" -ResX=1600 -ResY=900
rem Unreal takes -windowed over -fullscreen and the first -ResX it finds, so the defaults below
rem come after your options and are left out for -fullscreen.
set "SKYFIELD_WINDOW=-windowed -ResX=1920 -ResY=1080"
echo.%* | find /i "-fullscreen" >nul && set "SKYFIELD_WINDOW="
start "" "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "%~dp0SkyfieldRC.uproject" /Game/Maps/Airfield -game %* %SKYFIELD_WINDOW% -nosplash
