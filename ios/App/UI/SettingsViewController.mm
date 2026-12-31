#import "SettingsViewController.h"

#import "Components.h"
#import "Console.h"
#import "DeveloperMode.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "FrameTestScreen.h"
#import "Game.h"
#import "OptionRows.h"
#import "PadHub.h"
#import "RootViewController.h"
#import "Saves.h"
#import "Settings.h"
#import "Setup.h"
#import "ShaderCard.h"
#import "Shaders.h"

#include "RunLog.h"

using via::app::Check;
using via::app::ns_of;
using via::app::Option;
using via::app::Preset;

static CGFloat U(CGFloat n) { return n * VIaTheme.unit; }

static const via::app::ValueOf kChosen = [](const std::string& key) { return [VIaSettings.shared valueOf:key]; };

UIView* VIaProgrammingMenuChoice(BOOL hint) {
    UISegmentedControl* choice = [VIaRows choice:@[ @"Shown", @"Button", @"Hidden" ] selected:VIaConsole.state changed:^(NSInteger i) {
        VIaConsole.state = static_cast<VIaConsoleState>(i);
    }];
    choice.accessibilityIdentifier = @"console-state";
    if (!hint) return choice;
    UIStackView* v = [[UIStackView alloc] initWithArrangedSubviews:@[
        choice, [VIaRows caption:@"The list of every error and warning over every page, the game included. Button leaves a small round button with the number of errors. Hidden takes the Code "
                                 @"page away as well; Settings brings both back."]
    ]];
    v.axis = UILayoutConstraintAxisVertical;
    v.spacing = 8;
    return v;
}

@implementation VIaSettingsViewController {
    NSDictionary<NSString*, NSNumber*>* _sizes;  // of what is in Storage, counted off the main thread
    BOOL _counting;
    NSString* _search;
    NSArray<UIView*>* _found;    // the rows of Advanced and
    NSArray<NSString*>* _words;  // what they are found by
}

- (void)viewDidLoad {
    [super viewDidLoad];
    for (NSNotificationName name in @[ VIaSettingsDidChange, VIaConsoleDidChange, VIaSavesDidChange, VIaSetupDidChange, VIaFrameTestDidChange ])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(lookNow) name:name object:nil];
}

- (NSArray<NSString*>*)sections {
    NSArray* all = @[ @"Performance", @"Display", @"Saves", @"Graphics", @"Advanced", @"Controls", @"Game files", @"Storage" ];
    return [VIaDeveloperMode isDeveloperBuild] ? [all arrayByAddingObject:@"Developer"] : all;
}

- (NSString*)watched {
    NSMutableString* s = [NSMutableString stringWithFormat:@"%@|%ld|%@|%d|%@", self.sectionName, (long)VIaConsole.state, [VIaSaves inUse].folder, VIaGame.shared.playing, _sizes];
    for (const Option& o : via::app::options()) [s appendFormat:@"|%@", ns_of(kChosen(o.key))];
    [s appendFormat:@"|%@", ns_of(via::app::words_of([VIaSettings.shared changesAfterBadEnd]))];
    if ([self.sectionName isEqualToString:@"Performance"]) [s appendFormat:@"|%@", [VIaFrameTest state]];
    if ([self.sectionName isEqualToString:@"Saves"]) [s appendFormat:@"|%lu", (unsigned long)[VIaSaves profiles].count];
    if ([self.sectionName isEqualToString:@"Game files"]) {
        [s appendFormat:@"|%@|%llu|%lu", VIaGame.shared.name, VIaGame.shared.storedBytes, (unsigned long)[VIaGame.shared unfinishedUnpacks].count];
        for (const Check& c : [VIaSetup.shared checks]) [s appendFormat:@"|%d", static_cast<int>(c.state)];
        [s appendFormat:@"|%d%d%d%zu", [VIaShaderCard needed], VIaShaders.shared.paused, VIaGame.shared.files.whole(), VIaGame.shared.files.faults.size()];
    }
    return s;
}

