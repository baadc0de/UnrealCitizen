SC Viewer runs on an independently maintained fork of Unreal Engine. It is not an official Epic Games release.

Download `SCViewer-<version>-win64.zip` under **Assets** and run `SCViewer.exe`. See the
[user guide](https://github.com/baadc0de/UnrealCitizen/blob/main/docs/viewer/USER_GUIDE.md) for setup.

## Changes

- The Windows viewer builds Nanite meshes for eligible ship and hangar parts in the background and caches them for later loads.
- The cache is stored in `%LOCALAPPDATA%\SCViewer\cache` (up to about 40 GB). The old one, the folder `cache` beside `SCViewer.exe`, can be deleted by hand.
