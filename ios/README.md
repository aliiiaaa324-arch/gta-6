# Leonida (iPhone)

An iPhone app (arm64, Metal) that imports the game files you already own and starts an engine meant to run the Xbox Series
build of the title: its x86-64 code goes through FEXCore, Direct3D 12 goes to Metal (or, as a fallback, to Vulkan through MoltenVK),
and the app draws on a Metal layer. Target phones: iPhone 17 Pro Max and iPhone 18 Pro Max. The MacBook route is in the [root README](../README.md).

**The game does not run yet.** On the one iPhone it was tried on (0.7.1) its code started and the screen stayed black: no game
frame has been drawn on a phone, and there is no frame-rate figure from one.
CI covers what a Mac runner and the iOS Simulator can: the app and the engine build for iOS arm64, FEXCore runs x86-64 test
code, the engine's test programs pass, and `d3d12_vulkan/tests/xs_wall_test.cpp` calls the console's D3D12 objects as guest
code over fake host objects. Not covered: `D3D12XboxCreateDevice` on a real Vulkan device (no test enters it), the first JIT setup
on a phone, and the title itself.

## Install

1. CI (`.github/workflows/ios-build.yml`) puts the unsigned IPAs in a private draft release, `unsigned-ipa-<commit>`, visible to
   people with write access. Use `GTA-VI-Port-engine-unsigned.ipa`. `GTA-VI-Port-engine-DEVELOPER-unsigned.ipa` is the same app with
   a console over every screen (each error, warning and line of output of the app, the engine and iOS; `App/UI/Console.h`), which can be
   shown, shrunk to a button or switched off, and
   internal tests behind a secret code (only its salted hash is in the repository, `App/UI/DevCode.inc`); both share one bundle
   identifier, so installing one replaces the other.
2. Sign it with your own development certificate and provisioning profile, for example with ESign. The repository holds no
   certificate. Keep the entitlements of `App/Entitlements.plist` (`get-task-allow`, `increased-memory-limit`,
   `extended-virtual-addressing`) and set the bundle identifier to the App ID of your profile. StikDebug enables JIT only for
   apps with `get-task-allow`, which development profiles grant and distribution or enterprise profiles do not.
3. JIT: both target phones have TXM, where an attached debugger alone is not enough. The engine prepares one code arena
   through StikDebug's `universal.js` script, writes code through one mapping and runs it through another
   (`isa/fexcore/jit_arena.h`, `jit_split_ios.cpp`). StikDebug must be installed and paired (from iOS 27 on it pairs the phone
   itself, before that a computer does it once), its loopback VPN on and Developer Mode enabled; the Setup page shows the next
   step and starts the request. Designed from StikDebug's public source and run in the Simulator with a stand-in; never on a phone.

## Use