// The three presets, and beside them what the one in use means.
- (UIView*)presets {
    NSMutableArray<NSString*>* names = [NSMutableArray new];
    for (const Preset& p : via::app::presets()) [names addObject:ns_of(p.name)];
    const Preset* used = via::app::preset_in_use(kChosen);
    const bool boost = kChosen("boost") == "on";
    VIaPills* pills = [VIaPills new];
    pills.onTrack = YES;
    pills.names = names;
    pills.chosen = used && !boost ? used - via::app::presets().data() : -1;
    pills.tapped = ^(NSInteger i) { [VIaSettings.shared usePreset:via::app::presets()[static_cast<size_t>(i)]]; };
    [pills setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UILabel* text = [VIaRows caption:boost ? @"FPS Boost is on. A preset turns it off." : used ? ns_of(used->hint) : @"Your own mixture. A preset replaces it."];
    text.numberOfLines = 2;
    text.adjustsFontSizeToFitWidth = YES;
    text.minimumScaleFactor = 0.8;
    [text setContentCompressionResistancePriority:UILayoutPriorityDefaultLow forAxis:UILayoutConstraintAxisHorizontal];
    UIStackView* row = [[UIStackView alloc] initWithArrangedSubviews:@[ pills, text ]];
    row.spacing = U(14);
    row.alignment = UIStackViewAlignmentCenter;
    return row;
}

- (void)rebuild {
    [self resetContentUnder:[self presets] end:nil];
    NSString* now = self.sectionName;
    if ([now isEqualToString:@"Saves"]) return [self showSaves];
    if ([now isEqualToString:@"Controls"]) return [self showControls];
    if ([now isEqualToString:@"Game files"]) return [self showGameFiles];
    if ([now isEqualToString:@"Storage"]) return [self showStorage];
    const BOOL boost = kChosen("boost") == "on";
    const via::app::Changes changes = [VIaSettings.shared changesAfterBadEnd];
    if (!changes.empty())
        [self addRows:@[ [VIaRows row:@"Changed after a game that ended badly" detail:ns_of(via::app::words_of(changes)) end:[VIaRows button:@"Use mine" tapped:^(UIView*) { [VIaSettings.shared forgetBadEnds]; }]] ]];
    if ([now isEqualToString:@"Performance"]) [self addRows:@[ [VIaFrameTest rowOn:self] ]];
    NSMutableArray<UIView*>* rows = [NSMutableArray new];
    NSMutableArray<NSString*>* words = [NSMutableArray new];
    for (const Option& o : via::app::options()) {
        if (o.group != via::app::std_of(now) || (o.developer && ![VIaDeveloperMode isDeveloperBuild])) continue;
        UIView* row = VIaOptionRow(o, YES);
        const bool changed = std::any_of(changes.begin(), changes.end(), [&](const auto& c) { return c.first == o.key; });
        if (changed || (boost && o.group == "Performance" && o.key != "boost")) {
            row.alpha = 0.4;
            row.userInteractionEnabled = NO;
        }
        [rows addObject:row];
        [words addObject:ns_of(o.title + " " + o.hint + " " + o.variable)];
    }
    const BOOL advanced = [now isEqualToString:@"Advanced"];
    if (advanced) [self.content addArrangedSubview:[self searchField]];
    if ([now isEqualToString:@"Developer"]) [rows addObject:[VIaRows row:@"Programming menu" detail:@"The errors over every page, and the Code page." end:[VIaRows button:@[ @"Shown", @"Button", @"Hidden" ][static_cast<NSUInteger>(VIaConsole.state)]
        values:@[ @"Shown", @"Button", @"Hidden" ] selected:VIaConsole.state changed:^(NSInteger i) { VIaConsole.state = static_cast<VIaConsoleState>(i); }]]];
    _found = [self addRows:rows];
    _words = words;
    if (advanced) [self filter];
    if ([now isEqualToString:@"Performance"])
        [self.content addArrangedSubview:[VIaRows caption:@"A running game takes most of these at once. The pace and the sizes of pictures, menus and textures count from its next start. No phone has been measured with the game yet."]];
}

#pragma mark - Advanced

- (UIView*)searchField {
    UITextField* t = [UITextField new];
    t.text = _search;
    t.attributedPlaceholder = [[NSAttributedString alloc] initWithString:@"Search these" attributes:@{NSForegroundColorAttributeName : VIaTheme.textSecondary}];
    t.font = [VIaTheme font:U(14.5) weight:UIFontWeightRegular];
    t.textColor = VIaTheme.textPrimary;
    t.clearButtonMode = UITextFieldViewModeAlways;
    t.autocorrectionType = UITextAutocorrectionTypeNo;
    t.returnKeyType = UIReturnKeyDone;
    UIImageView* glass = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:@"magnifyingglass"]];
    glass.tintColor = VIaTheme.textSecondary;
    glass.contentMode = UIViewContentModeCenter;
    UIView* side = [[UIView alloc] initWithFrame:CGRectMake(0, 0, U(38), U(20))];  // a picture alone would be as wide as itself
    glass.frame = side.bounds;
    [side addSubview:glass];
    t.leftView = side;
    t.leftViewMode = UITextFieldViewModeAlways;
    t.backgroundColor = VIaTheme.card;
    t.layer.cornerRadius = U(12);
    [t.heightAnchor constraintEqualToConstant:U(36)].active = YES;
    __weak VIaSettingsViewController* weak = self;
    [t addAction:[UIAction actionWithHandler:^(UIAction* a) { [weak searchFor:((UITextField*)a.sender).text]; }] forControlEvents:UIControlEventEditingChanged];
    [t addAction:[UIAction actionWithHandler:^(UIAction* a) { [(UITextField*)a.sender resignFirstResponder]; }] forControlEvents:UIControlEventEditingDidEndOnExit];
    return t;
}
- (void)searchFor:(NSString*)text {
    _search = [text copy];
    [self filter];
}
- (void)filter {
    [_found enumerateObjectsUsingBlock:^(UIView* v, NSUInteger i, BOOL*) { v.hidden = self->_search.length && ![self->_words[i] localizedCaseInsensitiveContainsString:self->_search]; }];
}

