#import "LayersViewController.h"

#import <GameController/GameController.h>

#import "Components.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "Shaders.h"
#import "Theme.h"

@implementation VIaLayersViewController

// One row of the pipeline.
static UIView* Layer(NSInteger n, VIaStatus st, NSString* name, NSString* detail) {
    return [VIaRows status:st text:[NSString stringWithFormat:@"%ld  %@", (long)n, name] detail:detail];
}

- (void)rebuild {
    [self resetContentWithTitle:@"Layers" subtitle:@"How a Windows x64 console title reaches an iPhone"];
    UIStackView* c = self.content;

    const BOOL linked = [VIaEngineBridge state] == VIaEngineStateLinked;
    const BOOL jit = [VIaEngineBridge jitAvailable];
    NSString* vk = nil;
    const BOOL vkOK = [VIaDeviceInfo probeVulkanDriver:&vk];
    NSString* notLinked = @"Not part of this build yet: the engine (host/) is not linked into the app.";

    // The state of a layer that lives inside the engine is the state of the engine link; nothing here is guessed.
    const VIaStatus engineSt = linked ? VIaStatusOK : VIaStatusBad;
    VIaStatus cpuSt = !linked ? VIaStatusBad : (jit ? VIaStatusOK : VIaStatusWarn);
    NSString* cpuDetail = !linked ? notLinked
                          : jit   ? @"FEXCore translates x86-64 to ARM64 at run time; executable memory is available."
                                  : @"Engine is linked, but this process has no JIT: start it through a JIT-enabling tool.";
    const BOOL pad = GCController.controllers.count > 0;

    NSMutableArray<UIView*>* rows = [NSMutableArray new];
    [rows addObject:Layer(1, cpuSt, @"CPU: x86-64 to ARM64", cpuDetail)];
    [rows addObject:Layer(2, engineSt, @"Windows loader: PE images, imports, TLS, exceptions",
                          linked ? @"Maps the executable and its DLLs and resolves their imports." : notLinked)];
    [rows addObject:Layer(3, engineSt, @"Windows and GDK APIs: kernel32, XGameRuntime, DirectStorage, GameInput",
                          linked ? @"Implemented by the shim libraries and called through arm64 adapters." : notLinked)];
    [rows addObject:Layer(4, engineSt, @"Graphics: Direct3D 12 to Vulkan",
                          linked ? @"The D3D12 and DXGI objects of the title are backed by Vulkan." : notLinked)];
    [rows addObject:Layer(5, vkOK ? VIaStatusOK : VIaStatusWarn, @"Graphics: Vulkan to Metal (MoltenVK)", vk)];
    [rows addObject:Layer(6, [VIaShaders.shared state].state == via::app::OwnShaders::State::CannotMake ? VIaStatusBad : VIaStatusOK, @"Shaders: console GPU code to SPIR-V to Metal",
                          @"Made on this phone from the game's own files, by the translator's Python scripts and SPIRV-Cross.")];
    [rows addObject:Layer(7, linked ? VIaStatusOK : VIaStatusWarn, @"Audio: XAudio2 to Core Audio",
                          linked ? @"Plays through a Remote I/O unit." : @"The audio library is built; it is played only once the engine is linked.")];
    [rows addObject:Layer(8, linked ? VIaStatusOK : VIaStatusWarn, @"Input: touch pad and game controllers to XInput",
                          [NSString stringWithFormat:@"%@ %@", pad ? @"A physical controller is connected." : @"On-screen pad ready; no physical controller connected.",
                                                     linked ? @"" : @"The pad state is produced but nothing reads it until the engine is linked."])];

    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Translation layers" symbol:@"square.stack.3d.down.right.fill"];
    for (NSUInteger i = 0; i < rows.count; ++i) {
        if (i) [card.stack addArrangedSubview:[VIaRows separator]];
        [card.stack addArrangedSubview:rows[i]];
    }
    [c addArrangedSubview:card];

    // ---- components
    VIaCardView* lic = [[VIaCardView alloc] initWithTitle:@"Open-source components" symbol:@"doc.text.fill"];
    NSArray<NSArray<NSString*>*>* items = @[
        @[ @"FEXCore (x86-64 JIT)", @"MIT" ],
        @[ @"MoltenVK 1.4.2 (Vulkan on Metal)", @"Apache-2.0" ],
        @[ @"Vulkan-Headers 1.4.363", @"Apache-2.0 / MIT" ],
        @[ @"DirectX-Headers 1.618.2", @"MIT" ],
        @[ @"SPIRV-Cross", @"Apache-2.0" ],
        @[ @"SPIRV-Tools and SPIRV-Headers", @"Apache-2.0 / MIT" ],
        @[ @"Python 3.13", @"PSF-2.0" ],
        @[ @"bcdec", @"MIT / Unlicense" ],
        @[ @"D3D12 to Vulkan layer (from leonida)", @"GPL-3.0-or-later" ],
        @[ @"The app " VIA_APP_NAME " and its glue", @"GPL-3.0" ],
    ];
    for (NSArray<NSString*>* it in items) [lic.stack addArrangedSubview:[VIaRows key:it[0] value:it[1]]];
    [lic.stack addArrangedSubview:[VIaRows separator]];
    [lic.stack addArrangedSubview:[VIaRows caption:@"No game files, keys or third-party game content are included in this app. You import your own copy of the game."]];
    [c addArrangedSubview:lic];
}

@end
