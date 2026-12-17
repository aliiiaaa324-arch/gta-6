#import "DeviceFacts.h"

#import "DeviceInfo.h"

namespace via::app {

std::string std_of(NSString* s) { return s ? std::string(s.UTF8String ?: "") : std::string(); }
NSString* ns_of(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

std::vector<EntitlementFact> signing_facts_of_this_install() {
    NSMutableArray<NSString*>* keys = [NSMutableArray new];
    for (const std::string& k : wanted_entitlements()) [keys addObject:ns_of(k)];
    NSDictionary<NSString*, NSNumber*>* sig = nil;
    NSDictionary<NSString*, NSNumber*>* prof = nil;
    [VIaDeviceInfo readEntitlements:keys signature:&sig profile:&prof];
    std::vector<EntitlementFact> out;
    for (const std::string& k : wanted_entitlements()) {
        NSNumber* a = sig[ns_of(k)];
        NSNumber* b = prof[ns_of(k)];
        out.push_back({k, a ? (a.boolValue ? Tri::Yes : Tri::No) : Tri::Unknown, b ? (b.boolValue ? Tri::Yes : Tri::No) : Tri::Unknown});
    }
    return out;
}

PhoneMatch this_phone() { return classify_phone(std_of([VIaDeviceInfo modelIdentifier])); }

uint64_t may_hold_bytes() {
    if ([VIaDeviceInfo isSimulator]) return 0;
    const uint64_t more = [VIaDeviceInfo availableMemory];
    return more ? [VIaDeviceInfo residentMemory] + more : 0;
}

NSString* self_test_result_line(NSString* report) {
    NSString* found = nil;
    for (NSString* line in [report componentsSeparatedByString:@"\n"])
        if ([line hasPrefix:@"result: "]) found = [line substringFromIndex:8];
    return found;
}

bool self_test_passed(NSString* report) {
    NSString* r = self_test_result_line(report);
    return r != nil && [r containsString:@" passed, 0 failed"] && ![r hasPrefix:@"0 passed"];
}

}  // namespace via::app
