Glover PC Port | Windows x64
https://github.com/Bunie89/Glover-PC-Port

Here be dragons! We haven't completed a full playthrough of the PC port yet.
You may encounter broken puzzles, crashes, or bugs that block progress.

1. Extract the entire ZIP into a folder. Keep SDL3.dll beside glover.exe.
2. Put your own Glover (USA, revision 0) cartridge dump in that folder.
   Name it baserom.us.z64 (8,388,608 bytes).
   SHA-1: 270be17b3c8da9b88a7b99c2a545b0bce16837f4
3. Double-click Play.cmd. You need a graphics driver supporting OpenGL 3.3.
   For a terminal launch: glover.exe --rom baserom.us.z64 --game --window

WASD moves, X confirms, C goes back, Enter starts or pauses, F11 toggles
fullscreen. Gamepads are supported. See Options > Enhancements for settings.
Saves and config.ini live in %LOCALAPPDATA%\Glover\saves by default.

Unofficial, AI-assisted port based on 0perand9's matching decompilation:
https://github.com/0perand9/glover-decomp
See LICENSE.txt for the project license. No ROM or extracted assets included.
SDL3 is distributed under the zlib license; see SDL3-LICENSE.txt.
https://github.com/libsdl-org/SDL
