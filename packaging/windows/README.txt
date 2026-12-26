Midnight Club: Los Angeles VR (Windows)
=======================================

Midnight Club: Los Angeles Complete Edition (Xbox 360), recompiled for PC VR headsets.
This release contains NO game files, code or keys. You need your own disc image, and the
game is built on your PC from it.

What you need
- Your own disc image: Midnight Club: Los Angeles Complete Edition, Xbox 360, USA/Europe
  (title 545407F8), as an .iso file.
- Windows 10 or 11 (64-bit), a graphics card with Vulkan, and a PC VR headset with an
  OpenXR runtime (SteamVR, for example).
- About 20 GB of free disk space.
- An internet connection for the first run, if Microsoft's C++ Build Tools are not installed.

Play
1. Unzip this folder somewhere with a short path, such as C:\Games\, and keep it together.
2. Start SteamVR (or your OpenXR runtime) with the headset connected.
3. Double-click "Midnight Club LA VR.exe".
   First run: it asks for your disc image, then builds the game on this PC (10 to 40 minutes).
   If Microsoft's C++ Build Tools are not installed, it installs them from Microsoft first
   (free, several GB; Windows asks for administrator rights once).
   After that, the same double-click starts the game straight away.
   The programs are not signed, so Windows may warn you the first time: More info > Run anyway.

In the game
- Use a controller. Start recentres the view as it opens the pause menu.
- Pause menu > SETTINGS > VR: recentre, the resolution of the picture in the headset, and a
  frame rate cap. Options that do nothing in VR are greyed out.
- A steering wheel works too, with force feedback. The first time, a window on the monitor asks
  to set it up: do that before you put the headset on.
- The view button changes the camera; the game remembers the one you chose. The seat can be
  moved under SETTINGS > GAMEPLAY > COCKPIT.
- Back opens the full map (the game ignores it until you are a little way into the career).
- The car's mirrors do not show the road behind you in VR.

If something is wrong
- Stutter: lower SETTINGS > VR > RESOLUTION first, then the detail distances.
- Options can be added after the program name, for example in a shortcut:
    --flat             play on the monitor
    --reset-settings   every option back to its default (the old file is kept beside it)
    --setup            run the first-run setup again; finished steps are skipped
- Logs: setup\logs for the first run, bin\logs for the game.

Files
- bin\     the game built on your PC, its settings (larecomp.toml) and its libraries
- game\    the files extracted from your disc image
- setup\   the setup script, this project's source, the SDK and the build tools
- Your saves are in Documents\larecomp. Removing this folder does not remove them.

What you build is for you, not for sharing.

Credits and licences
This is a modified version of LARecomp 1.0.4 (https://github.com/mzzvxm/LARecomp) by mzzvxm,
BadassBaboon, RenanQueiroz and contributors, under GPL-3.0-only with additional terms: see
LICENSE, LICENSE-ADDITIONAL-TERMS.md and NOTICE in setup\project, with the full source. It is not
made or supported by the LARecomp team: please do not send them problems with it.
The other parts (LAR-RXSDK, LLVM, CMake, Ninja, Python, the DirectX shader compiler, the OpenXR
loader) are under their own licences: see setup\licenses.
Midnight Club is a trademark of its owners; this project is not affiliated with or endorsed by them.
