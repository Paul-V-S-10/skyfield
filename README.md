![Skyfield RC](Docs/Brand/skyfield_banner.png)

# Skyfield RC — open-source RC flight simulator (Unreal Engine 5)

**Fly radio-controlled model aircraft over a real Swiss alpine valley.** 22 aircraft with the
CRRCSim flight model, the Urseren valley near Andermatt built from swisstopo open data (terrain,
aerial photos, all 1,538 buildings), and three ways to fly: your own **RC transmitter** over USB
(RadioMaster, FlySky, any EdgeTX radio), the keyboard, or **your phone as a controller** over Wi-Fi
or USB - no app to install.

![Flying over Andermatt](Docs/UserGuide/img/flight.jpg)

| Your phone as a transmitter | Real buildings, real valley |
|---|---|
| ![Phone controller](Docs/UserGuide/img/phone_flight.jpg) | ![Andermatt from the air](Docs/Buildings/compare_village_air.jpg) |

- **Free and open source** (GPL-2.0). Contributions are welcome: see [CONTRIBUTING.md](CONTRIBUTING.md)
  and the issues labelled *good first issue*.
- **Pilot's Handbook:** [HTML](Docs/UserGuide/SkyfieldRC_Pilots_Handbook.html) ·
  [PDF](Docs/UserGuide/SkyfieldRC_Pilots_Handbook.pdf)
- Renders with Lumen global illumination, Nanite geometry, virtual shadow maps, sky atmosphere,
  volumetric clouds and TSR. The flight model is engine-independent C++ ported from CRRCSim, shared
  with the browser version of Skyfield RC.

## Status

| Part | State |
|---|---|
| CRRCSim flight model in C++ (`Source/SkyfieldRC/FlightModel`): aerodynamics, motor/prop/battery, gear, Dryden turbulence, XML model loader | **Done**: compiles warning-free with MSVC 14.44 under Unreal's settings (no exceptions, no RTTI, /W4, shadowing warnings as errors) |
| Standalone flight-model test (`Tools/FdmTest`) | **Passes**: output matches the TypeScript version for all 22 aircraft and the powered take-off |
| Procedural aircraft geometry (`Source/SkyfieldRC/Aircraft/RCAircraftGeometry.*`) | **Tested outside Unreal** (`Tools/GeomTest`): every part is a closed, outward-facing shell; models checked visually |
| Gameplay code: aircraft pawn, environment (terrain, wind, slope lift, thermals), cameras, zoom window, HUD, transmitter input, game mode | **Works** in UE 5.8.4: compiles without warnings; tested take-off, air launch, crash/reset, pilot/chase views, zoom window, HUD |
| Level script (`Content/Python/build_skyfield_level.py`): materials, sky, lighting, runway, lake, valley landscape | **Works**: builds `/Game/Maps/Airfield` headless, including the 4033 x 4033 landscape |
| 22 CRRCSim aircraft (`Content/CRRCSim/Models`), terrain heightmap (`Content/Raw`), ground textures (`SourceArt/Textures`) | Done |
| Trees, shrubs, grass (`Content/Python/skyfield_vegetation.py`, `Sim/RCVegetation.*`) | **Works**: 19,374 photoscanned Norway spruce where the aerial photo shows forest and 907 silver birch in groves on the valley floor (Quixel Megaplants from Fab, bent by GPU wind), 6,080 shrubs, runtime landscape grass (mown near the runway, meadow beyond). Trees are obstacles: tested in game, the trace hits the tree's collision stand-in. Without the Fab trees the script falls back to the Poly Haven fir (CC0) |
| Performance (RTX 4060 laptop, 1600 × 900 window) | ~57 fps from the pilot station with the zoom window, ~60 fps at the ridge, ~67 fps in the chase view (was ~66 at the pilot station before the Megaplants trees; the 15 cm photo costs nothing measurable); 65-67 fps in all seven building views of `RCViewTour` with the detailed buildings (37,000 window / door / chimney instances) |
| Sound (`Source/SkyfieldRC/Audio/RCSound.*`) | **Works**: procedural motor, propeller, air rush, wheel rumble, crash and wind, with Doppler and distance fade; checked by recording the game's output (blade tone = 2 x rpm / 60 within 1 %) |
| Crash damage (`Aircraft/RCAircraftPawn.cpp`: `BreakApart`, `UpdateDebris`) | **Works**: five damage levels by impact speed, the part that hit breaks first; all levels tested with `RCCrashTest` |
| Buildings (`Tools/TerrainBuild/build_buildings.py`, `URCEditorTools::ImportMeshFile`) | **Works**: 1,538 real buildings of Andermatt and the valley from swissBUILDINGS3D 2.0, each styled by its type and size (plaster houses, Walser log houses, barns, churches, modern blocks, garages, stone, concrete, sheet metal); 3D windows with frames, reveals, glazing bars, sills, curtains and shutters, front doors with canopies, chimneys, thick roofs with eaves, tiles or standing seams in the real roof colour from the aerial photo; obstacles for the aircraft |
| Menus and HUD (`Source/SkyfieldRC/UI`) | **Works**: title screen with menu music, aircraft selection (live model on a turntable, stats card, swipe / arrows / dots), pause menu, controls sheet, glass HUD; retro pixel lettering on frosted glass, click / swipe sounds |
| Phone controller (`Input/RCPhoneLink.*`, `Content/PhoneController`) | **Works**: the game serves a controller page to any phone browser (Android, iPhone) over Wi-Fi or USB (tethering / Personal Hotspot); two sticks (mode 1/2), trims, flap / rate / spoiler switches, reset / camera / zoom, the menus and hangar mirrored on the phone, telemetry; failsafe after 0.5 s without packets. Tested: protocol test (19 checks), browser as the phone, QR code decoded from the screen |
| People | Not started |

