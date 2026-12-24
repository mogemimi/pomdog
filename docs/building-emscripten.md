# Building with Emscripten

Clone the repository and run the [bootstrap](developing-pomdog-game-engine.md#bootstrap-toolchain) before building for WebAssembly with Emscripten.

## Install emsdk

```sh
git clone https://github.com/emscripten-core/emsdk.git
cd emsdk
./emsdk install latest
./emsdk activate latest
source ./emsdk_env.sh
```

See also: <https://emscripten.org/docs/getting_started/downloads.html>

## Build

```sh
# Activate emsdk
cd path/to/emsdk
source ./emsdk_env.sh

cd path/to/pomdog

# Generate Ninja files
cmake -S . -B build/emscripten -G "Ninja Multi-Config" \
    -DCMAKE_MAKE_PROGRAM="$PWD/build/tools/ninja" \
    -DCMAKE_TOOLCHAIN_FILE=$EMSDK/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake

# Build
cmake --build build/emscripten --config Debug
cmake --build build/emscripten --config Release
```

## Run tests

The emsdk provides Node.js, so no separate installation is needed.

```sh
node \
    --experimental-modules \
    --experimental-wasm-modules \
    ./build/emscripten/tests/Debug/pomdog_tests.js
```

The network tests need the local servers of
[network-test-runner](../tools/cmd/network-test-runner/README.md), which runs
Node.js with the tests:

```sh
./build/tools/network-test-runner node \
    --experimental-modules \
    --experimental-wasm-modules \
    ./build/emscripten/tests/Debug/pomdog_network_tests.js
```

## Run examples in a browser

After building assets and the Release configuration, create a shipping package and launch a local web server:

```sh
# Build assets (if not already done)
./tools/script/bootstrap.sh
./tools/script/assetbuild.sh

# Package the Emscripten build output
./tools/script/package_emscripten.sh

# Open in browser (Linux, macOS)
emrun --browser chrome ./build/feature_showcase/shipping/web/index.html

# Open in browser (Windows)
emrun.bat --browser chrome ./build/feature_showcase/shipping/web/index.html
```

For more details on packaging and deployment, see [Shipping](shipping.md).

## Threading (pthread)

By default, Pomdog runs in single-threaded mode on Emscripten. To enable pthread support, pass `-DPOMDOG_ENABLE_EMSCRIPTEN_PTHREAD=1` to CMake:

```sh
cmake -S . -B build/emscripten -G "Ninja Multi-Config" \
    -DCMAKE_MAKE_PROGRAM="$PWD/build/tools/ninja" \
    -DCMAKE_TOOLCHAIN_FILE=$EMSDK/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake \
    -DPOMDOG_ENABLE_EMSCRIPTEN_PTHREAD=1
```

When pthread is enabled, Emscripten compiles with `-pthread` and links with `-s USE_PTHREADS=1`.
This requires the browser to support `SharedArrayBuffer`, which the web server must explicitly enable by sending these HTTP headers:

```
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

> [!WARNING]
> Without these headers, the browser will disable `SharedArrayBuffer` and the application will fail to start.

## SIMD

Pomdog requires a browser with WebAssembly SIMD support.
Its CMake library targets propagate `-msimd128` to consumers at compile and link time so that game libraries and executables agree on the calling convention of `math::simd::F32x4`.
Release builds use LLVM's default loop and SLP vectorization settings, including during link-time optimization.

For game code that catches C++ exceptions, use [native Wasm exceptions](https://emscripten.org/docs/porting/exceptions.html) (`-fwasm-exceptions` at compile and link time).
JavaScript exception wrappers cannot pass the `v128` arguments that LLVM can introduce during optimization.

## Memory

Pomdog's example applications default to `-s ALLOW_MEMORY_GROWTH`, which allows the WebAssembly linear memory to grow dynamically at runtime.
Custom applications should also set this flag if needed (in CMake: `"SHELL:-s ALLOW_MEMORY_GROWTH"`).

## Docker

A Docker image is also available for Emscripten builds:

- [mogemimi/gamedev-emscripten](https://hub.docker.com/r/mogemimi/gamedev-emscripten/)
