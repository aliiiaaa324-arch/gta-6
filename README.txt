Screenshots of the GTA VI Port app running in the iOS Simulator (iPhone Pro Max) on a CI Mac, taken for commit 9f5bad115d89c724dc12bf31541c7b4497ab996f. Nothing here ran on a phone.
This is the app without the engine, so its pages say that it cannot start a game. The files in the pictures are not game data but ours: a small program, 3000 copies of its seven shaders, textures of random blocks, and zeros.
01 to 18 and 32 to 35: the normal build. 11 to 13 show a SIMULATED DualSense in a fixed pose; 09 shows the virtual gamepad the Simulator always has.
20 to 31: the developer build, with its console, Code page and internal tests. The errors in them are real ones: a folder without the game files, a file that is no archive, what iOS logged about the app, and lines the internal tests print on purpose.
36 to 42: the coding menu of the developer build. A script of the shader translator was changed on purpose so that it refuses ten of sixty shaders; the problem opens the script at its line, and a pasted fix takes the change out again.
32 to 35: an interrupted unpack (staged), the same ZIP imported again, a new ZIP imported, and the app started again after that.