#pragma mark - Saves

- (void)showSaves {
    __weak VIaSettingsViewController* weak = self;
    VIaSaveProfile* used = [VIaSaves inUse];
    NSMutableArray<UIView*>* rows = [NSMutableArray arrayWithObject:[VIaRows row:[@"Next game · " stringByAppendingString:used.name]
                                                                              detail:@"Each profile keeps its own progress." end:[VIaRows button:@"New" tapped:^(UIView*) { [VIaSaves add]; }]]];
    NSDateFormatter* at = [NSDateFormatter new];
    at.dateStyle = NSDateFormatterMediumStyle;
    at.timeStyle = NSDateFormatterShortStyle;
    for (VIaSaveProfile* p in [VIaSaves profiles]) {
        NSString* what = p.files ? [NSString stringWithFormat:@"%@, saved %@", [VIaTheme formatBytes:p.bytes], [at stringFromDate:p.last]] : @"Nothing saved yet.";
        const BOOL on = [p.folder.lastPathComponent isEqualToString:used.folder.lastPathComponent];
        UIView* end = on ? [VIaRows label:@"Selected" size:U(12.8) weight:UIFontWeightSemibold color:VIaTheme.accentB] : [VIaRows button:@"Use" tapped:^(UIView*) { [VIaSaves use:p]; }];
        [rows addObject:[VIaRows row:p.name detail:what end:end]];
    }
    [rows addObject:[VIaRows row:@"Keep a copy" detail:@"The selected profile as a ZIP, for Files or another phone." end:[VIaRows button:@"Export" tapped:^(UIView*) {
        if (weak) [VIaSaves share:[VIaSaves inUse] from:weak];
    }]]];
    [rows addObject:[VIaRows row:@"Bring saves" detail:@"A folder of saves becomes a new profile." end:[VIaRows button:@"Import" tapped:^(UIView*) {
        if (weak) [VIaSaves bringFrom:weak];
    }]]];
    VIaButton* remove = [VIaButton buttonWithTitle:@"Delete" symbol:nil style:VIaButtonStyleDestructive tapped:^(UIView*) {
        if (weak) [VIaSaves remove:[VIaSaves inUse] from:weak];
    }];
    remove.enabled = used.files > 0 || ![used.name isEqualToString:@"My saves"];
    [rows addObject:[VIaRows row:@"Delete the selected profile" detail:nil end:remove]];
    if (VIaGame.shared.playing)
        for (UIView* r in rows) r.userInteractionEnabled = NO;
    [self addRows:rows];
}

