#pragma once
#include <TargetConditionals.h>
#if TARGET_OS_IOS
#include <atomic>
#include <chrono>
#include <cerrno>
#include <cstdint>
#include <thread>
// Conservative polling fallback for SDKs without os_sync_wait_on_address.
#define OS_SYNC_WAKE_BY_ADDRESS_NONE 0
#define OS_SYNC_WAIT_ON_ADDRESS_NONE 0
#define OS_CLOCK_MACH_ABSOLUTE_TIME 0
inline int os_sync_wake_by_address_any(void*, size_t, int) { return 0; }
inline int os_sync_wait_on_address_with_timeout(void* p, uint64_t seen, size_t size, int, int, uint64_t ns) {
 if(size != sizeof(uint32_t)) { errno=EINVAL; return -1; }
 auto* w=static_cast<std::atomic<uint32_t>*>(p);
 auto start=std::chrono::steady_clock::now();
 while(w->load()==seen) {
  if(ns!=UINT64_MAX && static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count())>=ns) {errno=ETIMEDOUT;return -1;}
  std::this_thread::sleep_for(std::chrono::microseconds(100));
 }
 return 0;
}
inline int os_sync_wait_on_address(void* p,uint64_t seen,size_t size,int flags) {return os_sync_wait_on_address_with_timeout(p,seen,size,flags,0,UINT64_MAX);}
#else
#include <os/os_sync_wait_on_address.h>
#endif
