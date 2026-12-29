#import "Saves.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "LogBuffer.h"

NSNotificationName const VIaSavesDidChange = @"VIaSavesDidChange";
static NSString* const kInUse = @"via.saves";
static NSString* const kFirst = @"saves";  // host/src/main.cpp has it as the usual one

@implementation VIaSaveProfile
- (instancetype)initWithFolder:(NSString*)folder {
    if (!(self = [super init])) return nil;
    _folder = folder;
    NSString* own = folder.lastPathComponent;
    _name = [own isEqualToString:kFirst] ? @"My saves" : [@"Profile " stringByAppendingString:[own substringFromIndex:kFirst.length + 1]];
    for (NSURL* f in [NSFileManager.defaultManager enumeratorAtURL:[NSURL fileURLWithPath:folder]
                                        includingPropertiesForKeys:@[ NSURLIsRegularFileKey, NSURLFileSizeKey, NSURLContentModificationDateKey ] options:0 errorHandler:nil]) {
        NSDictionary* v = [f resourceValuesForKeys:@[ NSURLIsRegularFileKey, NSURLFileSizeKey, NSURLContentModificationDateKey ] error:nil];
        if (![v[NSURLIsRegularFileKey] boolValue]) continue;
        ++_files;
        _bytes += [v[NSURLFileSizeKey] unsignedLongLongValue];
        NSDate* at = v[NSURLContentModificationDateKey];
        if (!_last || [at compare:_last] == NSOrderedDescending) _last = at;
    }
    return self;
}
@end

@interface VIaSaves () <UIDocumentPickerDelegate>
@end

@implementation VIaSaves

+ (NSString*)home {
    return [NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:@"PortBeta/run"];
}

+ (BOOL)isProfile:(NSString*)name {
    if ([name isEqualToString:kFirst]) return YES;
    return [name hasPrefix:@"saves-"] && [name substringFromIndex:6].integerValue > 1;
}

+ (NSString*)make:(NSString*)name {
    NSString* path = [[self home] stringByAppendingPathComponent:name];
    NSError* error = nil;
    if (![NSFileManager.defaultManager createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil error:&error]) [VIaLog error:@"Saves: %@", error.localizedDescription];
    return path;
}

+ (NSArray<VIaSaveProfile*>*)profiles {
    [self make:kFirst];
    NSMutableArray<VIaSaveProfile*>* all = [NSMutableArray new];
    NSArray<NSString*>* names = [[NSFileManager.defaultManager contentsOfDirectoryAtPath:[self home] error:nil] sortedArrayUsingComparator:^(NSString* a, NSString* b) { return [a compare:b options:NSNumericSearch]; }];
    for (NSString* name in names)
        if ([self isProfile:name]) [all addObject:[[VIaSaveProfile alloc] initWithFolder:[[self home] stringByAppendingPathComponent:name]]];
    return all;
}

+ (VIaSaveProfile*)inUse {
    NSString* name = [NSUserDefaults.standardUserDefaults stringForKey:kInUse];
    BOOL folder = NO;
    if (!name || ![self isProfile:name] || ![NSFileManager.defaultManager fileExistsAtPath:[[self home] stringByAppendingPathComponent:name] isDirectory:&folder] || !folder) name = kFirst;
    return [[VIaSaveProfile alloc] initWithFolder:[self make:name]];
}

+ (void)useFolder:(NSString*)folder {
    [NSUserDefaults.standardUserDefaults setObject:folder.lastPathComponent forKey:kInUse];
    [NSNotificationCenter.defaultCenter postNotificationName:VIaSavesDidChange object:nil];
}
+ (void)use:(VIaSaveProfile*)profile { [self useFolder:profile.folder]; }

+ (NSString*)freeName {
    for (int n = 2;; ++n) {
        NSString* name = [NSString stringWithFormat:@"saves-%d", n];
        if (![NSFileManager.defaultManager fileExistsAtPath:[[self home] stringByAppendingPathComponent:name]]) return name;
    }
}
+ (void)add { [self useFolder:[self make:[self freeName]]]; }

+ (void)tell:(NSString*)title text:(NSString*)text from:(UIViewController*)page {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:title message:text preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [page presentViewController:a animated:YES completion:nil];
}

+ (void)remove:(VIaSaveProfile*)profile from:(UIViewController*)page {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:[NSString stringWithFormat:@"Delete “%@”?", profile.name]
                                                               message:@"Its saved games are gone then. Save a copy first if you may want them back." preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Delete" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        NSError* error = nil;
        if (![NSFileManager.defaultManager removeItemAtPath:profile.folder error:&error]) [self tell:@"Could not delete it" text:error.localizedDescription from:page];
        [NSNotificationCenter.defaultCenter postNotificationName:VIaSavesDidChange object:nil];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [page presentViewController:a animated:YES completion:nil];
}

+ (void)share:(VIaSaveProfile*)profile from:(UIViewController*)page {
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        __block NSURL* copy = nil;
        NSError* error = nil;
        // Reading a folder "for uploading" gives it as a ZIP, for as long as the block runs.
        [[NSFileCoordinator new] coordinateReadingItemAtURL:[NSURL fileURLWithPath:profile.folder] options:NSFileCoordinatorReadingForUploading error:&error byAccessor:^(NSURL* zip) {
            NSURL* to = [NSURL fileURLWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:[profile.name stringByAppendingString:@".zip"]]];
            [NSFileManager.defaultManager removeItemAtURL:to error:nil];
            if ([NSFileManager.defaultManager copyItemAtURL:zip toURL:to error:nil]) copy = to;
        }];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (!copy) return [self tell:@"Could not make a copy" text:error.localizedDescription ?: @"The files could not be read." from:page];
            UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[ copy ] applicationActivities:nil];
            a.popoverPresentationController.sourceView = page.view;
            [page presentViewController:a animated:YES completion:nil];
        });
    });
}

+ (void)bringFrom:(UIViewController*)page {
    static VIaSaves* taker;  // the picker does not hold it
    taker = [VIaSaves new];
    UIDocumentPickerViewController* p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[ UTTypeFolder ]];
    p.delegate = taker;
    [page presentViewController:p animated:YES completion:nil];
}

- (void)documentPicker:(UIDocumentPickerViewController*)p didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    NSURL* from = urls.firstObject;
    if (!from) return;
    NSString* to = [[VIaSaves home] stringByAppendingPathComponent:[VIaSaves freeName]];
    const BOOL open = [from startAccessingSecurityScopedResource];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSError* error = nil;
        const BOOL done = [NSFileManager.defaultManager copyItemAtURL:from toURL:[NSURL fileURLWithPath:to] error:&error];
        if (open) [from stopAccessingSecurityScopedResource];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (done) return [VIaSaves useFolder:to];
            [NSFileManager.defaultManager removeItemAtPath:to error:nil];
            [VIaLog error:@"The saves were not copied: %@", error.localizedDescription];
        });
    });
}
@end
