# GTA VI Port (iOS) — what works, what is verified, what is not

Last updated against CI run on branch `claude/ios-port-import`. "Verified" means a CI job built or ran it; nothing here has run
on a physical iPhone yet. **The game does not run.** This file lists facts only.

## Verified by CI (macOS runner, Xcode 16.4, iPhoneOS / iPhoneSimulator 18.5 SDK)

| What | How it is verified |
| --- | --- |
| The app (UIKit launcher: Library, Graphics, Controls, Device, Layers tabs) builds for iOS arm64 and bundles an app icon | `libs`, `ipa` jobs, `tools/ios/check_bundle.py` (executable, bundle id, icon files, no unexpanded placeholders) |
| The app UI renders in the iOS Simulator | `sim-tests` job, screenshots on the `ci-screenshots` branch |
| FEXCore (x86-64 → arm64 JIT) executes x86-64 code inside an iOS Simulator process: integer, SSE2, AVX2, atomics, `rep movsb`, recursion, guest→host→guest calls | `gta6rt_engine_selftest` (`host/src/ios_selftest.cpp`); expected values are also checked on real x86-64 hardware by the `guest-native` job |
| Whole engine tree (loader, shims, seh, isa, d3d12_vulkan, metal, host) compiles and links for iOS | `engine` job, `PortBeta` linked with the engine in `ipa-engine` |
| Unit tests of the engine run in the Simulator | `tools/ios/run_sim_tests.py` summary in the `sim-tests`-style step of the `engine` job (some still fail, see below) |

## Verified in the Simulator since

- **SEH on arm64** (`seh/src/arm64.cpp`, ISA API 8): `__except` catching RaiseException, `__finally` on the way, a vectored handler
  that continues, a hardware access violation (0xC0000005, address 0x10) and 2000 exceptions in a row all pass in `gta6rt_engine_selftest`
  (18 of 18 cases). Measured in the Simulator on a CI Mac, not a phone: about 0.7 microseconds per exception.
- The engine's test programs run in the Simulator (`tools/ios/run_sim_tests.py`; the table is in the `sim-tests` job's summary and
  log): at commit 64cb030, 41 programs, 39 pass, 2 skipped on purpose (`d3d12vk_present_clear_test` and `d3d12vk_rect_list_vertex_test`
  need a Vulkan device and a window, or a translated shader, which that job does not have).
- **A synthetic PE through the real host entry** (`gta6rt_synth_title_test`, `tools/ios/make_synthetic_title.py`; a 2.5 KB hand-built
  executable that is not a game): the host boots (ISA, SEH dispatch, shims, loader, package, TLS), maps the PE, binds 7 KERNEL32
  imports to shims, FEXCore runs its x86-64 code on an 8 MiB guest thread (memory, time, a 100000-iteration loop), a RaiseException
  and a hardware access violation are caught through `.pdata` + a language handler + `RtlUnwindEx`, and `ExitProcess(0)` ends it.
- **FEXCore on a two-mapping code arena** (the layout a phone with TXM forces; the Simulator runs it without a debugger as a stand-in):
  the same self-test (18 of 18) and the same synthetic title, with every byte of translated code written through one mapping and run
  through the other. See "JIT on a phone with TXM" below for what that does and does not show.

## Written, compiled, not yet verified by a run

- **DualSense / DualShock 4 / Xbox pad** support (`ios/App/UI/PadHub.mm`, `App/PadProfile.cpp`): compiled, unit-tested and screenshotted
  in the Simulator, which only offers a virtual gamepad. No physical controller was tested.
- On-screen touch controls feed the engine as a virtual `GameInput` gamepad (compiled only).

## Known failing in the Simulator

None at the moment: every engine test program passes except two skipped on purpose (see above). The earlier
`isa_fex_test` Bus error was the call/return stack (x25) reaching its guard page inside the dispatcher after a resume into an
outer call level; the signal handler now recovers that case too.

## Device tab (new): GPU layer checks

`ios/App/GpuProbe.cpp` asks the bundled MoltenVK (instance, first physical device, features, extensions, memory heaps) what the
D3D12-on-Vulkan layer needs and shows the answers in the Device tab and in the copied report: six required items (Vulkan 1.2,
dynamicRendering, synchronization2, timelineSemaphore, bufferDeviceAddress, bindless descriptors) and 42 optional ones. In CI it runs
against MoltenVK in the iOS Simulator and is cross-checked against `tools/ios/vk_caps.c`. The Simulator's GPU lacks the descriptor
indexing the bindless set needs (that is the Simulator, not a phone); the answer for the two target phones comes from running the app on them.
13 of the 42 were added on 2026-12-17: what the layer reads from the chosen device and passes on (`textureCompressionBC`, `shaderInt64`,
the sparse, query and indirect-draw features) and what the translated shaders may use (64-bit atomics, draw parameters, extended storage
formats, clip and cull distance, stores and atomics in vertex and fragment shaders). `textureCompressionBC` and `shaderInt64` get a row of
their own in the Device tab, because the layer has no other path for BC textures and warns that the translated shaders, which all
declare Int64, do not load without Int64; they stay Info rows, so the count of missing requirements that CI compares with `vk_caps.c`
does not change. By Apple's tables the A19 series has BC (see the section on performance ideas); the Simulator runs on the CI Mac's GPU,
so what it says about BC tells nothing about a phone, and only the phone's own report settles it. `ios/App/tests/gpu_probe_test.cpp`: 1147 checks.

## Device tab (new): the two target phones

`ios/App/TargetPhones.cpp` names the phone from its machine identifier and compares what iOS lets the app hold (resident size +
`os_proc_available_memory`) with what each phase of the title held on the Mac. The "Target phones" card and the copied report show it;
the Readiness memory row takes its colour from the same answer. Identifiers: `iPhone18,2` is the 17 Pro Max; the 18 Pro Max is listed as
`iPhone19,3` and `iPhone19,7` (the two modem variants, A3473 and A3717) in public device lists, not from a phone this project has
seen. A newer identifier outside that list is shown as "not in this app's list", never as a wrong phone, and no figure depends on the
name. Phase thresholds: fits at the highest footprint seen plus 10 %, tight at the lowest, too small below it. Tested by
`ios/App/tests/target_phones_test.cpp` (160 checks: the identifiers, junk input, every threshold edge, the report text); it runs in the
`host-tests` job and as an iOS program in the Simulator.

## Device tab (new): last engine run

On a phone nobody sees the engine's stderr, and a run that ends the app (a crash, iOS closing it for memory, the title's own
ExitProcess, which ends the process) would leave nothing to read. `ios/App/RunLog.cpp` points stdout and stderr at
`Caches/PortBeta/engine-log/engine.log` (unbuffered) before the engine starts, with a header (phone, iOS, memory figures, package, exe,
engine environment) and a marker file; a run that returns removes the marker and records its exit code. At the next launch the Device
tab's "Last engine run" card reads the files: returned (exit code), ended by the title (the host's "title exited with code N" line is
in the tail), or ended the app (marker left, no exit line), with the last 30 lines, a Copy button and a Share-file button, and the
copied device report ends with the same lines. The previous run is kept as `engine.log.1`; a log that passes 64 MiB is cut back to
its newest part. Tested by `ios/App/tests/run_log_test.cpp` (44 checks: what stdout and stderr write lands in the file, the three
endings, rotation, the cap, stderr restored); it runs in `host-tests` and as an iOS program in the Simulator. Nothing in it has
seen a real crash on a phone yet.

## Device tab (new): signing of this install

A signing tool (ESign, SideStore, a development profile) re-signs the IPA and can leave out what the port asks for
(`ios/App/Entitlements.plist`: `get-task-allow` for JIT through a debugger, `increased-memory-limit` and `extended-virtual-addressing`
for memory). Without a message, the title would just run with iOS's default limit. The "Signing of this install" card reads each
entitlement twice (`ios/App/UI/DeviceInfo.mm`): from the running app's own code signature (`SecTaskCopyValueForEntitlement`, looked up
with `dlsym` because the iOS SDK does not declare it) and from `embedded.mobileprovision` (the plist is cut out of the CMS envelope by
`extract_plist_xml`); the signature wins when it can be read, and a profile that allows what the signature lacks is said so. The rows
(`SigningInfo.cpp`, 53 host checks in `ios/App/tests/signing_info_test.cpp`) are tested; the two readings themselves are not: they
have not run on a signed install, only compiled for iPhoneOS. In the Simulator the card says there is nothing to read.

