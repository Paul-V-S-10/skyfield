# Contributing to Skyfield RC

Thanks for helping! Skyfield RC is an open-source RC model aircraft simulator: the CRRCSim flight
model in Unreal Engine 5, flown over a real Swiss valley, with a transmitter, a keyboard or a phone.
Pilots, C++ and Python programmers, 3D artists and people who just want to fix a typo are all welcome.

## Ways to help

- **Fly it and report problems.** Open an issue with the *Bug report* template: what you did, what
  happened, your PC, and the transmitter or phone you used.
- **Test transmitters and phones.** Tell us which radio or phone worked (or did not), in an issue.
  The [Pilot's Handbook](Docs/UserGuide/SkyfieldRC_Pilots_Handbook.html) lists what is known.
- **Aircraft.** The models are CRRCSim XML files in `Content/CRRCSim/Models`. Better tuned models
  or new ones (with their source and licence) are very welcome.
- **Code.** C++ in `Source/SkyfieldRC` (flight model, input, cameras, UI), Python level scripts in
  `Content/Python`, data tools in `Tools`. See *Code layout* in the [README](README.md).
- **Docs and translations** of the handbook (`Docs/UserGuide`).

Issues labelled **good first issue** are small and self-contained; **help wanted** ones are bigger.

### Ideas waiting for someone

- More flying sites (the terrain tool works for any swisstopo area, and could learn other open data).
- Paved streets and roads in the village (the aerial photo shows where they are).
- More aircraft: a trainer, a 3D helicopter-style foamy, an EDF jet, a DLG glider.
- Gamepad support next to the transmitter (`Input/RCInput`).
- Phone controller: tilt steering, more telemetry, a landscape layout for tablets.
- A replay / flight recorder, and a "ghost" of your best landing.
- Linux and macOS builds (the Windows-only parts are `Input/RCJoystick` and the network adapter list
  in `Input/RCPhoneLink`).

## Making a change

1. Fork the repository and make a branch.
2. Set the project up as in *From a fresh clone* in the README.
3. Keep the style of the code around you: comments say why, not what; plain C++17 in `FlightModel`
   (no Unreal types there, so `Tools/FdmTest` keeps building on its own).
4. Test it: the game must compile without warnings; run `Tools/FdmTest` after flight model changes,
   `Tools/QRTest` after QR code changes, and fly. The `-rcuitour` and `-rcviewtour` switches take
   screenshots of every screen and of the building viewpoints without a keyboard.
5. Open a pull request that says what changed and how you tested it. Screenshots help for anything
   visible.

## Assets and licences

The project is GPL-2.0 (the flight model derives from CRRCSim). Only add assets you may share under a
compatible licence (CC0, CC-BY, GPL...) and say where they come from in a `SOURCE.txt` next to them.
Never commit Fab / Quixel Megascans content or other assets whose licence forbids redistribution, and
keep generated Unreal assets out (the level script makes them).

## Be kind

Be patient and respectful with everyone, whatever their experience. Disagree about ideas, not people.