#pragma mark - Controls

- (void)showControls {
    __weak VIaSettingsViewController* weak = self;
    VIaSettings* s = VIaSettings.shared;
    NSString* pad = VIaPadHub.shared.primary.name;
    [self addRows:@[
        [VIaRows toggle:@"On-screen buttons" detail:@"They make way when a controller connects." on:s.touchControlsEnabled changed:^(BOOL on) { VIaSettings.shared.touchControlsEnabled = on; }],
        [VIaRows row:@"Size and place" detail:@"Make every button larger or smaller, move it, hide it, change what it presses." end:[VIaRows button:@"Edit" tapped:^(UIView*) {
            [[VIaRootViewController over:weak] editButtons];
        }]],
        [VIaRows row:@"Everything else about them" detail:@"Opacity, camera speed, vibration." end:[VIaRows button:@"Open" tapped:^(UIView*) {
            [[VIaRootViewController over:weak] openControls:@"On-screen"];
        }]],
        [VIaRows row:pad ?: @"Controller" detail:pad ? @"Connected. Test it and see what each button does." : @"DualSense, DualShock 4, Xbox: none is connected." end:[VIaRows button:@"Open" tapped:^(UIView*) {
            [[VIaRootViewController over:weak] openControls:@"Controller"];
        }]],
        VIaOptionRow(via::app::option("vibration"), YES),
    ]];
}

#pragma mark - Game files