## Setup

Already done on this PC: Unreal Engine **5.8.4** (`C:\Program Files\Epic Games\UE_5.8`), Visual
Studio 2022 Build Tools (MSVC 14.44, Windows SDK), the compiled game module and the built level.

### From a fresh clone

The repository holds the code, the scripts, the docs, the aircraft, the processed valley data
(`Content/Raw`: heights, aerial photos, buildings) and the CC0 textures and sounds. The Unreal assets
are not in it: the level script builds them (about an hour, most of it the first vegetation import).

1. Install [Git LFS](https://git-lfs.com) before cloning (`git lfs install`): images, sounds and
   height maps are stored with it.
2. Install Unreal Engine **5.8** and Visual Studio 2022 (or its Build Tools) with *Desktop development
   with C++*. The scripts assume `C:\Program Files\Epic Games\UE_5.8`; change the path in
   `Play SkyfieldRC.bat` if yours differs.
3. Optional but recommended, the trees and plants from Poly Haven (CC0): download these models as
   **glTF** into `SourceArt/Models/<id>/<id>.gltf` (with their `.bin` and `textures` folder):
   `fir_tree_01`, `island_tree_01`, `island_tree_02`, `island_tree_03`, `tree_small_02`, `shrub_02`,
   `shrub_04`, `grass_bermuda_01`, `grass_medium_01`, `grass_medium_02`, `dandelion_01`
   (https://polyhaven.com/a/fir_tree_01 and so on). Missing ones are skipped.
4. Optional, nicer trees: the Quixel Megaplants *Norway Spruce* and *Silver Birch* from Fab (free).
   Fab's licence does not allow them in this repository; add them to your copy (see *Megaplants trees*
   below).
5. Compile, build the level, then the Nanite landscape: the commands are under *Rebuilding after a
   code change* and *Rebuilding the level* below.

Only to rebuild the valley data itself (`Tools/TerrainBuild`) do you need swisstopo's free downloads in
`SourceArt/Terrain/Urseren` (not in the repository, ~0.9 GB): swissALTI3D 2 m tiles in `dem` and
SWISSIMAGE 2 m tiles in `ortho` (196 tiles each, LV95 km 2679-2692 east, 1157-1170 north), and
SWISSIMAGE 10 cm tiles in `ortho10` (14 tiles around the airfield), from https://www.swisstopo.admin.ch
(geodata, free download by area). The 12 swissBUILDINGS3D 2.0 DXF tiles are included in
`SourceArt/Terrain/Urseren/buildings`.

**To fly:** double-click **`Play SkyfieldRC.bat`** (game window, no editor), or open
`SkyfieldRC.uproject` in Unreal Editor and press **Play**. Options go after the launcher's name, e.g.
`"Play SkyfieldRC.bat" -fullscreen` or `-ResX=1600 -ResY=900` (Alt+Enter also toggles full screen).
Your settings (aircraft, wind, volumes, phone controller, transmitter calibration) are saved in `Saved/Config/Windows*/Game.ini`
(UE5 writes only the sections listed under `[SectionsToSave]` in `Config/DefaultGame.ini`).

**User guide:** [`Docs/UserGuide/SkyfieldRC_Pilots_Handbook.html`](Docs/UserGuide/SkyfieldRC_Pilots_Handbook.html),
the pilot's handbook in the game's retro style: screens, keys, cameras, HUD, crashes, the aircraft,
and step by step how to connect and calibrate a transmitter (RadioMaster Pocket and other EdgeTX
radios over USB, FlySky FS-i6 / FS-i6X with the FS-SM100 simulator cable). A 28-page A4 PDF of it,
in the same dark theme, is beside it (`SkyfieldRC_Pilots_Handbook.pdf`); printing the HTML from Edge or
Chrome gives the same layout (turn on *Background graphics*).

### The valley: real terrain (Urseren, Switzerland)

The world is a real 6 x 6 km piece of the Urseren valley near Andermatt, from swisstopo open data
(swissALTI3D 2 m terrain model and SWISSIMAGE 2 m aerial photo, (c) swisstopo). The airfield is on
the Andermatt plain (LV95 2687424 / 1165226, 1432 m), the game square is turned so the valley runs
east-west along the runway (game north = azimuth 305 deg). The ridge pilot station is 600 m north,
219 m up the south-facing slope.

```
python Tools\TerrainBuild\build_terrain.py preview SourceArt\Terrain\Urseren preview.png
python Tools\TerrainBuild\build_terrain.py build SourceArt\Terrain\Urseren . --center 2687424 1165226 --azimuth -55 --ridge 600 120
```
writes `Content/Raw/Valley_Heightmap.*` (heights relative to the airfield, z scale chosen to fit),
`Valley_Photo.png` (4096 x 4096) and `Valley_Forest.r8` (forest map from the photo). It levels the
runway and smooths the mown strip like a graded field. Then rebuild the level and the Nanite landscape
(below): the level script replaces the landscape when the height scale changed.

Sharp ground around the airfield: SWISSIMAGE 10 cm tiles (14 x 1 km, 664 MB, 2025 flight) in
`SourceArt/Terrain/Urseren/ortho10`, then
```
python Tools\TerrainBuild\build_terrain.py detail SourceArt\Terrain\Urseren . --center 2687424 1165226 --azimuth -55
```
writes `Content/Raw/Valley_PhotoDetail.jpg`, 16384 x 16384 pixels over the 2.4 km square around the
airfield (~15 cm per pixel, 13x sharper than the 2 m photo). The level script imports it as a
streaming virtual texture (only the tiles in view are loaded) and fades it into the 2 m photo over
the last 150 m of its square.

Ground material on real terrain: the aerial photo gives every slope its real colour; tiled detail
textures modulate it (and take over within 20-120 m of the camera); steep grey ground uses
side-projected rock so cliffs don't streak. Grass grows only where the photo is green; spruce only
where the photo shows forest, below the 2050 m tree line.

### Rebuilding after a code change

```
cmd /c ""C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat" SkyfieldRCEditor Win64 Development "-Project=%CD%\SkyfieldRC.uproject" -WaitMutex"
```
(or open the project in the editor and answer **Yes** to "rebuild modules").

### Rebuilding the level

```
"C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "%CD%\SkyfieldRC.uproject" -run=pythonscript "-script=%CD%\Content\Python\build_skyfield_level.py" -unattended -nosplash
```
or in the editor **Tools → Execute Python Script…** → `Content/Python/build_skyfield_level.py`.
It imports the ground textures, creates the materials and the `Airfield` map (sky atmosphere,
volumetric clouds, height fog, sun, runway, lake, pilot station) and, if the level has no landscape
yet, creates the valley from `Content/Raw/Valley_Heightmap.r16` with the C++ helper
`URCEditorTools::ImportValleyLandscape` (4033 × 4033 vertices, 1.5 m apart, at `-302400, -302400, 0`:
the same heights the flight model uses). Safe to run again; it replaces what it made.

It also imports the menu music and UI sounds from `SourceArt/Audio` into `/Game/SkyfieldRC/Audio`
(`skyfield_audio.py`; music set to loop). To import only those, much quicker:
```
"C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "%CD%\SkyfieldRC.uproject" -run=pythonscript "-script=%CD%\Content\Python\import_audio.py" -unattended -nosplash
```
Likewise only the buildings (their materials, meshes, windows, doors and chimneys; ~4 minutes), e.g.
after running `Tools/TerrainBuild/build_buildings.py` again:
```
"C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "%CD%\SkyfieldRC.uproject" -run=pythonscript "-script=%CD%\Content\Python\import_buildings.py" -unattended -nosplash
```

The ground material blends grass, meadow further out, rock on steep slopes and sand on the lake
shore. Each layer is cross-faded to a 6× larger texture scale between 25 and 115 m from the camera,
so the texture repeat does not show as a grid across the valley.

**Vegetation** (same script, via `skyfield_vegetation.py`): imports the Poly Haven glTF models in
`SourceArt/Models` once (first run takes ~6 minutes, the fir alone has 7.8 M polygons), moves their
leaf/grass materials to `M_RCFoliage` (masked, two-sided foliage shading) and trunks to `M_RCBark`
(the importer's own parents lack the Nanite and instancing usage flags), creates the grass types
`LGT_ShortGrass` and `LGT_Meadow` fed by the ground material, and scatters trees and shrubs into the
`Vegetation` actor (fixed seed: same forest every run). The airfield (230 m around the runway), the
ridge pilot station, the lake and rock faces stay clear.

**Megaplants trees (Fab):** if `/Game/Megaplant_Library/Tree_Norway_Spruce` and `Tree_Silver_Birch`
are in the project (added in the editor: toolbar **+** button → **Fab** → search → **Add to Project**),
the script uses them instead of the Poly Haven fir. Each has four pre-built skeletal-mesh variants
(spruce 7.7-28.8 m, birch 7.9-15.6 m); the script picks the variant nearest the wanted height and
scales it 0.72-1.3×. They are drawn as instanced skinned meshes (`ARCVegetation::AddSkinnedSet`) and
bent on the GPU by the DynamicWind plugin through `DW_TreeWind`; `ARCGameMode::ApplyWind` feeds it the
sim wind (speed × 4.5 on its 0-100 scale, plus turbulence). Skinned meshes have no collision, so each
tree also gets an invisible fir (spruce) or broadleaf tree (birch) of the same height
(`AddCollisionSet`). Their collision is a trunk capsule plus a stack of crown spheres written by
`URCEditorTools::SetTreeCollision`: the editor-scripting collision functions do nothing in a
commandlet, which is why the old trees had no collision at all.

**Then build the Nanite landscape** (separate run, it needs most of 16 GB RAM):
```
"C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "%CD%\SkyfieldRC.uproject" -run=pythonscript "-script=%CD%\Content\Python\build_landscape_nanite.py" -unattended -nosplash
```
It renders the landscape as a Nanite mesh built from landscape LOD 1 (3 m vertex spacing; full
resolution runs out of memory with 16 GB). This halves GPU time. The flight model still uses the
full 1.5 m heightmap.

## Flying

**Start:** the game opens on the title screen (menu music; ↑ ↓ and Enter, or the mouse). **START
FLIGHT** leads to the hangar, where you pick the aircraft: it stands on the runway on a slow
turntable next to a card with its description, span, wing area, weight, wing loading and power.
Browse with ← → (or A / D), the round arrow buttons, the mouse wheel, by dragging across the picture
or by clicking a dot of the carousel; ↑ ↓ change the setup when the model has several. **FLY**
(Enter) starts at the launch point. The flying site step shows the Urseren valley as chosen - it
becomes a real choice once there is more than one site. In flight **Esc** opens the pause menu
(resume, restart, change aircraft, controls, music / sound volume, main menu, quit). Start the game
with `-rcfly` to skip the menus. The console command `RCUITour` (or the `-rcuitour` switch) walks
through every screen by itself and saves screenshots to `Saved/Screenshots` (`UITour_*`) and the
title music to `Saved/BouncedWavFiles` - a UI test that needs no keyboard.

* **Transmitter:** plug it in over USB in joystick mode (EdgeTX/OpenTX: *USB Joystick (HID)*). It is
  read through the Windows joystick API, so no plugin setup is needed. Press **F6**, then move each
  stick as the screen asks (aileron, elevator, rudder, throttle). Then press **F5**, move every stick to
  its limits, centre the sticks and press **Enter**. **F7** assigns a flap or spoiler channel.
  Windows' joystick interface passes six of an EdgeTX radio's eight USB axes: in EdgeTX's Classic
  layout CH1-CH4, CH6 and CH8 arrive, CH5 and CH7 do not, so put flaps or a spoiler on CH6 or CH8.
  FlySky FS-i6 / FS-i6X connect through FlySky's FS-SM100 cable in the trainer port. Details: the user guide.
* **Phone as controller:** PHONE CONTROLLER in the title / pause menu (or **F8** in flight) shows a QR
  code and address for each network the phone can use, e.g. `http://192.168.1.20:8650`. Open it in the
  phone's browser: Wi-Fi (same network), or a USB cable with Android USB tethering / iPhone Personal
  Hotspot (the cable becomes a network, ~1 ms). The page (`Content/PhoneController/index.html`) has two
  transmitter sticks, trims, flap / rate / spoiler switches, reset, camera and zoom buttons, the game's
  menus and the hangar, and telemetry; *Add to Home Screen* keeps it as an app. The game runs a small
  HTTP + WebSocket server on port 8650 (next free up to 8659; `PhonePort` in Game.ini), only for that
  folder's files: sticks arrive as 16-byte binary frames at ~60 Hz, the game sends its screen state
  and telemetry as JSON (protocol: `Input/RCPhoneLink.h`). The newest phone takes over; 0.5 s without
  packets is a failsafe (throttle closed, controls centred). After the sheet is opened once the server
  starts with the game (`bPhoneController`); `-rcphone` starts it for one run. Hotel / public Wi-Fi often
  isolates devices: use the cable or the phone's hotspot.
* **Keyboard:** arrows = elevator/aileron, A/D = rudder, W/S = throttle, Q/E = flaps, B = spoiler.
* **R / Space** reset · **C** or **1–5** cameras (pilot, chase, FPV, orbit, fly-by) · **V** zoom window
  (auto / always / off) · **Z** auto zoom · mouse wheel zoom · drag to orbit
* **N / Shift+N** aircraft · **K** configuration · **T** launch (auto, hand, runway, air) ·
  **L** airfield / ridge · **G** gear · **P** pause the simulation · **M** sound 100 % / 50 % / off ·
  **H** hide HUD · **Esc** menu · **F1** controls sheet · **F8** phone controller
* **Wind:** `[` `]` direction · `-` `=` speed · **U** turbulence · **Y** thermals.
  **L** to the ridge sets 7 m/s from the south for slope soaring.

**Crashes** are judged where they happen. The flight model's motion from the start of the frame
(before the ground spring reacts) gives the velocity of the exact point that touched - the CG's
motion plus the roll / pitch / yaw rotation - against the terrain's slope there (or the obstacle's
surface). What breaks things is the speed *into* the surface; sliding along it counts 15 %.

* **Scrape** (under 2.5 m/s into the ground): a wingtip or the tail brushing the runway is no crash -
  you fly on.
* **Prop strike**: the nose touching with the motor running breaks the propeller.
* **The part that hit breaks first**: a wingtip strike costs that wing, a tail strike the tail, a
  hard landing the wheel that hit, a nose / belly hit the propeller. The rest of the plane carries
  on - on the ground it skids and yaws towards a lost wing (a ground loop), in the air it rolls
  towards it. A wingtip clipping a tree costs just that wing too.
* **The airframe breaks** only when the blow reaching it is hard: a blow far out on a wing is
  cushioned by the wing (70 % at the tip), the landing gear and the tail cushion theirs too. Above 7 m/s
  it **breaks apart** (wings, tail, prop, wheels), above 13 m/s it is **wrecked** (the wings snap at
  mid-span), above 20 m/s **destroyed** (fragments).
* **No explosion**: every piece keeps the velocity its point had; where it is driven into the ground it
  bounces back weakly and loses some sliding speed; then it slides to a stop with Coulomb friction,
  tumbles, and topples onto its flattest side. A loose wheel rolls away, a broken prop keeps turning.

The HUD says what happened, e.g. "The left wingtip hit the ground at 58 km/h - lost the left wing"
(that one: 2.0 m/s into the runway while rolling at 16 m/s on the take-off run). Console:
`RCCrashTest <km/h> <nose|left|right|tail|wheel>` crashes on purpose (a 60 deg dive) to check each case.

**Aircraft looks:** the models are still generated from each CRRCSim file's real dimensions, now with
rounded wing, tail and fin tips, real propeller blades (tapered, twisted to about half the diameter
in pitch, thin cambered airfoil) on an ogive spinner, balloon tyres with hubs, a scale pilot (helmet
and shoulders) under a tinted glass canopy (`M_RCGlass`, see-through with Fresnel reflections), and
RC trim schemes in `M_RCPaint` (clear coat): fuselage with coloured nose cowl and tail, a cheat-line
down each side, trim belly and panel lines; wings and tail planes with trim tips and a pinstripe,
rib lines through the film covering, and a contrasting underside with two stripes for orientation.
Eight colour palettes, chosen per model.

**Buildings:** swissBUILDINGS3D 2.0 tiles (12 DXF tiles, 2 MB) in `SourceArt/Terrain/Urseren/buildings`;
`python Tools/TerrainBuild/build_buildings.py SourceArt/Terrain/Urseren .` converts them to the game
frame (`Content/Raw/Valley_Buildings.bin`, 750 m chunks, plus footprints that keep trees out). Each
building is set onto the game's terrain (the dataset sits ~3 m below swissALTI3D here) with its wall
bottoms reaching into the ground, and every face is turned outward. Each building also gets a style from
its swisstopo type and its shape: plastered houses, Walser houses (dark larch logs over a plastered
ground floor, for some of the smaller pitched-roof houses), modern flat-roofed blocks, garages and
annexes, churches and chapels, towers, barns and open sheds, stone walls, concrete, tanks. Roofs get
a thickness: a board along the free edges and an underside, so the overhangs read as eaves.
The tool then places the facade parts (`Building_Parts.bin`, modelled in the script;
`Valley_Facades.bin`, where they go): windows per storey and bay wherever they fit inside the real
wall outline, at least 0.5 m above the local ground and not facing into a neighbour - deep frames with
reveals, glazing bars, stone sills and open louvred shutters on the old houses, plain or wide panes
on modern blocks, tall arched windows on churches - a front door with a small canopy on the longest
wall, and chimneys near the ridge (37,000 parts in all). The level script imports the shells as
Nanite meshes with collision ("hit a building"; `URCEditorTools::ImportMeshFile`) and the parts as
instances without collision in the `BuildingDetail` actor (`ARCVegetation::AddSetWithData`; three
custom floats per instance pick shutter / door colour, curtains and frame colour). The materials are
procedural (`/Game/SkyfieldRC/Buildings`): `M_RCBldWall` (plaster in alpine colours with grain and
weathering from the sand texture, a stone plinth, larch logs, barn boards, concrete formwork, sheet
metal, grime near the ground), `M_RCBldRoof` (the real roof colour from the aerial photo with tile
courses, standing seams or gravel), `M_RCBldTrim`, and window glass that mirrors the sky, some with
curtains. `Content/Raw/Valley_BuildingViews.json` holds seven viewpoints (village, from the air,
from the pilot station, a Walser house, a plastered house, the church, a modern block); the console
command `RCViewTour` or the `-rcviewtour` switch photographs them without the UI into
`Saved/Screenshots` (`View_*`), logs the frame rate at each and quits. Before / after pictures of
the building detail: `Docs/Buildings`. (c) swisstopo.

**Frame rate and look:** dynamic resolution renders at 60-100 % of the window's pixels as needed for
~60 fps, TSR upscales and the picture is lightly sharpened (`[SystemSettings]` in `DefaultEngine.ini`).
Clouds cast moving shadows; local exposure keeps detail in shade and on bright scree. The key help
hides itself after 12 s (F1 shows it). FPS counter: press `` ` `` in the game, type `stat fps`, Enter.

**Sound:** synthesised live from the flight model - no recordings (`Audio/RCSound.cpp`):
* *propeller*: the blade-passing tone (2 blades x revolutions per second) with harmonics, blade noise
  pulsing at the blade rate, loudness from the tip speed (prop diameter x rpm);
* *motor*: the whine of a 14-pole brushless outrunner (7 x revolutions per second), louder under load;
* *air rush*: a band of noise rising in pitch and level with airspeed - all you hear of a glider;
* *wheels* rumbling on the grass, a *crash* (thump, crunch, crackle), and *wind* in your ears
  (2D, with gusts, from the wind speed and turbulence settings).
The aircraft sound is 3D: it fades by 3.9 dB per doubling of distance (a little gentler than the real
6 dB, so a model 300 m out stays audible over the wind), gets duller far away, and its pitch rises
as it approaches and drops after it passes (Doppler, from the plane's and the camera's velocities).
Console (`` ` ``): `rc.SoundDebug 1` logs what the sound is fed; `RCRecordAudio 10 name` records the
game's output to `Saved/BouncedWavFiles/RCAudio_name.wav`. Unreal mutes the game while its window
is not focused.

