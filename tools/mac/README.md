# The Mac: two jobs, one launcher

`GTA-VI-Port-Mac.command` does two different things for a Mac. Pick by what you want.

| | **iphone**: the shader folder for the iPhone | **mac**: play on this Mac |
|---|---|---|
| What it makes | the folder `apple`: `spirv` and `dxbc` (both renderers), `metal` (shader texts for the Metal renderer), `bcpack` (the profile the game's BC7 and BC6H textures need) | the repository's own Metal route (`tools/setup.sh`, then `tools/play.sh`) |
| Why | the phone then starts with every shader ready; it makes its own otherwise, but not the texture profile yet | the only route that has reached gameplay, on one machine |
| Time and disk | about 3 h and 22 GiB for the base translation on an M4 Pro, plus the vertex shaders again and the Metal texts (not timed) | about 16 h and 36 GiB on an M4 Pro; 40 GiB free required |
| Mac needed | any Mac with Python 3.12+, llvm 21+, spirv-tools, spirv-cross | the root README's requirements (Apple silicon, 24 GB, macOS 26.4, Rosetta 2, Xcode) |
| What you get | the phone's engine has its shaders; neither renderer has drawn a game frame on a phone | the Mac route in the root README: about 2 frames/s in the world, far from playable |

Both need **your own copy** of the game's Xbox Series package (the folder that directly holds `shaders.rpf`, version 1.0.2.1) and its
executable, on the Mac. They are only read; nothing is copied or uploaded.

## Use

```sh
tools/mac/GTA-VI-Port-Mac.command            # a menu (dialogs, in Arabic and English)
tools/mac/GTA-VI-Port-Mac.command check     # what this Mac has and lacks; changes nothing
tools/mac/GTA-VI-Port-Mac.command iphone    # job 1
tools/mac/GTA-VI-Port-Mac.command mac       # job 2, then it starts the game
tools/mac/GTA-VI-Port-Mac.command play      # job 2 again, after it finished once
```

In Finder, double-click the file; the first time right-click it and choose Open (it is not signed). If that fails: in Terminal,
`bash ` followed by the file dragged into the window. Missing tools are listed with their command (`brew install python llvm
spirv-tools spirv-cross` for job 1; the README's list for job 2); the launcher installs nothing. On a Mac older than macOS 26.4 it refuses job 2
(the Mac binary's declared minimum; `GTA_MAC_FORCE=1` tries anyway); job 1 does not depend on the macOS version.

After job 1, copy the whole `apple` folder into the game folder you add in the iPhone app; its Setup page then says what it
found of it. The tool does the same on any computer:

```sh
python3 tools/ios/build_shader_corpus.py --check
python3 tools/ios/build_shader_corpus.py --package DIR --exe FILE --out DIR --dry-run
python3 tools/ios/build_shader_corpus.py --package DIR --exe FILE --out DIR [--work DIR] [--clean]
```

`tools/ios/test_build_shader_corpus.py` covers the wrapper on synthetic data. The translation itself (`make_game.py`, `build_corpus.py`) has not been run
through it on real game data, and the launcher's long modes have not been run on a Mac. Only the vertex shaders are re-translated: every other module is the base module with
the float-controls preamble stripped, which `shaders_vk/STATUS.md` reports as byte-identical to a re-translation for the 18,488 modules compared.