- (void)showGameFiles {
    __weak VIaSettingsViewController* weak = self;
    VIaGame* game = VIaGame.shared;
    const std::vector<Check> checks = [VIaSetup.shared checks];
    const Check* found = via::app::find_check(checks, "game");
    NSMutableArray<UIView*>* rows = [NSMutableArray new];
    UIView* (^add)(NSString*) = ^UIView*(NSString* name) {
        return [VIaRows button:name tapped:^(UIView*) {
            if (weak) [VIaSetup.shared fix:Check::Fix::AddGame from:weak];
        }];
    };
    UIView* (^data)(void) = ^UIView* {
        return [VIaRows button:@"Add data" tapped:^(UIView*) {
            if (weak) [VIaGame.shared addFilesFrom:weak done:^(BOOL) { [weak rebuild]; }];
        }];
    };
    UIView* archive = [VIaRows button:@"Add ZIP" tapped:^(UIView*) {
        if (weak) [VIaGame.shared addArchiveFrom:weak done:^(BOOL) { [weak rebuild]; }];
    }];
    if (game.name) {
        NSString* place = !game.unpacked ? @"Read where it is, in the Files app."
                          : game.storedBytes ? [NSString stringWithFormat:@"Unpacked into this app, %@.", [VIaTheme formatBytes:game.storedBytes]] : @"Unpacked into this app.";
        [rows addObject:[VIaRows row:game.name detail:found ? [ns_of(found->detail) stringByAppendingFormat:@"\n%@", place] : place end:add(@"Change")]];
        if (const Check* missing = via::app::find_check(checks, "missing")) [rows addObject:[VIaRows row:ns_of(missing->title) detail:ns_of(missing->detail) end:data()]];
        if (const Check* files = via::app::find_check(checks, "files")) [rows addObject:[VIaRows row:ns_of(files->title) detail:ns_of(via::app::faults_text(game.files, 12)) end:data()]];
        else if (game.files.whole()) [rows addObject:[VIaRows row:@"All files are right" detail:[NSString stringWithFormat:@"The %d data files are there, in their full size and in their places.", game.files.files] end:nil]];
        [rows addObject:[VIaRows row:@"Data files" detail:@"An .rpf, the .exe or a folder of them. Now one, later the next." end:data()]];
        [rows addObject:[VIaRows row:@"ZIP or RAR" detail:@"Unpacked into this game, or as another one." end:archive]];
        if (const Check* unpack = via::app::find_check(checks, "unpack"))
            [rows addObject:[VIaRows row:ns_of(unpack->title) detail:ns_of(unpack->detail) end:[VIaRows button:@"Continue" tapped:^(UIView*) {
                if (weak) [VIaSetup.shared fix:Check::Fix::FinishUnpacking from:weak];
            }]]];
        const BOOL making = [VIaShaderCard needed];
        if (making) [self.content addArrangedSubview:[VIaShaderCard new]];
        for (const char* key : {"shaders", "textures"})
            if (const Check* c = making ? nullptr : via::app::find_check(checks, key)) {
                const Check::Fix fix = c->fix;
                UIView* end = fix == Check::Fix::None ? nil : [VIaRows button:ns_of(c->button) tapped:^(UIView*) {
                    if (weak) [VIaSetup.shared fix:fix from:weak];
                }];
                [rows addObject:[VIaRows row:ns_of(c->title) detail:ns_of(c->detail) end:end]];
            }
        [rows addObject:[VIaRows row:@"Look again" detail:@"After files were added in the Files app." end:[VIaRows button:@"Check" tapped:^(UIView*) {
            [VIaSetup.shared readAgain];
            [weak rebuild];
        }]]];
        [rows addObject:[VIaRows row:@"Take it out of the app" detail:game.unpacked ? @"Deletes what was unpacked. Your archive stays." : @"Your folder stays as it is." end:
            [VIaButton buttonWithTitle:@"Remove" symbol:nil style:VIaButtonStyleDestructive tapped:^(UIView*) {
                if (weak) [VIaGame.shared removeFrom:weak];
            }]]];
    } else {
        [rows addObject:[VIaRows row:@"No game yet" detail:@"Choose the folder of your own copy, or add it below." end:add(@"Select")]];
        [rows addObject:[VIaRows row:@"Data files" detail:@"An .rpf, the .exe or a folder of them. Begin with the ones you have, the rest can follow." end:data()]];
        [rows addObject:[VIaRows row:@"ZIP or RAR" detail:@"Unpacked into this app." end:archive]];
    }
    NSArray<NSDictionary<NSString*, NSString*>*>* unfinished = [game unfinishedUnpacks];
    for (NSDictionary<NSString*, NSString*>* u in unfinished)
        [rows addObject:[VIaRows row:[NSString stringWithFormat:@"“%@” is not unpacked completely", u[@"folder"]]
                              detail:u[@"archive"].length ? [NSString stringWithFormat:@"Add “%@” again, with all its parts, and it goes on where it stopped.", u[@"archive"]] : @"Add the archive again."
                                 end:add(@"Add")]];
    if (unfinished.count)
        [rows addObject:[VIaRows row:@"Unfinished files" detail:@"They take up room." end:[VIaButton buttonWithTitle:@"Delete" symbol:nil style:VIaButtonStyleDestructive tapped:^(UIView*) {
            if (weak) [VIaGame.shared deleteUnfinishedFrom:weak];
        }]]];
    if (game.playing) {  // its files are in use
        for (UIView* r in rows) r.userInteractionEnabled = NO;
        [rows insertObject:[VIaRows row:@"The game is running" detail:@"Its files can be changed after the app was closed and opened again." end:nil] atIndex:0];
    }
    [self addRows:rows];
    [self.content addArrangedSubview:[VIaRows caption:@"A folder stays where it is and is only read; a ZIP, a RAR or single files go into this app's storage. The app does not download games and does not open protected archives."]];
}

#pragma mark - Storage

