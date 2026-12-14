#pragma once
#include <string>

// The two directories an Android host must hand the library once, from
// Context.getFilesDir() and Context.getCacheDir() (the JNI entry point does
// this before it builds the first HarnessConfig). Android has no exe folder,
// so these are what SystemUtil answers for GetExeDir() and what a caller may
// use for scratch space.
namespace projv {
namespace android {

void setHostDirs(const std::string& filesDir, const std::string& cacheDir);
std::string filesDir();
std::string cacheDir();

} // namespace android
} // namespace projv
