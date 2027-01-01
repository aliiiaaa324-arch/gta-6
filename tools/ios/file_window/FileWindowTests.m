// Chooses a game in iOS's file window the way a person does, in each way VIaFilePicker (ios/App/UI/PickerFix.h) opens it.
#import <XCTest/XCTest.h>

@interface FileWindowTests : XCTestCase
@end

@implementation FileWindowTests {
    XCUIApplication* _app;
}

- (void)setUp { self.continueAfterFailure = NO; }

- (XCUIElement*)named:(NSString*)name {
    return [[_app descendantsMatchingType:XCUIElementTypeAny] matchingPredicate:[NSPredicate predicateWithFormat:@"label == %@ OR identifier == %@ OR label BEGINSWITH %@", name, name, [name stringByAppendingString:@","]]].firstMatch;
}

- (void)show:(NSString*)what {
    NSLog(@"== %@\n%@", what, _app.debugDescription);
    [[XCUIScreen mainScreen].screenshot.PNGRepresentation writeToFile:[NSString stringWithFormat:@"%@/%@.png", NSProcessInfo.processInfo.environment[@"SHOTS"] ?: @"/tmp", what] atomically:YES];
}

- (void)open:(NSString*)what way:(int)way {
    _app = [[XCUIApplication alloc] initWithBundleIdentifier:@"com.portbeta.app"];
    _app.launchArguments = @[ @"-via-open-picker", what, @"-via.pickerWayWhole", @(way).stringValue, @"-via.pickerWayFiles", @(way).stringValue, @"-via-sure", @"1" ];
    [_app launch];
    XCUIElement* ok = _app.alerts.buttons[@"OK"];
    if ([ok waitForExistenceWithTimeout:5]) [ok tap];
}

// To the folder "On My iPhone", wherever the window opened.
- (void)goToPhone {
    sleep(4);
    for (NSString* name in @[ @"Browse", @"Browse", @"On My iPhone" ]) {
        if ([self named:@"Pick me"].exists && [self named:@"Whole"].exists) return;
        XCUIElement* e = [self named:name];
        if (e.exists && e.hittable) [e tap];
        sleep(2);
    }
}

- (void)pressOpen:(NSString*)shot {
    [self show:shot];
    XCUIElement* open = _app.buttons[@"Open"].firstMatch;
    XCTAssertTrue([open waitForExistenceWithTimeout:5], @"no Open button");
    XCTAssertTrue(open.enabled, @"Open cannot be pressed");
    [open tap];
    sleep(14);
    [self show:[shot stringByAppendingString:@"-after"]];
    XCTAssertFalse(_app.buttons[@"Open"].firstMatch.exists, @"the window is still there");
    XCTAssertEqual(_app.state, XCUIApplicationStateRunningForeground);
}

- (void)file:(int)way {
    [self open:@"files" way:way];
    [self goToPhone];
    for (int i = 0; i < 30 && ![self named:@"Whole"].exists && ![self named:@"Whole.zip"].exists; ++i) sleep(1);  // a slow machine still loads the list
    XCUIElement* zip = [self named:@"Whole"].exists ? [self named:@"Whole"] : [self named:@"Whole.zip"];
    if (!zip.exists) [self show:@"no-zip"];
    [zip tap];
    sleep(1);
    [self pressOpen:[NSString stringWithFormat:@"40-window-files-way-%d", way + 1]];
}
- (void)testFilesInPlace { [self file:0]; }
- (void)testFilesCopied { [self file:1]; }

// The window opens where it was closed the last time, which may be the folder itself. With nothing ticked, Open takes the folder one is in.
- (void)folder:(int)way {
    [self open:@"folder" way:way];
    [self openFolderAs:[NSString stringWithFormat:@"41-window-folder-way-%d", way + 1]];
}

- (void)openFolderAs:(NSString*)shot {
    // Either the folder itself or the place it lies in: until one of them is there, a slow machine still loads the list.
    for (int i = 0; i < 20 && ![self named:@"shaders.rpf"].exists && ![self named:@"Whole.zip"].exists; ++i) sleep(1);
    if (![self named:@"shaders.rpf"].exists) {
        [self goToPhone];
        (void)[[self named:@"Pick me"] waitForExistenceWithTimeout:30];
        [[self named:@"Pick me"] tap];
        sleep(2);
    }
    [self pressOpen:shot];
}
// All of it, from the question on: the folder's line, the folder, Open. Nothing is ticked.
- (void)testFolderFromTheMenu {
    [self open:@"menu" way:0];
    XCUIElement* line = _app.buttons[@"The whole game folder"].firstMatch;
    XCTAssertTrue([line waitForExistenceWithTimeout:8], @"the question did not come");
    [self show:@"42-menu"];
    [line tap];
    [self openFolderAs:@"42-menu-folder"];
    XCTAssertTrue([self named:@"Game files: Found"].exists, @"the game was not found in the folder");
}
- (void)testMenuInArabic {
    _app = [[XCUIApplication alloc] initWithBundleIdentifier:@"com.portbeta.app"];
    _app.launchArguments = @[ @"-via-open-picker", @"menu", @"-AppleLanguages", @"(ar)" ];
    [_app launch];
    XCUIElement* line = _app.buttons[@"مجلد اللعبة كامل"].firstMatch;
    XCTAssertTrue([line waitForExistenceWithTimeout:15], @"the question is not in Arabic");
    [self show:@"44-menu-arabic"];
    [line tap];
    sleep(5);
    [self show:@"44-window-arabic"];
}

// What iOS offers for a folder that is held: for the pictures, nothing is checked.
- (void)testFolderHeld {
    [self open:@"folder" way:0];
    [self goToPhone];
    [[self named:@"Pick me"] pressForDuration:1.5];
    sleep(2);
    [self show:@"43-folder-held"];
}
- (void)testFolderInPlace { [self folder:0]; }
- (void)testFolderCopied { [self folder:1]; }
@end
