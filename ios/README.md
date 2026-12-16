# iOS migration — initial surface component
This adds a UIKit UIView backed by CAMetalLayer, with drawable resizing. It is an isolated component, not a replacement for the full mac_window or host_win API yet. Original macOS sources are preserved. Build on a Mac with an iOS SDK:

    cmake -S ios -B build/ios-surface -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64
    cmake --build build/ios-surface --config Release

Not compiled or device-tested in the Linux environment. Remaining: connect window registry and lifecycle, port host input and OS primitives, integrate FEXCore and supported executable-memory handling, audit Metal API availability, connect game loader and package a signed app. No game assets or runnable IPA are added. The upstream README reports native ARM64 FEXCore reaches WinMain only.

Stage 2: MetalWindow.mm implements the existing metal::Window factory using UIKit; metal/CMakeLists.txt selects it on iOS. Visible creation requires an active key window and main thread. Dimensions report requested logical size; drawable size follows view layout. Event pumping is delegated to UIApplication. This does not yet port the separate host Win32 window shim, input, FEXCore, or remaining Metal platform APIs. No Apple SDK compilation or device test performed. 