## Library and engine: what was wired in this stretch

- **Translated shaders.** The engine finds its shaders through `LEONIDA_SHADERS`; on a Mac the host sets it from a path compiled into
  the binary (`build/shaders_vk/apple/spirv`), which does not exist on a phone, so nothing told the engine where they were. The
  Library now looks for the folder that holds the translator's `index.json` anywhere up to four levels under the picked game folder
  (`ios/App/GameFolder.cpp`, shallowest first, then the one with `native_hashes.txt`, then the one called `spirv`; at most 3000
  folders looked at), shows "Translated shaders found / not found", and the bridge exports the folder as `LEONIDA_SHADERS` before the
  engine starts and writes it into the run log header. `ios/App/tests/game_folder_test.cpp` (29 checks) covers the search. The shaders
  themselves still have to be produced once, by a computer, from the user's own package: `tools/ios/build_shader_corpus.py` (below;
  Python 3.12+, llvm-mc 21+ with the AMDGPU target and the SPIR-V tools; the repository's translator is plain Python and documents
  Windows, Linux and macOS, but this wrapper has been run only on synthetic folders) or, on a Mac, `tools/mac/GTA-VI-Port-Mac.command`,
  which calls it. README: the base translation is about 3 h and 22 GiB on the authors' M4 Pro. No CI job can do it, and nothing in the
  app does it.
- **Overlay setting.** `PORTBETA_HUD` (Graphics tab) is now turned into the host's `--hud` (`fps` is the host's `min`) by
  `host/src/ios_entry.cpp`; it was set in the environment and read by nothing. `PORTBETA_RENDER_SCALE` is still read by nothing: the
  engine's window takes the title's own client size. `PORTBETA_TARGET_FPS` is read since 2026-12-18 (see "A 30 fps lock" below).
- **The title's own hang watchdog (2026-12-18).** The title ends itself with a "freeze for 30 seconds" crash when a thread stops
  kicking its watchdog for 30 s. The host can keep that watchdog kicked (`--title-watchdog off`, the same thing as leonida's
  `LEONIDA_TITLE_WATCHDOG=0`: `host/src/title_watch.cpp` writes the kick byte every 500 ms, only after it has checked the bytes at the
  trap's address for executable 1.0.2.1, and leaves the watchdog armed with a log line on any other build). The Mac scripts leave it
  armed. The iOS entry now passes `off`, because a first run on a phone has slow work that a Mac run has behind it (the title's x86-64
  code is translated by FEXCore as it is first reached, pipelines are built as they are first asked for) and a stall of that length is
  not a hang. `PORTBETA_TITLE_WATCHDOG=on` in the environment keeps it armed, for finding a real hang (no screen of the app sets it). Nothing here was run on a phone:
  whether any thread really stalls for 30 s there is not known, and the kicker does not change what the title does, only whether it ends
  itself. The command line is built by `host/src/ios_launch_args.h` (plain C++); `host/tests/ios_launch_args_test.cpp` (42 checks, CI
  host-tests) checks the overlay mapping, the watchdog word, paths with spaces, and that every option is one `host/src/main.cpp`
  parses.
- **The title's window.** Two bugs in `d3d12_vulkan/platform/ios_window.mm` found by reading the code, both fixed: a visible window made
  on the title's own thread (where `CreateWindowExA` runs) returned null, because the code insisted on the main thread, so the title got
  no window at all; and a window that did get made was added under the root view controller, which sits behind the full-screen game
  screen. Now the game screen's own `CAMetalLayer` is passed down (`gta6rt_host_ios_main`'s `metal_layer`, which was ignored, goes to
  `gta6rt_ios_set_render_layer`): the first visible window adopts it with no main-queue step, one window at a time, with the picture
  kept in proportion (black bars, not stretched). With no layer a visible window asks the main queue for a view behind the screen's
  controls, gives a bare layer when there is no screen, and gives up after `main_wait_ms` instead of hanging. The game screen stops
  rewriting the layer's drawable size once the engine owns it (`externallyDriven`). `ios/App/tests/ios_window_test.mm` covers the
  thread and wait behaviour in the Simulator; a view on a real screen is not covered, because that process has no `UIApplication`.
  The pause button moved to the top right and the screen's own readout no longer says "fps: n/a" while the engine runs (the engine's
  overlay, top left, is what shows the frame rate).
- **Which graphics path.** The README calls `d3d12_metal` (x86-64 under Rosetta) the path that reaches gameplay and `d3d12_vulkan`
  (MoltenVK) development-only; the iOS build uses `d3d12_vulkan`, because the Metal path is x86-64. That is the unproven one on an iPhone.
- **Where the engine writes (a bug found while checking the pipeline cache, fixed).** `host/src/ios_entry.cpp` passed
  `Library/Caches/PortBeta/run` as the run directory, and the host puts the saves (`LEONIDA_SAVE_DIR`), the overlay the title writes into, the
  registry and the drives under it. iOS may empty `Library/Caches` when the phone runs low on storage while the app is not running, so a
  save game could have been lost. The run directory is now `Library/Application Support/PortBeta/run` (kept, and part of the phone's backup;
  the macOS packaging uses Application Support too). The Vulkan layer's cache folder (the boot manifest, and the pipeline cache file where
  the driver uses it; on MoltenVK the layer neither reads nor writes that file by default, `d3d12_vulkan/STATUS.md`) stays in
  `Library/Caches/PortBeta/pipeline_cache`, set through `LEONIDA_PIPELINE_CACHE_DIR`, because it can be rebuilt and does not belong in the
  backup. The paths are plain functions in `host/src/ios_state_paths.h`; `host/tests/ios_state_paths_test.cpp` (14 checks, CI host-tests,
  also run here under ASan and UBSan) pins them, and `ios_entry.cpp` compiles for `arm64-apple-ios18.0`. Not run on a phone; nothing has
  been written there yet, so there is nothing to migrate.
- **Game Mode.** `Info.plist` now has `LSApplicationCategoryType` = `public.app-category.games`, `GCSupportsGameMode` = true (iOS 18 and later)
  and `LSSupportsGameMode` = true (iOS 26 and later). From an Apple DTS answer and WWDC25 session 209: the keys make the game eligible, the
  system decides at run time (a game in full screen, which this app is), and Game Mode then gives the game CPU and GPU priority, lowers
  background activity and doubles the Bluetooth sampling rate of a controller. Not observed on a phone; no frame-rate figure is claimed for it.
- **A second frame-rate reading.** Apple's documentation (Xcode, "Monitoring your Metal app's graphics performance") says the Metal
  Performance HUD, with average FPS, GPU time, frame interval, memory and whether Game Mode is on, is switched on in Settings, Developer,
  Graphics HUD, Show Graphics HUD, and that the Developer section needs a development provisioning profile (JIT needs one anyway). The
  Graphics tab says so. Not tried with this app.

## JIT on a phone with TXM (written and tested as far as a CI Mac and a Linux box allow; never run on a phone)

Both target phones (iPhone 17 Pro Max, iPhone 18 Pro Max) run iOS 26 or newer on an A15-or-newer chip, which means they have TXM, the
Trusted Execution Monitor. On such a phone a process that a debugger is attached to still does not get one mapping that is both writable
and executable. What the public tools do instead (StikDebug's `universal.js` script, the JJTech0130 gist it follows; described here,
none of their code is copied, StikDebug is AGPL-3.0): the app maps pages, makes a second mapping of the same pages, has the debugger
"prepare" the pages of the mapping that will run code (the script writes one byte per 16 KiB page, which makes them resident), makes the
first mapping writable, tells the debugger to detach, and from then on writes code through one mapping and runs it through the other.