**Window and display scaling:** the game draws at the screen's real pixels
(`bAllowHighDPIInGameMode=True`; the engine default lets Windows stretch it by the display scale,
125 % on many laptops, which blurs it and makes a 1600-pixel window wider than a 1920 screen). If the
window asked for is larger than the screen, `ARCPlayerController::FitWindowToScreen` shrinks it to
fit; the HUD follows the Windows scale. Settings are saved when the game is closed normally.

**Distant aircraft:** TSR anti-aliasing (with 200 % history resolution) keeps a far-away model stable
instead of shimmering. The **zoom window** (top right) is a telephoto camera at the pilot's position
that frames the wing span across half its width. In *auto* mode it appears in the pilot and fly-by
views once the model is more than 55 m away.

## Code layout

```
Source/SkyfieldRC/
  FlightModel/   CRRCSim FDM (plain C++17, no Unreal types) + HeightField terrain lookup
  Sim/           RCEnvironment: terrain height, boundary-layer wind, slope lift, thermals
  Aircraft/      RCAircraftPawn: FDM at 360 Hz sub-steps, NED -> Unreal transform, launch/reset,
                 crashes (gear overload, trees/obstacles by line trace, leaving the valley)
                 RCAircraftGeometry: procedural aircraft from the model's span/chord/area/gear/prop
  View/          RCCameraRig: pilot (auto zoom), chase, FPV, orbit, fly-by + zoom-window capture
  Input/         RCJoystick (Windows joystick API), RCInput (calibration, detection, rates, expo),
                 RCPhoneLink (phone controller: web + WebSocket server, network addresses)
  Game/          RCGameMode (settings, environment), RCPlayerController (keys, screens, menu
                 music and click sounds, window fit)
  Audio/         RCSound: procedural engine / air / crash / wind sound (USynthComponent)
  UI/            RCUIStyle: neon palette, fonts, built-in 5x7 pixel font, paint helpers
                 SRCWidgets: custom-painted canvas, frosted-glass panel (background blur)
                 SRCScreens / SRCMenus / SRCHud: title, hangar, pause, controls / phone sheets, flight HUD
                 RCQRCode: QR code encoder (plain C++, tested by Tools/QRTest)
  Sim/           ... + RCVegetation: trees, shrubs and the buildings' windows / doors / chimneys as
                 hierarchical instanced Nanite meshes
  Editor/        RCEditorTools: landscape import, building mesh import (RCB2) and Nanite build used
                 by the level scripts (editor only)
Content/Python/  build_skyfield_level.py, skyfield_vegetation.py, skyfield_audio.py,
                 build_landscape_nanite.py, import_audio.py, import_buildings.py
Content/PhoneController  the phone controller page (index.html), manifest, icons, service worker
SourceArt/Audio  menu music (CC0, see Music/CREDITS.txt) and the UI click sounds
SourceArt/Models Poly Haven glTF trees, shrubs, grass (CC0)
Tools/FdmTest    flight model test        Tools/GeomTest   aircraft geometry test (writes .obj)
Tools/QRTest     QR encoder test: Reed-Solomon vector, then qr_check.py decodes every code
```

