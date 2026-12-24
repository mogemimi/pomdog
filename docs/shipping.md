# Shipping

Create a distributable package in three steps:

1. Build assets into archive files
2. Build the runtime executable (Release configuration)
3. Combine the archive files and executable into a shipping package

For details on the asset build pipeline, see [Asset Pipeline and Runtime](asset-pipeline-and-runtime.md).

## Windows

```sh
# 1. Bootstrap the pipeline tools
./tools/script/bootstrap.sh

# 2. Build assets
./tools/script/assetbuild.sh

# 3. Build the runtime (Release)
cmake -S . -B build/windows -G "Visual Studio 18 2026"
cmake --build build/windows --config Release

# 4. Create the shipping package
./tools/script/package_windows.sh
```

The packaging script copies the Release `.exe` into `build/<app>/shipping/windows/`, where the archive files (`content.idx`, `content.pak`) have already been placed by the asset build:

```
build/<app>/shipping/windows/
├── <app>.exe
├── content.idx
└── content.pak
```

This directory can be distributed as-is (e.g. compressed into a `.zip`).

## Linux

```sh
# 1. Bootstrap the pipeline tools
./tools/script/bootstrap.sh

# 2. Build assets
./tools/script/assetbuild.sh

# 3. Build the runtime (Release, with RPATH configured)
cmake -S . -B build/linux -G "Ninja Multi-Config" \
    -DCMAKE_MAKE_PROGRAM="$PWD/build/tools/ninja" \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_CXX_FLAGS="-stdlib=libc++" \
    -DCMAKE_EXE_LINKER_FLAGS="-stdlib=libc++ -lc++abi" \
    -DCMAKE_INSTALL_RPATH="\$ORIGIN/lib" \
    -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON
cmake --build build/linux --config Release

# 4. Create the shipping package
./tools/script/package_linux.sh
```

The resulting package:

```
build/<app>/shipping/linux/
├── <app>
├── content.idx
├── content.pak
└── lib/
    ├── libc++.so.1
    ├── libc++abi.so.1
    └── ...
```

### Shared Library Bundling

When building with Clang and `-stdlib=libc++` as in the example above, the executable depends on `libc++.so.1` and `libc++abi.so.1` at runtime.
These are not installed by default on most Linux distributions.

The packaging workflow addresses this with two mechanisms:

1. **RPATH**: The CMake flag `-DCMAKE_INSTALL_RPATH="\$ORIGIN/lib"` tells the dynamic linker to look for shared libraries in a `lib/` directory next to the executable.
2. **`bundle-deps`**: The `package_linux.sh` script calls `bundle-deps`, a Go tool that runs `ldd` on the executable, filters out standard system libraries,
   and copies the remaining dependencies into the `lib/` directory.

If you statically link libc++ (see [Building for Linux](building-linux.md)), still inspect the binary for other shared dependencies.
Static libc++ alone does not eliminate OpenAL or other platform dependencies.

> [!TIP]
> A game can run on your development machine because you have already
> installed its libraries, then fail to start on a player's machine where they
> are missing. Copying the executable alone does not carry those libraries with
> it. Use `bundle-deps` to include the required shared libraries, and test the
> resulting package on a machine without your development setup. Dependencies
> you choose not to bundle must be available on the target system or documented
> as installation prerequisites.

For more details on static linking and shared library options, see [Building for Linux](building-linux.md).

## macOS

```sh
# 1. Bootstrap the pipeline tools
./tools/script/bootstrap.sh

# 2. Build assets
./tools/script/assetbuild.sh

# 3. Build the runtime (Release, universal binary)
cmake -S . -B build/macos -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build/macos --config Release

# 4. Create the shipping package
./tools/script/package_macos.sh
```

The packaging script copies the Release `.app` into `build/<app>/shipping/macos/`, puts the archive files into its `Contents/Resources/`, and signs the bundle again:

```
build/<app>/shipping/macos/
├── <app>.app/
│   └── Contents/
│       ├── Info.plist
│       ├── MacOS/
│       │   └── <app>
│       └── Resources/
│           ├── AppIcon.icns
│           ├── Assets.car
│           ├── content.idx
│           └── content.pak
├── content.idx
└── content.pak
```

