# GTA VI Port (iOS)

An iPhone app (arm64, Metal) that imports the game files you already own and starts the engine that runs the
Xbox Series build of the title: the title's x86-64 code goes through FEXCore, Direct3D 12 goes to Vulkan through
MoltenVK, and the app draws the result on a Metal layer. The two target phones are the iPhone 17 Pro Max and the
iPhone 18 Pro Max.

**State: the game does not run yet.** Nothing here has been run on a phone, no game frame has been drawn, and
there is no frame-rate figure. What exists, what is checked (by CI on a Mac runner and in the iOS Simulator, never
on a device) and what is missing is written down, item by item, in [`STATUS.md`](STATUS.md). The single largest
missing piece is the cache of translated shaders, which `tools/setup.sh` makes (about 16 hours and 36 GiB) and which
cannot be made on a phone.

## What the app does

* **Library**: imports a game folder, or a ZIP or RAR archive of one, from the Files picker, and remembers it. It
  does not download, decrypt or unlock anything; a password-protected archive is refused.
* **Controls**: touch layout and game controllers through the GameController framework, with DualSense support
  (mapping, battery, light bar, haptics).
* **Graphics**: a 30 or 60 fps limit (30 by default) and the overlay setting, which the engine reads when it starts.
  The resolution setting is stored and passed on, but the engine does not act on it yet.
* **Device**: facts measured on the phone (memory limit, JIT, GPU layers, signing of this install) and the last
  engine run.

## Two versions

CI builds two unsigned IPAs from one binary, in three variants each (the UI alone, with MoltenVK, and with the engine
linked in, MoltenVK included; the engine one is the one to use):

| File name | Version | App name |
|---|---|---|
| `GTA-VI-Port-engine-unsigned.ipa` | normal: no developer options at all | GTA VI Port |
| `GTA-VI-Port-engine-DEVELOPER-unsigned.ipa` | developer: internal tests behind a secret code | GTA VI Port Dev |

They differ in one `Info.plist` key (`VIADeveloperBuild`) and the display name. Both have the same bundle
identifier, so a provisioning profile with one explicit App ID fits both and installing one replaces the other.
The code is not in the repository (only a salted hash of it is, in `App/UI/DevCode.inc`).

## Signing and running

The IPAs are not signed and the repository holds no certificate. Sign the one you want with your own certificate and
provisioning profile (for example with ESign on the phone, which can also change the bundle identifier to the one of
your profile). The engine needs JIT: on a phone with a debugger-based JIT, attach one once (for example StikDebug);
the Device tab shows what the phone allows.

## Where things are

* `App/`: the app (UIKit, Objective-C++), its engine bridge, JIT setup, game-folder scan, archive import, run log.
* `App/UI/`: the screens, including the developer options (`DeveloperMode.mm`) and their tests (`DevTestCases.mm`).
* `third_party/` (bcdec, SPIRV-Cross) and `compat_gta5/` (memory-budget code from the GTA V port, MIT).
* `../tools/ios/`: scripts CI uses (compile sweep with the real iPhoneOS SDK, Simulator test runner, IPA packing).
* `../.github/workflows/ios-build.yml`: the pipeline. It runs on pushes to `claude/**` branches and to `main`; the
  IPAs end up in a private draft release.