Units: the FDM works in feet (NED: x north, y east, z down). Unreal uses centimetres with X north,
Y east, Z up, so `UE = (n, e, -d) * 30.48`. Aircraft body axes (x forward, y right, z down) map to
Unreal component space by mirroring z.

## Tests without Unreal

From a *Developer Command Prompt for VS 2022*:

```
cd Tools\FdmTest
cl /std:c++20 /O2 /W4 /GR- /D_HAS_EXCEPTIONS=0 /we4456 /we4457 /we4458 /we4459 /wd4100 /I..\..\Source\SkyfieldRC\FlightModel FdmTest.cpp ..\..\Source\SkyfieldRC\FlightModel\*.cpp
FdmTest.exe ..\..\Content\CRRCSim\Models
```
Flies all 22 aircraft hands-off from 80 m and runs a full-throttle take-off (flags mimic Unreal's).

```
cd Tools\GeomTest
cl /std:c++20 /O2 /EHsc /Imock /I..\..\Source\SkyfieldRC /I..\..\Source\SkyfieldRC\FlightModel GeomTest.cpp ..\..\Source\SkyfieldRC\Aircraft\RCAircraftGeometry.cpp ..\..\Source\SkyfieldRC\FlightModel\*.cpp
GeomTest.exe ..\..\Content\CRRCSim\Models <out-folder>
```
Builds eight aircraft, checks that every part is a closed outward-facing shell and writes `.obj` files.

## Notes

* **Ray tracing is off** (`Config/DefaultEngine.ini`): lighting is software Lumen. Hardware ray
  tracing needs the GPU skin cache and roughly doubles shader count; the comment there lists the
  three settings to turn it on.
* **F1 / F5** are this game's help and calibration keys. Development builds normally bind them to
  wireframe and shader-complexity view modes; `Config/DefaultInput.ini` removes those two bindings
  (F2 unlit, F3 lit, F4 detail lighting still work).
* Checked in Unreal: aircraft winding (`GRCFlipWinding = false`) and zoom-window colour
  (`RTF_RGBA8_SRGB`) are correct.
* **Shadow refresh:** the sun's virtual shadow map is cached because nothing in the valley moves.
  Pages cached while the Nanite landscape is still streaming in hold its coarse version and show as
  big dark blobs on the far slopes, so `ARCGameMode` redraws the shadow map 2, 5, 10 and 20 s after
  start (and after **L** changes location).
* **Wind sway:** grass, shrubs and trees bend with the simulator's wind (direction, speed,
  turbulence) through `MPC_RCWind`, which `ARCGameMode::ApplyWind` updates. The bend is measured from
  each mesh's pivot (Local Position node; Object Position is the bounds centre for instances). Per-plant
  strength and rhythm: `SWAY` in `skyfield_vegetation.py`. Sway stops beyond 250 m (trees) / cull
  distance (grass), and cached shadows stay still.