static NSString* Under(NSSearchPathDirectory where, NSString* name) {
    return [[NSSearchPathForDirectoriesInDomains(where, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"PortBeta"] stringByAppendingPathComponent:name];
}
static NSArray<NSString*>* CompiledFolders() { return @[ Under(NSCachesDirectory, @"pipeline_cache"), Under(NSCachesDirectory, @"metal_archive") ]; }

static uint64_t SizeOf(NSString* folder) {
    uint64_t n = 0;
    for (NSURL* f in [NSFileManager.defaultManager enumeratorAtURL:[NSURL fileURLWithPath:folder] includingPropertiesForKeys:@[ NSURLTotalFileAllocatedSizeKey ] options:0 errorHandler:nil]) {
        NSNumber* size = nil;
        if ([f getResourceValue:&size forKey:NSURLTotalFileAllocatedSizeKey error:nil]) n += size.unsignedLongLongValue;
    }
    return n;
}

- (void)count {
    if (_counting) return;
    _counting = YES;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        uint64_t compiled = 0;
        for (NSString* f in CompiledFolders()) compiled += SizeOf(f);
        NSDictionary* sizes = @{@"shaders" : @(SizeOf(Under(NSApplicationSupportDirectory, @"shaders"))), @"compiled" : @(compiled),
                                @"memory" : @(SizeOf(Under(NSCachesDirectory, @"title_memory"))), @"log" : @(SizeOf(Under(NSCachesDirectory, @"engine-log")))};
        dispatch_async(dispatch_get_main_queue(), ^{
            self->_counting = NO;
            self->_sizes = sizes;
            [self lookNow];
        });
    });
}

- (void)ask:(NSString*)title text:(NSString*)text then:(void (^)(void))act {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:title message:text preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Delete" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        act();
        [self count];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)showStorage {
    [self count];
    __weak VIaSettingsViewController* weak = self;
    const BOOL busy = VIaGame.shared.playing;
    UIView* (^row)(NSString*, NSString*, NSString*, void (^)(void)) = ^UIView*(NSString* key, NSString* title, NSString* what, void (^act)(void)) {
        NSNumber* n = [self->_sizes objectForKey:key];
        NSString* size = n ? [VIaTheme formatBytes:n.unsignedLongLongValue] : @"…";
        VIaButton* b = [VIaButton buttonWithTitle:@"Delete" symbol:nil style:VIaButtonStyleDestructive tapped:^(UIView*) {
            [weak ask:[NSString stringWithFormat:@"Delete “%@”?", title] text:what then:act];
        }];
        b.enabled = !busy && n.unsignedLongLongValue > 0;
        return [VIaRows row:[NSString stringWithFormat:@"%@ · %@", title, size] detail:what end:b];
    };
    NSMutableArray<UIView*>* rows = [NSMutableArray arrayWithObject:[VIaRows row:[NSString stringWithFormat:@"Free · %@", [VIaTheme formatBytes:[VIaDeviceInfo freeDiskBytes]]]
        detail:@"With 11 GiB free the game's memory lies in a file while you play, and iOS is less likely to close the app." end:nil]];
    if (VIaGame.shared.unpacked)
        [rows addObject:[VIaRows row:[NSString stringWithFormat:@"Unpacked game · %@", [VIaTheme formatBytes:VIaGame.shared.storedBytes]] detail:VIaGame.shared.name end:
            [VIaButton buttonWithTitle:@"Remove" symbol:nil style:VIaButtonStyleDestructive tapped:^(UIView*) {
                if (weak) [VIaGame.shared removeFrom:weak];
            }]]];
    [rows addObject:row(@"shaders", @"Shaders", @"Made on this phone from the game's files. The app makes them again, which takes a while.", ^{ [VIaShaders.shared deleteAll]; })];
    [rows addObject:row(@"compiled", @"Compiled for this GPU", @"The next run is slow like the first.", ^{
        for (NSString* f in CompiledFolders()) [NSFileManager.defaultManager removeItemAtPath:f error:nil];
    })];
    [rows addObject:row(@"memory", @"The game's memory file", @"Left by the last run. The next one makes it again.", ^{ [NSFileManager.defaultManager removeItemAtPath:Under(NSCachesDirectory, @"title_memory") error:nil]; })];
    NSString* log = ns_of(via::app::run_log_path([VIaEngineBridge runLogDirectory].fileSystemRepresentation));
    if ([NSFileManager.defaultManager fileExistsAtPath:log])
        [rows addObject:[VIaRows row:[NSString stringWithFormat:@"Log · %@", _sizes ? [VIaTheme formatBytes:_sizes[@"log"].unsignedLongLongValue] : @"…"] detail:@"What the engine wrote in the last two runs." end:[VIaRows button:@"Share" tapped:^(UIView* b) {
            [weak share:[NSURL fileURLWithPath:log] from:b];
        }]]];
    [self addRows:rows];
}

@end