Distribute `<app>.app`. The archive files beside it are the asset build output. Without `--archive-file`, the runtime opens `content.idx` in `Contents/Resources/`.

### Universal Binary

`CMAKE_OSX_ARCHITECTURES="arm64;x86_64"` builds one executable for both Apple silicon and Intel Macs.
Without it, CMake builds only for the host architecture.
Debug builds still build only the active architecture, so the option slows down only Release builds.
The x86_64 part of a universal build does not use AVX.

The packaging script prints the architectures of each executable and warns if arm64 or x86_64 is missing, but still creates the package.

### Code Signing and Notarization

Adding the archive files breaks the signature that Xcode made, so the packaging script signs the bundle again with an ad-hoc signature (`codesign --sign -`).
An ad-hoc signature is enough to run the app on your own Mac.

> [!WARNING]
> Once the app is downloaded from the internet, Gatekeeper blocks it unless it has a Developer ID signature and has been notarized by Apple.

To distribute the app outside the Mac App Store, sign it with your Developer ID Application certificate and the hardened runtime, then notarize it:

```sh
APP_BUNDLE=build/<app>/shipping/macos/<app>.app

codesign --force --options runtime --timestamp \
    --sign "Developer ID Application: Your Name (TEAMID)" "$APP_BUNDLE"

# Save the notary credentials in the keychain once:
#   xcrun notarytool store-credentials <profile>
ditto -c -k --keepParent "$APP_BUNDLE" build/<app>/<app>.zip
xcrun notarytool submit build/<app>/<app>.zip --keychain-profile <profile> --wait
xcrun stapler staple "$APP_BUNDLE"

# Check that Gatekeeper accepts the app as "Notarized Developer ID"
spctl --assess --type execute --verbose "$APP_BUNDLE"
```

After stapling, compress the app again for distribution. To keep entitlements that the app needs, pass `--entitlements <file>` to `codesign`.

The Mac App Store needs a different certificate and the App Sandbox.
A sandboxed app cannot read the `--archive-file` and `--assets-dir` paths used during development, so the examples do not enable it.

### App Icon and Info.plist

The examples compile `platform/cocoa/Assets.xcassets/AppIcon.appiconset` into the app icon.
`tools/script/generate_app_icons.sh` generates the icon set with [macos-appicon-gen](../tools/cmd/macos-appicon-gen/README.md).

`Info.plist` reads `CFBundleShortVersionString` and `CFBundleVersion` from the `MARKETING_VERSION` and `CURRENT_PROJECT_VERSION` build settings in `CMakeLists.txt`.
You can also set them when building:

```sh
cmake --build build/macos --config Release -- MARKETING_VERSION=1.2.0 CURRENT_PROJECT_VERSION=42
```

`LSApplicationCategoryType` is `public.app-category.games`, which lets macOS apply Game Mode when the game runs in full screen. The Mac App Store also requires a category.

## Emscripten / WebAssembly

```sh
# 1. Bootstrap the pipeline tools
./tools/script/bootstrap.sh

# 2. Build assets
./tools/script/assetbuild.sh

# 3. Activate emsdk
source path/to/emsdk/emsdk_env.sh

# 4. Build the runtime (Release)
cmake -S . -B build/emscripten -G "Ninja Multi-Config" \
    -DCMAKE_MAKE_PROGRAM="$PWD/build/tools/ninja" \
    -DCMAKE_TOOLCHAIN_FILE=$EMSDK/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake
cmake --build build/emscripten --config Release

# 5. Create the shipping package
./tools/script/package_emscripten.sh
```

The packaging script copies the Emscripten build output (`.js`, `.wasm`) and `index.html` into `build/<app>/shipping/web/`.
The asset build in step 2 has already produced `content.idx` and `content.pak` in the same directory.
The final shipping directory contains:

```
build/<app>/shipping/web/
├── <app>.js
├── <app>.wasm
├── content.idx
├── content.pak
└── index.html
```

### Running Locally

To run the application locally in a browser:

```sh
emrun --browser chrome ./build/feature_showcase/shipping/web/index.html
```

### Loading Screen

