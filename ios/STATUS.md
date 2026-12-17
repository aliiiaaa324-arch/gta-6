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
- 29 engine test programs are run in the Simulator: 27 pass, 2 are skipped on purpose.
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

None at the moment: 26 of 28 engine test programs pass, 2 are skipped on purpose (they need the title's files). The earlier
`isa_fex_test` Bus error was the call/return stack (x25) reaching its guard page inside the dispatcher after a resume into an
outer call level; the signal handler now recovers that case too.

## Device tab (new): GPU layer checks

`ios/App/GpuProbe.cpp` asks the bundled MoltenVK (instance, first physical device, features, extensions, memory heaps) what the
D3D12-on-Vulkan layer needs and shows the answers in the Device tab and in the copied report: six required items (Vulkan 1.2,
dynamicRendering, synchronization2, timelineSemaphore, bufferDeviceAddress, bindless descriptors) and 29 optional ones. In CI it runs
against MoltenVK in the iOS Simulator and is cross-checked against `tools/ios/vk_caps.c`. The Simulator's GPU lacks the descriptor
indexing the bindless set needs (that is the Simulator, not a phone); the answer for the two target phones comes from running the app on them.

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
  themselves still have to be produced by `tools/setup.sh` on a Mac from the user's own package (README: about 16 hours, 36 GiB); no
  CI job can do that, and nothing in the app does it.
- **Overlay setting.** `PORTBETA_HUD` (Graphics tab) is now turned into the host's `--hud` (`fps` is the host's `min`) by
  `host/src/ios_entry.cpp`; it was set in the environment and read by nothing. `PORTBETA_TARGET_FPS` and `PORTBETA_RENDER_SCALE` are
  still read by nothing: the title asks for its own frame interval (33,333 microseconds in the measured run) and the engine's window
  takes the title's own client size. The Graphics tab now says so instead of claiming they are handed to the engine.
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
- What the user has to provide on the phone: StikDebug installed and set up (its pairing file, the loopback VPN), the IPA signed with
  `get-task-allow`, `increased-memory-limit` and `extended-virtual-addressing` (`ios/App/Entitlements.plist`; keep them when re-signing).

## Not done / not possible from here

- **JIT on a device.** See the section above: the design for TXM phones exists and is tested as far as possible without a phone. A phone
  without TXM needs only a debugger attached once (`CS_DEBUGGED`); that path is the old one, also unverified on a device.
- **Game files.** The app imports a game folder the user owns (Files picker). It does not download, decrypt or convert anything.
- **Shader cache.** `tools/setup.sh` (about 16 hours, 36 GiB) must be run on a Mac; it cannot run on the phone.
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
  **Not done, and it is the wall:** `D3D12XboxCreateDevice`. Its result is the Xbox-ABI device proxy of `d3d12_xs_device.cpp`
  (about 8,000 lines): hand-written vtables of `ms_abi`-style functions over word arguments, console slots that differ from the PC
  ones, struct returns through a hidden pointer, `float` arguments. None of that can be called from translated code as it is; it
  needs typed slot descriptions and arm64-correct forwarding to the PC objects. Until then the call is refused on arm64
  (`E_NOTIMPL`, one explicit line in the run log) instead of handing the title a pointer that faults somewhere unrelated.
  So the furthest a run can go today is, going by the code: image mapped, imports bound, GDK start-up, window, then this refusal.
  That order is what an Xbox title usually does; it has not been observed, because the real title has never run on arm64 here.
- **Signing.** CI builds an unsigned IPA. Sign it yourself (e.g. ESign) with your own certificate; never commit certificates.
- **Logo.** The icon is original lettering, not Rockstar's artwork. To use your own, add `ios/App/Resources/custom-icon.png` (square).