The app has the page layout of [Vodka](https://github.com/skuza-oss/vodka)'s launcher, arranged for a phone.

* **Play**: one button for the next step: add your game, prepare the shaders and the JIT, start. There is one way to add a game, whatever it
  comes as: a folder, ZIP or RAR archives (an archive in an archive too), or its files, one or many at once; the app finds `shaders.rpf` and
  the `.exe` in it, up to six folders deep, and makes the shaders by itself. A folder is used in place and only read; everything else goes into
  the app's own storage, and an interrupted unpack continues when the same archive is imported again. Without the picker: what is put into
  On My iPhone, Leonida with the Files app is found and taken in when the app is opened. The Open button of iOS's file window does nothing
  in an app signed under another name than its bundle identifier; `App/UI/PickerFix.h` has three ways to ask for the files (the signed name, copies, both) and goes on to the next when one does not answer; Share, then Leonida, in the Files app needs no window (not run on a phone
  yet). Nothing is downloaded, decrypted or unlocked, and a password-protected
  archive is refused.
* **Setup**: every check with its state and the button that fixes it, and the details page with the facts measured on the phone (memory
  limit, JIT, GPU layers, signing of this install, the last engine run). The engine's memory budget comes from the measured limit
  (`host/src/governor/budget.h`). While 11 GiB of storage are free, the title's own memory and the renderer's address arena are files,
  which by Apple's kernel source that limit leaves out (`../include/gta6rt/file_memory.hpp`); a developer check measures it on the phone.
  Whether the title fits is unknown until it runs.
* **Settings**: the table in `App/Options.h`. The frame rate (steady, the default: the highest rate the title keeps up with, every frame
  shown equally long, `../d3d12_vulkan/src/steady_rate.h`; at most 30; or every frame as soon as it is ready), the game's own graphics
  settings (`../host/src/title_graphics.cpp`; the lightest is the default) and the statistics also change while a game runs, from the menu
  over it. The pacer is tested on a manual clock only, the graphics settings never with the title.
  The frame test (`App/UI/FrameTestScreen.h`) needs no game: a program of ours (`../tools/ios/test_title`, scene `load`) runs through the
  whole engine and is measured. It tells what the engine leaves room for, not the rate of the title.
* **Controls**: touch layout and game controllers (GameController framework); DualSense mapping, battery, light bar and haptics.
* **Code** (developer build): the errors with the file and line they name; an editor for the engine's GPU code, the game's shader texts and
  the scripts that translate the shaders, which checks while one types; what was changed, in green and red, each file back to its original
  with one tap; a fix in the form of `diff -u` can be pasted; the internal tests. A changed script is used at once, and what the app could
  not make before is tried again (`App/UI/CodeDesk.h`, `ShaderMaker/scripts.py`). The page can be hidden.

**Shaders**: the app lists the shaders in the game's files when the game is added, and translates them to Metal texts while it is open,
those a running game asks for before all others (`App/UI/Shaders.h`, `ShaderMaker/`). They are kept in the app's storage and used by the
Metal renderer (`host/src/ios_metal_route.h`), the one that draws the world on a Mac; it has not drawn a picture of the game on a phone yet. Before the first start it
also makes the profile that unpacks the BC7 and BC6H textures (`history.bcph`), from the game's texture pools. A folder `apple` in the game
folder, made on a computer with `tools/ios/build_shader_corpus.py` or the Mac launcher (`tools/mac/README.md`), is used instead.

## Development

No local Xcode is needed. CI builds and tests on macOS runners (pushes to `claude/**` and `main`; `[skip ci]` in the head commit
skips it). The jobs:

* `engine`: the iPhone app with the engine linked in, as two unsigned IPAs (`publish-draft` puts them in the draft release). It runs first;
  the other jobs that need a Mac wait for it.
* `libs`, `sweep`, `ipa`: the app's own libraries, a syntax sweep against the real iPhoneOS SDK, and the launcher without the engine.
* `host-tests`: tests that need no GPU (adapters, vtables, game-folder scan, archive import, shader-folder tool, Mac launcher check).
* `guest-native`: the engine self-test's x86-64 code on real x86-64 hardware, to check its expected values.
* `fexcore-arm64`: the vendored FEXCore on an arm64 Linux machine, with its code memory used up several times over.
* `shader-maker`: the shader maker as the app has it, on Linux: it has to make what the computer's tools make
  (`ShaderMaker/tests/run.sh BUILD_FOLDER` runs the same here).
* `sim-tests`: the engine's test programs inside the iOS Simulator (FEXCore runs x86-64 code there). A failing program fails the job.
* `moltenvk`: MoltenVK for iOS from the pinned official source, and a Vulkan capability probe.
* `screenshots`: real Simulator screenshots on the `ci-screenshots` branch.

On any machine with Python: `for t in tools/ios/test_*.py; do python3 -I -B "$t"; done`. A macOS runner that is not picked up within
about 15 minutes cancels its job; re-run the failed jobs.

Layout: `App/` (UIKit, Objective-C++: engine bridge, JIT setup, game-folder scan, archive import, run log), `App/UI/` (screens,
developer options in `DeveloperMode.mm` and their tests in `DevTestCases.mm`), `ShaderMaker/` (makes the game's shaders on the phone:
`maker.py` and the translator's scripts in an embedded Python that the build downloads), `third_party/` (bcdec, SPIRV-Cross, SPIRV-Tools),
`compat_gta5/` (memory-budget code from the GTA V port, MIT), `../tools/ios/` (CI scripts).

Tests use synthetic data only; game files and certificates are never committed.