Read in StikDebug's own source (its repository, `StikDebug/Scripts/universal.js`, `JSSupport/JSDebugSupport.swift`, `RunJSView.swift`,
`Views/HomeView.swift`, `Services/JITExecution.swift`; read, not run): the script attaches to the pid itself (`vAttach`), continues the
process and handles `brk #0xf00d` with the command in `x16` (0 detach, 1 prepare a region, 2 run a script), steps over the break, and for
a region answers with the address in `x0`; the page writes are one `M<address>,1:69` packet per 16 KiB page, sent in pipelined batches of
128; a legacy script that does not know `0xf00d` never lets the process go on. The link `stikdebug://enable-jit?bundle-id=&pid=&script-name=`
finds `universal.js` because StikDebug copies its bundled scripts into its scripts folder, runs it only on a phone it classifies as TXM, and
brings the app back to the front by itself once the script starts (it launches the app again without killing it). Three facts that the
design follows: the script names addresses with 36 bits (nine hex digits in the page writes, five bytes when it reads registers), so the run
view must lie below 64 GiB and the engine refuses a run view above that instead of letting the script write into other pages; StikDebug
waits only 20 s for its own connection to the phone (the loopback VPN and the mounted Developer Disk Image), so it should say "connected"
before the button is pressed; and it may ask to confirm a request that arrives from another app (its setting for external JIT requests).

What was built for that, and how far each part is checked:

| Part | Where | Checked how |
| --- | --- | --- |
| Arena, allocator and the order of acquiring it (Debugger, Map, Prepare, MakeWritable, Detach, Probe, Install, Ready), as pure C++ with a fake platform | `isa/fexcore/jit_arena.h`, `tests/jit_arena_test.cpp` | `guest-native` job: 48251 checks incl. a **real double mapping of memory on Linux** (written through one view, run through the other, rewritten, rerun), random model test, 8-thread stress, also under ASan+UBSan and TSan |
| FEXCore writes all its code through the write view: emitter stores and label binds, block linking and unlinking, `LoadCachedCode`, the block copy from the temporary buffer, the dispatcher, the unaligned-access backpatching in the signal handler, code buffer sizes from the arena | patch `third_party/fex/patches/0004-split-jit.diff` (9 files, `FEXCore/Utils/SplitJIT.h`) | compiled for iOS arm64; `tests/emitter_split_test.cpp` emits a program with every kind of label into a real double mapping on Linux, compares the bytes with an ordinary buffer, and a store through the run view faults (mutation control: reverting the Bind stores crashes the test) |
| iOS side: the two mappings, the debugger calls (`brk #0xf00d`, `jit_brk_ios.S`), the first-run marker, the allocation hooks | `isa/fexcore/jit_split_ios.cpp`, `include/gta6rt/ios_jit.h` | compiled for iPhoneOS and the Simulator; the Simulator stand-in (same two mappings, no debugger) is run by CI, see below |
| What the Simulator kernel accepts for such mappings | `tools/ios/split_view_probe.c`, workflow `ios-probes.yml` | CI run 50042055801: all four layouts run code through the second mapping, so the stand-in is a faithful test of everything but the debugger |
| App: TXM rule, the one decision the Device tab shows, the StikDebug link | `ios/App/JitSetup.{h,cpp}`, `tests/jit_setup_test.cpp`; `JitBridge.{h,mm}`; the Device tab's *JIT (code memory)* card | 99 checks (`host-tests`); the UI code is compiled against the iOS SDK; screenshots of the card in `sim-tests` |

How the app behaves, so that nobody is surprised:

- Nothing starts the engine (the self-test, a title) until the code memory is ready. On a phone with TXM a debugger attached is **not**
  enough: starting FEXCore on a plain mapping ends the app at the first translated block. The Device tab's card says which step is next.
- *Enable JIT with StikDebug* waits for the debugger for up to five minutes and opens `stikdebug://enable-jit?bundle-id=…&pid=…&script-name=universal.js`
  (the link StikDebug documents in its source; `universal.js` is one of its built-in scripts). Come back to the app afterwards; the arena is
  prepared as soon as the debugger is there (the app can stop responding for a few seconds meanwhile).
- A break instruction without a debugger ends the process, and `CS_DEBUGGED` stays set after the debugger has gone, so the engine only executes
  it while the process is also **traced** right now (`sysctl`, `P_TRACED`), checked again right before each break.
- If StikDebug runs another script (its other bundled scripts, `legacy.js`, `maciOS.js` and `Geode.js`, know only the break immediates
  `0x69`, `0x70` and `0x71` and skip any other without letting the process go on; only `universal.js` knows `0xf00d`) the prepare call
  never returns, or returns something other than the address of the pages and fails with that. The card says "Still preparing" after 20 s (the page writes are pipelined, so
  256 MiB should take seconds; nobody has timed it on a phone) and warns after 90 s that it is probably another script. Quit and start again.
- While it waits for the debugger the app holds a background task (`beginBackgroundTask`, about half a minute from iOS), because the user
  leaves it to open StikDebug and an ordinary background app is suspended within seconds. A process with a debugger attached is not
  suspended, so the task only covers the time before the attach. Not tried on a phone.
- The prepared pages are resident: the default arena (256 MiB) is spent from the app's memory budget at once. The arena cannot grow, because
  pages can only be prepared while the debugger is attached; FEXCore's code buffers (16 MiB doubling) are cut so that four fit.
- FEXCore's on-disk code cache is not supported in this mode (it writes code from a file into code memory by another path).
- A marker file (`jit_probe.marker`) is written before the first run of the prepared pages and removed after it. If the system ended the app
  there, the next launch says so on the card instead of trying silently again.
