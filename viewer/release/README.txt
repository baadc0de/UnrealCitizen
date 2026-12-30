SC Viewer - any Star Citizen ship, in any hangar, in any paint
==============================================================

START:  double-click SCViewer.exe (in this folder).

  - Star Citizen must be installed. The viewer finds it in the usual place
    (C:\Program Files\Roberts Space Industries\StarCitizen\LIVE) or asks you
    for the file Data.p4k in your game folder.
  - The first start reads the game's ship and hangar lists: give it a minute
    or two. Later starts are quick.
  - F1 opens the menu: pick a hangar, a ship and a paint. SHOW SHIP keeps
    the paint list beside the ship, to change the paint's colours.

If Windows says "Windows protected your PC": More info, then Run anyway.
If Windows says VCRUNTIME140.dll is missing: run
    Engine\Extras\Redist\en-us\vc_redist.x64.exe
once, then start the viewer again.

Ships and hangars appear while their static meshes are being prepared for Nanite.
The viewer saves the results in %LOCALAPPDATA%\SCViewer\cache for later loads.
It can grow to about 40 GB. You can delete it while the viewer is closed.
Version 0.1.1 kept its cache in the "cache" folder beside SCViewer.exe: delete
that folder by hand if you update from it.

Needs: Windows 10/11 64-bit, a DirectX 12 graphics card with Shader Model 6.6
(GeForce GTX 1060 / Radeon RX 5000 / Intel Arc or newer), 16 GB RAM.
Without hardware ray tracing the viewer shows "Basic lighting" and still works.

User guide (with pictures):
    https://github.com/baadc0de/UnrealCitizen/blob/main/docs/viewer/USER_GUIDE.md
Problems and ideas:
    https://github.com/baadc0de/UnrealCitizen/issues
    (attach %LOCALAPPDATA%\SCViewer\Saved\Logs\SCViewer.log)

SC Viewer is a fan project, not made or endorsed by Cloud Imperium Games. It
only reads the game's files. Star Citizen and its ships are (c) Cloud Imperium
Rights LLC and Cloud Imperium Rights Ltd.

SC Viewer runs on an independently maintained fork of Unreal Engine. It is not an official Epic Games release.
Unreal(R) is a trademark or registered trademark of Epic Games, Inc. in the
United States of America and elsewhere.
Unreal(R) Engine, Copyright 1998 - @BUILD_YEAR@, Epic Games, Inc. All rights
reserved.

Licence. SC Viewer's own code is MIT-licensed (LICENSE.txt). The Unreal Engine
code inside SC Viewer is not under the MIT licence: you may use it only as
part of SC Viewer, and it is provided as it is, with no representation,
warranty, condition or liability of any kind from Epic Games or from SC
Viewer's authors.