Emscripten provides `FS.createPreloadedFile()` as a standard way to load files
before a game starts. Called from `Module.preRun`, it downloads the files into
the virtual file system and delays `main()` until they are ready. The game
cannot draw on its canvas during this wait, so this alone gives the player no
visual feedback while assets are downloading.

Pomdog's Web examples show an HTML loading screen while downloading
`content.idx` and `content.pak` from the server. This screen does not depend on
the game's rendering code, so it can appear before `main()` starts. Three
files work together:

- `assets/web/download_files.js`, linked with `--pre-js`, downloads files into
  the virtual file system as read-only files and holds back `main()` until they
  are ready. It reports byte counts through
  `Module.onDownloadProgress(loaded, total)`; `total` is 0 when the size is
  unknown. Download or file-write failures invoke `Module.onAbort(what)`.
- `platform/emscripten/preload.js` specifies the URLs and virtual file paths,
  starts the downloads, and waits for them in `Module.preRun`.
- `platform/emscripten/index.html` displays the progress bar over the canvas,
  handles progress and error notifications, and removes the loading screen in
  `Module.postRun` after game initialization. Its canvas dimensions match
  `clientWidth` and `clientHeight` in `GameSetup::configure()`.

Link `download_files.js` with `--pre-js` before the application's `preload.js`.
The asset-loading part of `preload.js` is:

```js
var contentDownload = pomdogDownloadFiles([
    {url: 'content.idx', path: '/content.idx'},
    {url: 'content.pak', path: '/content.pak'},
]);

Module['preRun'] = function () {
    pomdogWaitForDownload(contentDownload);
};
```

Starting downloads at the top level lets them overlap with downloading and
compiling the wasm module. Downloads started inside `Module.preRun` would
wait until that module is ready.

If you do not need a loading screen, you can replace the Pomdog download and
wait calls with `FS.createPreloadedFile()`:

```js
Module['preRun'] = function () {
    FS.createPreloadedFile('/', 'content.idx', 'content.idx', true, false);
    FS.createPreloadedFile('/', 'content.pak', 'content.pak', true, false);
};
```

In either version, retain the examples' `/savedata` mounting and synchronization
code in `preRun`. With `FS.createPreloadedFile()`, the `download_files.js`
`--pre-js` link option, HTML loading screen, and its progress and error callbacks
can be omitted.

### Deploying to a Web Server

Upload the contents of the shipping directory to any web server:

```sh
scp build/<app>/shipping/web/* user@example.com:/var/www/html/game/
```

Then open `index.html` in a browser to play the game. The web server must serve `.wasm` files with the `application/wasm` MIME type.

### Emscripten-Specific Constraints

- **Threading (pthread):** By default, Pomdog runs in single-threaded mode on Emscripten.
  To enable pthread support, set the CMake option `POMDOG_ENABLE_EMSCRIPTEN_PTHREAD` to `1`.
  This requires the web server to send the `Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp` headers to enable `SharedArrayBuffer`.
- **WebAssembly SIMD:** Pomdog builds with WebAssembly SIMD, so the game requires a browser that supports it. See [SIMD](building-emscripten.md#simd).
- **Memory growth:** Pomdog's example applications use `-s ALLOW_MEMORY_GROWTH` by default to allow the WebAssembly heap to grow dynamically.
  Custom applications should also set this flag if needed (in CMake: `"SHELL:-s ALLOW_MEMORY_GROWTH"`).
- **Network:** Browsers have no TCP/UDP sockets, so only the HTTP client and WebSocket work on the web, under the browser's rules such as CORS.
  See [Network](network.md#native-and-browser-differences).

## Writing a Packaging Script for Your Own Application

When developing your own application, prepare a packaging script for each target
platform. Use the built-in `package_windows.sh`, `package_linux.sh`,
`package_macos.sh`, and `package_emscripten.sh` scripts as starting points; they
use the example applications' paths and filenames.

These scripts do a small amount of work: copy the executable and asset archives
into a shipping directory, include the web launch files for Emscripten, run
`bundle-deps` on Linux, and sign the app bundle on macOS. You can follow that
structure and adapt the paths and filenames to your application. Keeping those
steps in a script makes the package repeatable when you rebuild the game.