- Run by CI in the Simulator (run 50053005750, commit 91b6311), with the debugger steps left out: the engine self-test and the synthetic
  title on the two-mapping arena (`gta6rt_engine_selftest --jit-standin`, `gta6rt_synth_title_test --jit-standin`), and the engine-linked
  app preparing it and running the self-test on it (screenshots on the `ci-screenshots-engine` branch). Results: the self-test passes
  18 of 18 on a 256 MiB arena mapped twice (code written through one mapping, run through the other) and ends with exit status 0; the
  arena reports 64 MiB used (peak 64 MiB), 2 live allocations, 0 refused; the synthetic title exits with code 0 and 0 calls reach
  unimplemented imports. The first run of this (50048125763) passed all 18 cases and then **aborted at exit** ("mutex lock failed:
  Invalid argument", status 134): FEXCore gives its code buffers back from the destructors of its own statics, after the arena's own
  mutex had been destroyed. The arena's globals are now never destroyed (`isa/fexcore/jit_split_ios.cpp`); the run above is the one that
  shows the abort gone. That cause was inferred from the message and the order of static destruction, not reproduced separately.
  **Not checked, because no phone was available:** that universal.js and the engine understand each other (the value of `x0`, the `x16`
  commands), that pages prepared this way run on TXM, that the first mapping may start read and execute, that `P_TRACED` is what StikDebug's
  attach leaves behind, and how long the preparation takes. The first run on a phone is therefore a test of this design, not a confirmation.
- What the user has to provide on the phone (from StikDebug's README and PAIRING.md): StikDebug installed; its pairing file (on iOS or
  iPadOS 27 and later StikDebug makes it on the phone itself, Settings, Pair a Device; before that it takes a computer once, with
  iloader); its loopback VPN (Clash Mi with StikDebug's `loopback.yaml` profile, turned on); Developer Mode on. The IPA signed with
  `get-task-allow`, `increased-memory-limit` and `extended-virtual-addressing` (`ios/App/Entitlements.plist`; keep them when re-signing).
  StikDebug enables JIT only for apps that have `get-task-allow`, which a development profile grants and a distribution or enterprise
  profile does not, so the certificate and profile the IPA is signed with must be of the development kind.

## Performance ideas from GitHub, checked one by one (2026-12-17; nothing here is measured on a phone)

The question was which open projects could raise the frame rate. None can be shown to, today: the world is not drawn on this path at
all (README: the Vulkan path boots and loads), and the only measured frame is the Mac's, GPU bound in the title's own compute passes
(`d3d12_metal/STATUS.md` section 3). What each project is, read from its GitHub repository or Apple's pages, and why it is or is not used:

- **What the phones' GPUs can do (Apple's Metal Feature Set Tables, PDF dated October 23, 2026, read in full for these rows).** "BC pixel
  formats" start at Apple9; its footnote: some Apple7 and Apple8 GPUs support BC in iPadOS (check `MTLDevice.supportsBCTextureCompression`),
  "as of Apple9 all GPUs have support". The A19 series is Apple10, so the title's BC1 to BC7 textures need no conversion on the iPhone 17 Pro
  Max, and a newer chip keeps it (the table has no row for the iPhone 18 Pro Max's chip; its entries are minimum families). Also from
  the table: MetalFX spatial upscaling Apple3, temporal Apple7, frame interpolation Apple5, denoised Apple9; the full set of 64-bit
  atomics Apple9; argument buffers tier 2 Apple6; mesh shading Apple7; sparse textures Apple6. MoltenVK v1.4.2 reads
  `textureCompressionBC` from `supportsBCTextureCompression` (`MVKDevice.mm` lines 118 and 2786), so the driver reports what the GPU
  says. The Device tab's GPU rows ask the real driver on the phone (the Simulator runs on the CI Mac's GPU, so its answer on BC tells
  nothing about a phone).
- **MoltenVK** (KhronosGroup): pinned v1.4.2, which is the newest tag (`git ls-remote`, 2026-12-17). Nothing newer to take.
- **FEXCore** (FEX-Emu): already the CPU translator. Pinned at `3ee2539` (2026-11-25); the newest tag is FEX-2612.1, 59 commits later. The
  ones that touch `FEXCore/Source` or `include` are new instruction sets (AVX-IFMA, AVX-VNNI-INT8 and INT16), SVE dot-product paths (Apple's
  cores are not known to implement SVE), WOW64 and Qualcomm Oryon fixes, `DiskCache: Disable on fork`, and small lowerings such as SHUFPS with equal sources
  as PSHUFD. Nothing aimed at Apple cores or at JIT speed, and the title is GPU bound on the Mac, so the pin stays: moving it means
  re-applying patches 0001 to 0004 for no measurable gain.
- **SPIRV-Tools** (KhronosGroup, newest tag vulkan-sdk-1.4.370.0): already used, `spirv-as`, `spirv-dis` and `spirv-val` in
  `tools/setup.sh`, and the translator has its own sound SPIR-V optimizer for the RDNA2 shaders' bloat (`shaders_vk/translator/tools/spirv_opt.py`,
  #884). Whether Khronos' `spirv-opt` on top of it saves anything is an experiment on the real shader corpus, which exists only after
  `tools/setup.sh` ran on a Mac with the user's package; not wired, not measured.
- **meshoptimizer** (zeux, MIT, newest v1.3): an asset-build tool for meshes. The title's meshes live in its own packages and its own code
  draws them; the port sees only GPU buffer copies. No place to use it.
- **ARM astc-encoder** (ARM-software, Apache-2.0, newest 5.7.1): compresses textures to ASTC. It would only matter on a GPU without BC;
  the two phones have BC (above), and BC7 to ASTC 4x4 keeps the same 8 bits per texel, so it saves no memory and costs quality and CPU time.
  Not used.
- **DXC** (microsoft/DirectXShaderCompiler, newest v1.10.2611): compiles HLSL source to DXIL or SPIR-V. The title ships its shaders as
  RDNA2 machine code, which the translator (`shaders_vk/translator`, `rdna2spirv.py`) reads; there is no HLSL for DXC to compile. Apple's
  Metal shader converter has the same input problem (it reads DXIL).
- **Apple Game Porting Toolkit.** On GitHub it is `apple/game-porting-toolkit` (Apache-2.0): agent skills for porting to Metal 4 and
  MetalFX, `metal-cpp`, and a sample that ports a small 2D sprite game. The evaluation environment for Windows games (Wine and D3DMetal,
  "evaluate your unmodified Windows executable on Apple silicon") is a download behind an Apple ID sign-in, not a GitHub ZIP; it is a Mac
  tool, and nothing from it can be bundled into an iPhone app (its terms were not reachable from here). The skills' text is the useful
  part and was read for MetalFX below.
- **MetalFX temporal upscaling** is part of the OS (no download) and the phones support it. The Metal path of this project already swaps the
  title's FSR4 for MetalFX (`d3d12_metal/upscale`); the iOS build uses the Vulkan path, which has nothing equivalent. MoltenVK v1.4.2 defines
  `vkExportMetalObjectsEXT` (`VK_EXT_metal_objects`), the way to get the Metal textures behind Vulkan images, so a Vulkan-side upscaler
  hook is possible. It is a feature of its own, and without a drawn frame there is nothing to feed it. The title already renders at 1280 x
  720 before upscaling, so it would mostly give a sharper picture, not remove the GPU passes that cost 550 to 910 ms a frame on the Mac.
- **MetalFX frame interpolation** (Apple's skill: `MTLFXFrameInterpolator` on iOS 18 and later, `MTL4FXFrameInterpolator` on iOS 26 and
  later) needs the temporal upscaler first, plus the title's depth, motion vectors, jitter and camera values for every frame, and a present
  thread; it doubles the displayed rate of an already running renderer ("60 fps render, 120 fps display"). With about 2 rendered frames per
  second it would invent frames from almost nothing. Not used.

What was done instead: the save-folder fix, the Game Mode keys and the Graphics HUD note above, and the Device tab's GPU rows (BC and the
other features the layer reads), so that the phones' real answers come back in the copied report.

## Game archive import: ZIP and RAR (written and tested on a Linux box; not yet seen run on a Mac runner, never on a phone)

