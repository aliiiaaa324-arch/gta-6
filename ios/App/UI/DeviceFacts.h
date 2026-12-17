#pragma once

// Readings of this phone and this install that the Device tab and the developer suite both need, so the two cannot disagree.

#import <Foundation/Foundation.h>

#include <string>
#include <vector>

#include "SigningInfo.h"
#include "TargetPhones.h"

NS_ASSUME_NONNULL_BEGIN

namespace via::app {

// NSString -> std::string (empty for nil) and back (empty for text that is not UTF-8).
std::string std_of(NSString* _Nullable s);
NSString* ns_of(const std::string& s);

// What this install's signature and embedded profile say about each entitlement the port asks for (SigningInfo.h).
std::vector<EntitlementFact> signing_facts_of_this_install();

// This phone, named from its machine identifier (TargetPhones.h).
PhoneMatch this_phone();

// What iOS lets this app hold in total: what it holds now plus what it may still allocate. 0 when it is not known (the Simulator
// reports the Mac's figures, and iOS may not answer).
uint64_t may_hold_bytes();

// The line of an engine self-test report that says how it ended ("13 passed, 0 failed, 0 skipped", or why the engine did not
// start); nil when the report has none.
NSString* _Nullable self_test_result_line(NSString* report);
// Whether that line says every case passed and at least one ran.
bool self_test_passed(NSString* report);

}  // namespace via::app

NS_ASSUME_NONNULL_END
