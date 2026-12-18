# The Mac: two jobs, one launcher

`GTA-VI-Port-Mac.command` does two different things for a Mac. Pick by what you want.

| | **iphone**: the shader folder for the iPhone | **mac**: play on this Mac |
|---|---|---|
| What it makes | `apple/spirv` and `apple/dxbc`, the translated shaders the iPhone app's Vulkan path reads | the repository's own Metal route (`tools/setup.sh`, then `tools/play.sh`) |
| Why | without them the phone has nothing to draw with; the phone cannot make them | the only route that has reached gameplay, on one machine |
| Time and disk | about 3 h and 22 GiB for the base translation on the M4 Pro the authors used (README); slower Macs take longer; the extra step re-translates only the vertex shaders (not timed) | about 16 h and 36 GiB on that M4 Pro (README); 40 GiB free required |
| Mac needed | any Mac with Python 3.12+, llvm 21+, spirv-tools | Apple silicon, 24 GB or more (README: less is not expected to work), macOS 26.4 or later, Rosetta 2, Xcode with the Metal toolchain |
| What you get | the iPhone can start the engine with its shaders; **the world is still not drawn on that path** (README, `d3d12_vulkan/STATUS.md`) | about 2 frames/s in the world (1.8-3), runs end after 1-3 minutes (memory guards), visual faults; README: "far from playable" |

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
spirv-tools` for job 1; the README's list for job 2); the launcher installs nothing. On a Mac older than macOS 26.4 it refuses job 2
(the Mac binary's declared minimum; `GTA_MAC_FORCE=1` tries anyway); job 1 does not depend on the macOS version.

After job 1, copy the whole `apple` folder (it holds `spirv` and `dxbc`) into the game folder you import in the iPhone app. The
Library tab then says "Translated shaders found". The tool does the same on any computer:

```sh
python3 tools/ios/build_shader_corpus.py --check
python3 tools/ios/build_shader_corpus.py --package DIR --exe FILE --out DIR --dry-run
python3 tools/ios/build_shader_corpus.py --package DIR --exe FILE --out DIR [--work DIR] [--clean]
```

## What has and has not been tested

- `tools/ios/test_build_shader_corpus.py` (17 tests; the host-tests job runs them on a macOS runner): the vertex-shader list, the link tree (the package is
  not written; names with spaces), the command lines, the refusals, and names -> assemble -> verify on a tiny synthetic corpus with
  the repository's real `assemble_corpus.py`. The same job runs a dry run on fake folders and the launcher's `check` mode on a real
  macOS runner, and checks the launcher's syntax with the macOS `/bin/bash` (3.2).
- **Not tested:** the translation itself on real game data (`make_game.py`, `build_corpus.py`) through this wrapper; the launcher's
  long modes on a Mac; Windows. The shipped corpus the authors used was made by the same three tools (`shaders_vk/STATUS.md`); the
  wrapper adds one shortcut: only vertex shaders are re-translated, every other module is the base module with the float-controls
  preamble stripped, which `shaders_vk/STATUS.md` reports as byte-identical to a re-translation for the 18,488 modules compared.
- Both jobs are slow and large; neither is a "build" you wait a minute for.