* **Mown strip:** 90 x 250 m of lawn with 5 m mower stripes around the runway (landscape material),
  with short turf tufts; outside it tussocks and meadow.
* **Fab / Megascans:** the Procedural Vegetation Editor and Dynamic Wind plugins and Nanite Foliage
  (`r.Nanite.Foliage`) are enabled for the Quixel Megaplants trees. A Megascans rock surface
  (`/Game/Fab/Megascans/Surfaces/*Rock*`) can replace the ground's rock texture
  (`USE_FAB_ROCK` in `build_skyfield_level.py`); it is off because the 'Rock Cliff' scan tried is a
  dark, low-contrast slate that smears the light scree slopes at 300 m+.
* **Free camera for checking the scenery:** console (`` ` ``) → `EnableCheats`, `ToggleDebugCamera`,
  `BugItGo X Y Z Pitch Yaw Roll` sets its direction, `fov 9` zooms; BackSpace hides its text.
* **Grass** is generated on the GPU around the camera at runtime
  (`grass.GrassMap.UseRuntimeGeneration=1`); `grass.DensityScale 0.5` in the console halves it if
  the frame rate drops.
* Look: sun at 46° from the south-west, mild contrast/saturation grade, light haze. The Poly Haven
  ground textures are tinted greener and the rock cooler in `build_landscape`.

## License

GPL-2.0. The flight model and aircraft files derive from CRRCSim. Ground textures and the tree,
shrub and grass models: Poly Haven (polyhaven.com), CC0. Spruce and birch: Quixel Megaplants via Fab
(free, under Fab's licence for use in Unreal Engine projects; not redistributed in source form).
Terrain and aerial photo: (c) swisstopo (swissALTI3D, SWISSIMAGE; free geodata, attribution required).
The logo (`Docs/Brand`, drawn by `make_brand.py`) was made for this project.
Menu music: "8Bit Title Screen" and "Dreaming of Victory" by Joth (opengameart.org), CC0 - credit
appreciated, not required. The click, swipe and start sounds are synthesised for this game.
