# proJV for Android -- the NDK build of `proJV_lib`

For Android the engine is a **static library only** (`proJV_lib`): no TUI, no
studio, no tests -- the host app is a separate project that adds its own JNI glue
and UI. This folder is the CMake entry that builds that library with the NDK.

```bash
# from the repo root; needs an NDK (ANDROID_NDK_HOME) and ninja
./scripts/build_android.sh                 # arm64-v8a + x86_64
ABIS=arm64-v8a ./scripts/build_android.sh  # one ABI
# Windows: scripts\build_android.bat
```

Output: `build-android/<abi>/projv/libproJV_lib.a` (plus `SQLiteCpp/libSQLiteCpp.a`,
`SQLiteCpp/sqlite3/libsqlite3.a` and `curl/lib/libcurl.a` next to it in the build tree).

## TLS

libcurl comes from the vendored copy (`projv_harness/external/curl-8.21.0`) and is
built **without a TLS backend by default** -- enough to compile and link, and to
talk plain HTTP. An app that needs HTTPS (the DeepSeek API does) builds with
mbedTLS, the TLS stack the NDK can build with nothing else installed:

```bash
PROJV_ANDROID_TLS=1 MBEDTLS_ROOT=/path/to/mbedtls-3.6.2 ./scripts/build_android.sh
```

then ships the platform's CA bundle and points curl at it. Two facts that cost a
debugging session each:

- mbedTLS has **no built-in CA store**: without `CURLOPT_CAINFO` every HTTPS call
  fails certificate verification;
- curl 8.21 does **not** read `CURL_CA_BUNDLE` from the environment on Android:
  the host has to call `curl_easy_setopt(h, CURLOPT_CAINFO, <bundle>)` itself
  (a CA bundle is a few hundred KB from Mozilla's `cacert.pem`).

## What the library brings

- `BuiltinTools::NoShell` is the dial for Android: file tools, search, memory and
  the host's `customTools`, without `exec_shell` / `task_output` / `pytool` (there
  is no `/bin/sh` on Android to run them with; `CreateProcessRunner()` returns
  nullptr and the shell tools are not registered).
- `PlatformHooks{canWrite, readAsset}`: the host's write veto (evaluated on the
  turn thread, right after the workspace roots said yes) and its read-only asset
  reader (prompts from the APK's assets).
- `HarnessConfig::memoryPrompt`: per-instance `[MEMORY]` block prompt.
- Nothing else is Android-specific in the engine: paths, permissions and assets
  all arrive through `HarnessConfig`.

The Android build target alignment matters on Android 15+: the library is built
for 16 KB pages (`-Wl,-z,max-page-size=16384` in the host app's link step; a static
library carries no segments of its own, the final `.so` does).