- **What it does.** Library, "Import ZIP or RAR": the Files picker (any file, several at once, opened in place, so the archive is not
  copied). One ZIP, one RAR (RAR 4 or RAR 5), or the parts of a multi-part RAR (`Game.part1.rar`, `Game.part2.rar` ... or `Game.rar` with
  `Game.r00`, `Game.r01` ...) in any pick order; a missing part is refused by number. The archive is read through first (headers only):
  how many files, how big once unpacked, whether the phone has the room (unpacked size plus 256 MiB), whether every name is safe, and
  that a `shaders.rpf` is inside (the engine's package marker). The user confirms, then it unpacks into `<Documents>/Games/<archive
  name>/` (the Files app shows it under GTA VI Port; kept out of backups) with a progress sheet and a Cancel that removes what was
  written. The archive itself is never changed or deleted. If a game is already unpacked, the user chooses: add to it (for example the
  translated shaders) or replace it (the old files go only after the new ones are in). The game is remembered by its path inside
  Documents, because the container's absolute path changes when the app is reinstalled. "Forget" on an unpacked game asks: delete the
  files, or keep them.
- **Reading.** The system's libarchive (`/usr/lib/libarchive.2.dylib`; the iOS SDK has its `.tbd` with all the functions used, but no
  headers) is loaded with `dlopen`, so there is no link dependency and a missing library or function becomes a message, not a crash at
  launch. The prototypes are the app's own; `ios/App/tests/libarchive_abi_check.cpp` compares each with libarchive's real headers at
  compile time (checked against libarchive 3.8.11; CI checks them against the macOS SDK's).
- **Safety (all tested with hostile archives).** Names with `..`, absolute paths, drive letters, backslashes and control characters are
  cleaned or, where the meaning would change, the whole archive is refused. Links and special files are skipped and counted, never
  created. Files are written under a temporary name and renamed, without following links, and the written size must equal what the
  archive declares. A `.via-import-incomplete` marker stays in the folder if the app is killed mid-unpack; the Library then says so and
  turns Play off. More than 1,000,000 entries is refused.
- **Not supported, on purpose or for lack of a reader.** Password-protected archives (said so, no password asked, nothing cracked), split
  ZIPs (`.z01`), 7z, tar, RAR with a part missing. No Torrent and no downloading: the files come from the user's own storage. (Game
  files are not fetched from GitHub or anywhere else by this project either.)
- **Evidence.** `portbeta_archive_extract_test`: 380 checks, 0 failed, with libarchive 3.7.2 on Linux, also under ASan and UBSan.
  Fixtures: 15 RAR files taken unchanged from libarchive's own test suite (`ios/App/tests/data/rar/`, BSD-2 notice beside them) and 27 ZIPs
  written by `tools/ios/make_archive_fixtures.py` (stored, deflate, zip64, bzip2, lzma, zip-slip variants, symlinks, Unicode names, 600
  files, encrypted, bad CRC, truncated, a RAR named `.zip`). The same test runs in CI's host-tests (Apple's libarchive on the Mac) and in
  the Simulator job; those are the first runs against Apple's build, which can differ from 3.7 (RAR 5 encryption flags, hard links).
  Screenshots 17 and 18 of the UI job import a ZIP of the placeholder files through the real Library flow and restart the app.
- **Limits that are known.** (1) A ZIP whose names are not plain ASCII needs a UTF-8 locale for the unpacking thread; the Simulator reads
  the Mac's locale data, so it cannot show whether a real iPhone has one. Without it such an archive is refused with a message
  (ASCII names always work). (2) A solid RAR is decompressed twice (once to read its list, once to unpack): slow for a huge one. (3) Time and
  memory for a 50 to 100 GB archive on a phone are not measured. (4) The progress sheet keeps the screen awake and asks iOS for
  background time, which ends after a short while if the app is left; a long unpack should be watched with the app in front.

## Developer options: hidden internal tests that run on the phone (written and tested as far as a Linux box and a CI Mac allow; never run on a phone)

- **Two builds, one binary.** The app is built once; the IPA is packed twice by `tools/ios/make_variants.py`, which sets one Info.plist
  key, `VIADeveloperBuild` (false in the source tree), and nothing else. The **normal** IPA (`GTA-VI-Port-...-unsigned.ipa`) has no
  developer options at all: the switch cannot be turned on, the seven taps are not even listened for, there is no card on the Device
  tab, the internal tests refuse to open, and the Simulator launch arguments below are ignored. The **developer** IPA
  (`GTA-VI-Port-...-DEVELOPER-unsigned.ipa`, home-screen name "GTA VI Port Dev") is the same app with the key set: a "Developer build"
  chip on the Library page, and on the Device tab a card that asks for the developer code. Both have the same bundle identifier, because
  a provisioning profile fixes one App ID: installing one replaces the other (the app's data stays). The packer re-reads both IPAs
  and checks the key, the names, the bundle id and that every other file is byte for byte the same (`tools/ios/test_make_variants.py`,
  18 tests; CI's `ipa`, `ipa-vulkan` and `ipa-engine` jobs run it on the real bundle). Screenshot 23 shows the normal build ignoring
  the developer switches; 24 and 25 show the developer build's chip and locked card.
- **What a player sees in the developer build: a locked card.** Seven taps in a row on the title of the Library page (or the card's
  button "Enter the developer code") ask for the developer code; only the right code turns the options on (the same seven taps turn
  them off, no code). While on, the Device tab shows a "Developer options" card with "Open the internal tests", which opens a page over
  the tabs (a sixth tab would have gone under "More" on an iPhone).
- **The code is not in the repository.** `ios/App/UI/DevCode.inc` holds a salted PBKDF2-HMAC-SHA-256 hash (500,000 rounds, 16-byte
  salt) of a random 10-character code; `tools/ios/make_developer_code.py` writes it and prints the code once, for the person who runs it.
  Five wrong tries in a row make the app wait 30 seconds, then double that each time (`ios/App/DevCode.cpp`, `wait_after_failures`).
  This keeps players out; it is not protection against someone who has the IPA and a lot of computing time (about 0.3 s per guess on one
  CPU core, 50 bits of code). `-via-developer 1` switches the options on for one launch in Simulator builds of the developer build only.
- **The 17 checks ask the phone** (`ios/App/UI/DevTestCases.mm`, runner `ios/App/DevTests.cpp`): the phone and its memory fit, this
  install's entitlements, the address space the engine's layout needs, code memory (JIT), x86-64 through FEXCore, the Metal device, a
  Metal compute kernel compiled and run with every result compared, MetalFX (spatial upscaler run and timed, temporal and frame
  interpolation asked), the Vulkan driver and the layer's requirements, display pacing at 30 Hz (a small preview in the window, the
  time each frame reached the display read back), free space, a 64 MiB write and read back with `F_FULLFSYNC`, a ZIP and a RAR5
  unpacked by the system's libarchive and compared byte for byte, game controllers, the game folder and the translated shaders in the
  Library. A check that cannot run says "skip" and why; the Simulator on a Mac without a GPU skips the GPU ones, and the address-space check
  skips in the Simulator too (the Simulator is a process of the Mac: its answer says nothing about a phone, so it is kept in the text only).
- **A check that ends the app is remembered.** Each check is marked in a file before it runs; if iOS ends the app in the middle, the
  next launch lists that check as "Ended the app" and does not run it again by itself, so one bad check cannot lock the others out.
  The report (copy or share) has the figures of every check and no game data.
- **What is verified:** the runner's rules by `ios/App/tests/dev_tests_test.cpp` (58 checks, ASan and UBSan), the hash by
  `ios/App/tests/dev_code_test.cpp` (44 checks, the published SHA-256, HMAC and PBKDF2 vectors, also computed with Python's `hashlib`)
  and the two Python tests; the UI is built by the `libs` and `ipa` jobs and photographed in the Simulator (shots 19 to 22 on the
  `ci-screenshots` branch). **Not verified:** any check on a physical iPhone.
- **What it does not show:** nothing here starts the game or draws a frame, so there is no game frame rate. The frame-rate setting
  (30 by default) is read by the engine's frame pacer as an upper limit (see "A 30 fps lock" below), which this page does not measure; the
  pacing check only says whether the phone's display path holds 30 Hz.
- **MetalFX and the other projects.** MetalFX is linked weakly (`-weak_framework MetalFX`) so the app starts without it. The page lists
  the nine projects asked about and what this build does with each, in the words of "Performance ideas from GitHub" above.

## The Mac: the launcher and the shader-folder tool (2026-12-18; written and tested on Linux with synthetic folders; the host-tests job runs them on a macOS runner)

The owner asked for a version for their MacBook. What exists, and what each part is worth:

- **`tools/ios/build_shader_corpus.py`** makes `apple/spirv` and `apple/dxbc`, the folder the iPhone app's Library looks for (it exports
  it as `LEONIDA_SHADERS`; `native_hashes.txt` names `../dxbc/*.dxbc`). Steps: `make_game.py --stages check,shaders` (the repository's
  own translator, plain Python), the list of vertex shaders of the base corpus (main part and the exe, fspx, bvh, library sub-parts),
  `build_corpus.py --names` for those only, with the Apple flags (`--apple-float-controls --vs-lane-from-ballot`), `assemble_corpus.py`
  (vertex shaders from the re-translation, every other module the base module with the float-controls preamble stripped, which
  `shaders_vk/STATUS.md` reports byte-identical to a re-translation for the 18,488 modules it compared), then a check of every index, the
  SPIR-V magic of every module and `spirv-val` on a sample. The game folder is mirrored with links and never written; `--work` reuses
  the `build/corpus/work` that `tools/setup.sh` makes on a Mac; `--clean` removes the work folders afterwards (the hard links keep
  `apple/` whole). Needs Python 3.12+ (make_game's own minimum), llvm-mc 21+ with the AMDGPU target, `spirv-as`, `spirv-val`, 30 GiB free.
  Tests: `tools/ios/test_build_shader_corpus.py`, 17 (the host-tests job runs them on a macOS runner): the list, the link tree, the command lines,
  refusals, and names -> assemble -> verify on a tiny synthetic corpus with the real `assemble_corpus.py` and
  `strip_float_controls.py`. **Not run:** the translation on the real package (no game data here), and Windows.
- **`tools/mac/GTA-VI-Port-Mac.command`** (bash 3.2, dialogs in Arabic and English): `check` (what the Mac has and lacks, calling the
  tool's `--check` and the repository's `tools/setup.sh --only preflight`), `iphone` (the tool above, with the Mac kept awake), `mac`
  (the repository's `tools/setup.sh`, then `tools/play.sh`), `play`. Syntax and the check mode are run by the host-tests job on a macOS runner; the long modes
  have not run on a Mac. `tools/mac/README.md` says what each costs.
- **What the Mac route is worth, from the README and nobody else:** the only route that has reached gameplay, on one M4 Pro MacBook Pro with
  24 GB under macOS 27.0.1; about 2 frames/s in the world, runs end after 1-3 minutes, visual faults, "far from playable"; setup about
  16 hours and 36 GiB. The Vulkan route (the one the iPhone uses) boots to the UI and does not draw the world, even on that Mac.
  No frame-rate number for either iPhone exists.

## Mandy 2.1.1 reviewed (2026-12-18; a reference only, no code taken, nothing of it is in this repository)

The user supplied `mandy-2.1.1.zip` (the source: Rust, about 250,000 lines in 12 crates, GPLv3, like this repository) and
`mandy-win64.zip` (the Windows build; its SHA-256 matches the `SHA256SUMS` file that came with it; the source zip's checksum was not in
that file). Mandy runs the Xbox Series build of the title on **Windows with Direct3D 12 only**. Its README says it contains no game files
and that nothing in it decrypts or works around protection. It has no Metal, iOS or ARM64 graphics path (only its audio unit tests are
meant to run on macOS arm64), so it cannot be ported to a phone as it is; it is the same kind of project as the host here, for another
target. What it documents about the title is useful, and one thing in it changed this port:

- **The 30 s hang watchdog** ("freeze for 30 seconds followed by crash"; `LEONIDA_TITLE_WATCHDOG=0` keeps it kicked). Heavy first-time
  shader compilation or I/O stalls trigger it. The host here already had the same switch (`--title-watchdog`), the iOS entry did not
  pass it; it does now (see "The title's own hang watchdog" above).
- Its shader path translates the console GPU's machine code to host DXIL while pipelines are made (first start about 22 minutes on an
  RTX 3090, about 92 on an RTX 4060). This port translates ahead of time, once, to SPIR-V on a computer (`tools/ios/build_shader_corpus.py`),
  which is why the phone needs the translated shader folder. Nothing was compared between the two translators.
- Zen 2 only instructions the title uses (`clzero`, `rdpru`, `monitorx`, `mwaitx`, SSE4a `extrq`/`insertq`, `rdpid`, `clwb`) are
  emulated by Mandy. On the FEXCore backend here (`isa/fexcore/STATUS.md`) SSE4a, `clzero`, `clwb`/`clflushopt` and `monitorx`/`mwaitx`
  are covered (`mwaitx` still spins there; `clzero` zeroes one line with `DC ZVA`, checked for a 64-byte line on the Mac that measured
  it, not on an iPhone); `rdpru` and `rdpid` are not mentioned in that file, and no check of them was made.
- The title does not need ray tracing: Mandy's exit code 78 is Mandy's own "no DXR" stop, and `LEONIDA_ALLOW_NO_RT=1` runs anyway. The
  Vulkan layer here reports ray tracing as not supported.
- A package-mount failure crashes the title when `appdata0.rpf` is missing or renamed, or when the executable is not in the same
  directory as the `.rpf` files (Mandy's troubleshooting page). The Library here accepts the executable in the package folder or beside
  it; whether this host's package mapping makes the difference irrelevant has not been checked.
- A grey idle screen after the start is expected until Start/A is pressed. A streaming-budget deadlock is reported when the stream
  budget is far below what the title is sized for (about 4000 MB for the Series S profile, 6000 MB for the Series X). Whether this
  matters for the memory budget of the two phones is not known.
- `pipeline-recipes.bin` (57 MB, format `LNPRCP01`, about 90,000 pipeline descriptions keyed by container hashes) could in principle
  feed the world pipeline lists that this port lacks (`d3d12_vulkan/STATUS.md`). The formats differ and nothing was tried.

## Not done / not possible from here

- **JIT on a device.** See the section above: the design for TXM phones exists and is tested as far as possible without a phone. A phone
  without TXM needs only a debugger attached once (`CS_DEBUGGED`); that path is the old one, also unverified on a device.
- **Game files.** The app imports a game folder, or unpacks a ZIP or RAR, that the user already has (Files picker). It does not download,
  decrypt, unlock or convert anything; there is no Torrent feature and none is planned.
- **Shader folder.** A computer has to translate the game's shaders once (`tools/ios/build_shader_corpus.py`, section "The Mac" below);
  it cannot run on the phone. Earlier text here said it "must be run on a Mac with tools/setup.sh": that is the Metal route's
  pipeline (about 16 hours, 36 GiB). The Vulkan route this app uses needs only the translation part, which is Python tooling that
  documents Windows and Linux as well; none of it has been run on the real package by this project.
- **Memory, on the two target phones.** The target is the iPhone 17 Pro Max and the iPhone 18 Pro Max, nothing else (other iPhones are
  not blocked, and not tuned for). Both are reported to have 12 GB of RAM (third-party listings: EveryMac and GSMArena for the 17 Pro Max,
  iFixit for the 18 Pro Max); Apple does not publish it and nothing in the code relies on it. The per-app limit iOS grants with the
  increased-memory-limit entitlement is not known from here: the Device tab measures it on the phone (`os_proc_available_memory`), and the
  engine's governor takes its budget from that limit (`host/src/governor/budget.h`, unit-tested) instead of the Mac rule. What the title
  needs was measured on a Mac under Rosetta with the Series S profile (`host/src/governor/STATUS.md`): footprint 4.0 to 4.2 GiB at the
  landing page, 6.2 to 6.5 GiB at story load, 10.7 to 13.7 GiB in the open world, of which about 5 GiB is GPU memory (an iPhone shares it
  with the CPU). If a 12 GB phone lets an app hold less than about 15 GiB the open world cannot reach the Mac's headroom, so the engine
  would have to run with smaller pools than it did there; whether the title can be made to fit is unknown until it runs on a phone.
- **Frame rate on the two phones: not measured, nothing has run on either.** The only figure in this project is the README's: about 2
  frames/s (1.8 to 3) in the open world on one M4 Pro MacBook Pro, on the Metal path under Rosetta, with visual faults and runs that end
  after 1 to 3 minutes at the memory guards. This port uses the Vulkan path (MoltenVK), which the README says boots and loads but does not
  draw the world. A phone chip has fewer cores, less memory bandwidth and heat limits, so nothing here supports expecting more than that
  figure. The engine's overlay (top left, `PORTBETA_HUD`) shows the frame rate once a title runs; that is where a real number will come from.
- **A 30 fps lock in the engine: written and tested on a manual clock; never run with a title or on a phone.** `PORTBETA_TARGET_FPS`
  (30 by default; the Graphics tab offers 30 and 60) is read by `XboxPresentation` and becomes a floor on the frame pacer's period
  (`FramePacer::set_min_period_us`, `d3d12_vulkan/src/frame_pacer.h`): whatever interval the title asks for with `SetFrameIntervalX`, the
  waits are released one per 33,333 microseconds at most for 30, so the title cannot start frames faster than that; a title that asks for
  a longer interval keeps it, and `LEONIDA_PRESENT_UNCAP` still takes the cap off. A text that is not a whole number from 15 to 240 is
  logged and ignored. `d3d12_vulkan/tests/frame_pacer_cap_test.cpp` (125 checks, run in CI's host-tests job and in the Simulator job) counts
  the tokens one second of a clock that only moves when the test says so hands out: 60 with no floor, 30 with the floor whether it is set
  before or after the title asks, 20 for a title that asks for 20, and so on; a mutation of the code (floor not applied, floor not re-based,
  a decimal point accepted) fails it. **What it is not:** a way to make a slow frame faster (it only limits), and not a measurement:
  no game frame has been drawn, so no frame rate has been seen on either phone.
- **Host policy fix.** The iOS entry used the host's default SEH policy (log and abort); it now passes `--seh dispatch`.
- **Graphics path.** D3D12 → Vulkan (MoltenVK) → Metal compiles; no frame has been drawn by the engine on iOS.
- **COM objects on arm64: what the title can call, and where it stops.** The title is translated x86-64 code, so a host object's
  vtable (arm64 code) is something it faults on at the first call. `include/gta6rt/com_proxy.hpp` (proxy objects whose vtable
  holds guest-callable thunks, with slot tables generated from the D3D12 and DXGI headers) existed but was wired to nothing.
  Wired now: the `d3d12_xs.dll` exports that return objects the title uses directly, the root-signature serializers (`ID3DBlob**`)
  and deserializers (`REFIID` + `void**`); the table registration happens in `gta6rt_d3d12_vulkan_register`. The synthetic title
  (`tools/ios/make_synthetic_title.py`) now calls `D3D12SerializeRootSignature` and uses the returned blob through its vtable
  (`GetBufferPointer`, `GetBufferSize`, `Release`, steps 10 to 13). Evidence so far: those hand-assembled instructions run
  natively on x86-64 against mock functions (`tools/ios/test_synth_com_native.py`, 8 checks, a mutation of the code is caught),
  and the whole thing is compiled for iPhoneOS; the run through FEXCore and the real proxies happens in the Simulator job.
  **The wall was `D3D12XboxCreateDevice`.** Its result is the Xbox-ABI device proxy of `d3d12_xs_device.cpp` (about 8,000 lines):
  hand-written vtables of `ms_abi`-style functions over word arguments, console slots that differ from the PC ones, struct returns
  through a hidden pointer, `float` arguments. None of that can be called from translated code as it is; it needed typed slot
  descriptions and arm64-correct forwarding to the PC objects. Until 2026-12-18 the call was refused on arm64 (`E_NOTIMPL`, one explicit
  line in the run log) instead of handing the title a pointer that faults somewhere unrelated; that refusal is lifted now (see "Run
  since" below). So the furthest a run can go today is, going by the code: image mapped, imports bound, GDK start-up, window, the
  device, then whatever the title calls next. That order is what an Xbox title usually does; it has not been observed, because the
  real title has never run on arm64 here.
  **What is in place for it (2026-12-17), all tested without a title:** every table entry of the Xbox-ABI proxies is a guest-callable
  thunk (`word_handler`, commit 25f8224); `frame_adapter.hpp` keeps the frame of the call being served (`word_frame()`); the COM layer
  can run the typed handler of any slot on a frame it did not come through (`forward_frame`), publish an object the host made
  (`publish_object`), tell its own proxies from other objects (`host_pointer`), read from each method's signature where the objects are
  among its arguments (`SlotSpec`: `unwrap_words` before code that works on host objects, `publish_out` after it), and ask another layer
  what a pointer it does not know stands for (`Registry::set_foreign_resolver`). Checks: `com_proxy_test` 154, `com_d3d12_test` 70 (the
  specs of the real device, queue, list and resource methods).
  **Written since (2026-12-18), compiled for iPhoneOS and unit-tested where a host can run it, never executed with a guest:**
  (1) a resolver for the hand-built proxies (`resolve_hand_built_proxy`, registered with the COM layer); (2) the device slots no Xbox
  code changes go through `forward_pc_slot_typed` into the typed tables of the PC `ID3D12Device11` (which the Vulkan device is);
  (3) the slots Xbox code does handle unwrap their object words before and publish their out-parameter after (`proxy_slot_boundary`,
  specs in `xs_slot_spec`), and the heap, queue, fence, allocator and list proxies forward typed (`forward_typed`,
  `forward_words_typed`, inside a `HostObjects` scope, which says "a pointer you cannot place is a host object already");
  (4) the places that read an object pointer out of the title's memory: the root signature in the native graphics and compute
  descriptions and in slot 62's description, in PSO streams (the stream is copied with the pointer replaced before the host reads it,
  `portable/shims/d3d12_xs_pso_walk.h`, 46 checks in `shims_core/tests/pso_walk_test.cpp`), the console-only list forwards, and slots 25
  and 56 (they were raw host functions in the table; now guest-callable thunks). State objects (slot 101) are not mapped: the Vulkan device
  has no `CreateStateObject`, so the slot is refused before the description is read; (5) `GetDevice` on an object the COM layer wraps
  gives the title the Xbox device proxy it holds (`Registry::set_object_mapper`, `device_proxy_for_host`). Checks: `com_proxy_test` 186
  (host objects scope and object mapper included), `com_d3d12_test` 113 (the enhanced barriers and the struct-return forms included, see below).
  **Run since (2026-12-18):** `d3d12_vulkan/tests/xs_wall_test.cpp` (target `d3d12vk_xs_wall_test`) builds the real device proxy
  over fake host objects (the generated stubs of the D3D12 interfaces with a few methods filled in) and enters its table entries as
  guest code through FEXCore, in the iOS Simulator job. At commit 33d1e5e it passed on the CI Mac: the first entry through a raw guest
  call (AddRef, Release), QueryInterface, `GetNodeCount`, `CreateRootSignature` answered with a COM-layer proxy whose host object is the
  fake's, a child object's `GetDevice` giving back the device proxy, the compute PSO (slot 62), the PSO stream (slot 86) and the command
  signature (slot 41) all seeing the host root signature and never writing the title's own memory, the hand-built fence proxy (slot 36)
  reaching the fake fence, and every reference released at the end. At commit 64cb030 (43 checks, 0 failed; the sim-tests table said 41
  programs, 39 pass, 2 skipped) the same program also passed: **the frame loop**, device slots 78 to 80 entered as guest code over a
  frame pacer on a clock that only moves when the test says so (60 frames released in one second for a title that asks for 60, and 30
  with the 30 fps floor, tokens 1, 2, 3 ...), and, run as findings at that commit, **the command objects of a frame**, all as hoped:
  an allocator (slot 9, wrapped because it answers the Vulkan layer's tag; Reset reaches the fake), `CreateCommandList` (slot 12) seeing
  the host allocator and not the proxy, the list's console slots Close (9), Reset (139), SetPipelineState (25), SetGraphicsRootSignature
  (34) and DrawInstanced (12) reaching the fake list with the host allocator, pipeline state and root signature, a queue (slot 8),
  ExecuteCommandLists (10) handing the fake queue the host list, Signal (14) the host fence, and no fake object left alive. Those
  findings are now checks of the same program. That is a run of the proxies by translated code, not of the title, and on a Mac's
  Simulator, not on a phone. **The refusal was lifted:** on arm64 `D3D12XboxCreateDevice` hands the title the proxy and logs one line
  saying which slots translated code has entered.
  **A fault found by reading, not by a run, and fixed:** `PresentX` (queue slot 30, console only) passed the title's plane array on to
  the presentation, and `XboxPresentation::PresentX` calls methods on `planes[i].ppResources[0]` and looks for the image behind it. On
  arm64 the title holds the COM layer's proxy there, so the first present of a real run would have faulted in host code. The proxy now
  copies the planes with each resource taken back to the host object (`UnwrappedPlanes`, `d3d12_xs_device.cpp`; the title's own memory
  is not written; more than 4 planes or 4 resources per plane are refused), for the attached presentation and the device's own alike.
  `xs_wall_test` enters slot 30 as guest code and checks what the presentation receives (a copy, the host object, the other fields as
  set, no planes passing as none, the refusals), and presents a real resource made through slot 27 (a COM-layer proxy of the fake resource;
  that was a finding at commit 37f72d8, all as hoped, and is a check now).
  **A second gap found by reading, and closed:** the enhanced `Barrier` (console list slot 146, PC slot 80 of `ID3D12GraphicsCommandList7`;
  the package confirms that the title uses it) was a stub in the generated COM tables: no translator existed for `D3D12_BARRIER_GROUP`,
  so on arm64 the method answered E_NOTIMPL, logged once, and every enhanced barrier the title recorded was dropped. `com_d3d12_structs.hpp`
  now has the translator: the groups are copied, each texture and buffer barrier's resource is taken back to the host object, global
  barriers (which name no object) keep the title's array, and nothing of the title's is written. Checks: `com_d3d12_test` (the codec
  alone; the method through the generated table, reached on a host list whose vtable is built by hand, which fails against the old stub
  table, tried) and `xs_wall_test` (console slot 146 entered as guest code over the fake list: the host list gets a copy and the host
  object). What the host list then does with the barrier is the Vulkan layer's `Barrier` (`d3d12_com.cpp`), not run here. Still stubs in
  the tables, because the host layer has no counterpart: `CreateStateObject` and `AddToStateObject` (the Vulkan device has no state
  objects), `ID3D12GraphicsCommandList4::BeginRenderPass`, `StoreStateObjectDesc`; `SetEventOnMultipleFenceCompletion` is handled by the
  device proxy itself.
  **More guest-level checks since (2026-12-18), all on the CI Mac's iOS Simulator through FEXCore:** at 114fec4 (115 checks, 0 failed)
  the descriptor heaps: `CreateDescriptorHeap` (slot 14, a hand-built proxy), the start handles answered in RAX, `GetDesc`, the view
  creators (slots 17-24) with translated handles, `SetDescriptorHeaps`, the root descriptor table and `OMSetRenderTargets` on the host
  list, `ClearDepthStencilView` with its float in XMM3. At 90b565d (155 checks, 0 failed) **the title's own struct-return form**:
  the retail title calls a method that returns a struct in the console's "C form" (result buffer in RCX, object in RDX; measured for
  device slot 26), the COM layer assumed the PC form, so `GetDesc` and the like would have read the buffer as the object. Found by
  reading, now every generated RetVal method (`IsRetValForm` in `com_proxy.hpp`), the hand-built heap `GetDesc` and `GetAdapterLuid`
  (an 8-byte struct: in RAX for the title, through a pointer for host callers) accept both orders (`com_d3d12_test` 113: 9 new checks;
  the old header fails exactly the two C-form ones). Also entered: device slots 127 (`CreateCommittedResource3X`) and 133
  (`CreatePlacedResourceX`, a committed stand-in) with the Xbox layout word, flags and state 0xFFFFFFFF translated for the host. At
  48d31df (168 checks, 0 failed) the fence the title polls (`GetCompletedValue` in RAX, `SetEventOnCompletion` reaching the host fence,
  and slot 12, the address of a "completed value" word that a thread-pool wait keeps current: the word followed the host fence to its new
  value within the 4 s the test allows, with no call into the proxy) and slot 76 (the console's `CreateCommittedResource`, state 0x6
  becoming RENDER_TARGET). Two more faults found by reading and fixed: the `note_4k_placement` stack scan could read past a thread's
  stack top (guarded reads now). At b111c3a (193 checks, 0 failed; 25 new, all passing at the first run) the commands that move data or
  order access, entered as guest code through the console slots that keep the PC order: `Dispatch`, `CopyBufferRegion` (two proxies,
  the last two words on the stack), `CopyResource` (swapped, to show an order mix-up), `CopyTextureRegion` (a subresource and a placed
  footprint: the host list gets copies of the two structs that name the host objects, the title's own are untouched), the legacy
  `ResourceBarrier` (transition, UAV and aliasing records in an array copy) and `ExecuteIndirect` (the command signature and both buffers
  as host objects; a null count buffer stays null). No fault was found in them. At c0d6093 (238 checks, 0 failed; all passing at the first run) the list's state setters: `DrawIndexedInstanced` (a signed base vertex, a fifth word from the stack), topology, stencil reference, viewports and scissors (six floats each), the blend factor (and null), the root constants, the six root descriptor setters (an address inside the upload arena is translated to the host buffer's GPU address, a plain address is left alone), `IASetIndexBuffer`, `IASetVertexBuffers` and `SOSetTargets` (copies with translated addresses, the title's own structs untouched), the clears of a render target and of a UAV (Uint and Float) and `AllocateUploadMemory` (console slot 148: a chunk mapped from the host, the pointer inside it, the second 256 bytes on). At 9464a14 (261) the views a title writes (UAV with and without a counter, RTV with and without a description, DSV, a sampler with its float fields), `CopyDescriptors` (two destination ranges, one source, then with the size arrays null), `CopyDescriptorsSimple`, and `MakeResident`/`Evict` over arrays of proxies. At 8edd45a (282) `GetCopyableFootprints` (eight words, four on the stack), `CreateQueryHeap`, `BeginQuery`/`EndQuery`/`ResolveQueryData`, `SetPredication` (and null), `DiscardResource`, `ResolveSubresource` and a bundle (`ExecuteBundle` gets the host bundle). No fault was found in any of those either. At 5165ffc (383 checks) CheckFeatureSupport (the console's depth formats 118 to 120 answered for the title only, the mark the host device sees), `GetResourceAllocationInfo` and `GetCustomHeapProperties` in the order the title calls them (result buffer first) and the PC order, the queue's `Wait`, markers, the timestamp frequency read from slot 18 (eight bytes, a canary behind them), two lists in one submission, the resource's `Map`, `Unmap`, `WriteToSubresource`, `ReadFromSubresource` and `GetHeapProperties`, `SetName` on eight kinds of object, the compute side of the root bindings, `ClearState`, `CopyTiles` and `EndEvent`, and **the newer queue layout** (Signal 16, Wait 17, frequency 18, calibration 19, GetDesc 20, SignalX 25, PresentX 32) on a second device proxy, since the proxy keeps the layout it found in the device and the retail title reads slot 18 as the frequency every frame. At 978fc71 this block stood at 381 checks with 2 failed, both the same expectation of mine: that the other layout's PresentX slot answers S_OK. It answers E_NOTIMPL, deliberately, on a queue whose presentation a handler manages (a slot in the presentation range that no route leads to is refused, so that no window of the device's own opens and no suspend is acknowledged by a guess); the proxy was right, the check was corrected at 5165ffc, and a new one pins the detached case (PresentX answers E_NOTIMPL with the handler detached). The log of that run could not be read at first because the runner cut the failed checks out of the middle of a long output; it now keeps them. **A test that failed once, and what it was:** in the 48d31df run `os_test_misc` printed FAIL
  (`Sleep(0)` plus `SleepEx(0)` took 500 ms or more on the loaded CI Mac; the check was already loosened from 100 ms). The sim-tests
  step never failed the job by itself (its output goes through `tee`), so that run showed green with one failing program. Now the check
  takes the best of five tries and the clock comparison repeats up to three times, and the job has a last step that fails it when any
  program failed, crashed or timed out (the steps in between still run).
  **Not done:** `D3D12XboxCreateDevice` itself is not entered (it needs a Vulkan device, which the Simulator job has no GPU for), so the
  first fault of a real run is expected there, and the run log will show it. Also not entered: `CreateHeap`, the PC `CreatePlacedResource`,
  `CreateReservedResource`, `CreateSharedHandle`, `GetResourceTiling`, the list's ray-tracing, mesh-shader, render-pass and sample-position slots,
  and the console-only list slots that are off unless asked for (`GTA6RT_XS_SLOT_<n>`). Nothing here has run on a phone.
  None of this yields a frame by itself: the translated shaders (below) are still missing.
  **The Mac as a target (changed 2026-12-18).** The iPhone engine is built only for arm64 iOS; the x86-64 configuration of its Vulkan
  shims (`tools/ios/check_xs_shims.sh` used to build it) is no longer compiled or checked in CI, and its `#if defined(__x86_64__)`
  branches are unmaintained. The repository's own Mac route (the VIa host under Rosetta 2, Metal) is unchanged and is what the README
  documents; this port adds a launcher for it and a tool that lets a Mac, or any computer, make the iPhone's shader folder: next section.
- **Signing.** CI builds unsigned IPAs, always in pairs (the normal build and the DEVELOPER build, see "Developer options"; three
  variants of each: the UI alone, with MoltenVK, and with the engine, which is the one to use). Sign the one you want yourself (e.g.
  ESign) with your own certificate; never commit certificates. The two have the same bundle identifier, so a provisioning profile
  with one explicit App ID fits both and installing one replaces the other.
- **Logo.** The icon is original lettering, not Rockstar's artwork. To use your own, add `ios/App/Resources/custom-icon.png` (square).
