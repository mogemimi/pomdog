# feature_showcase

[Build the example assets](../../docs/asset-pipeline-and-runtime.md#running-the-asset-build)
from the repository root before launching. The macOS and Windows archives
are built on their respective systems, where the pipeline compiles Metal and
Direct3D shaders.

Keep `content.idx` and `content.pak` together. The generated Xcode scheme and
Visual Studio debugger configuration pass the index path to `--archive-file`.
Supply that argument when launching an unpackaged build from the shell.

## How to build

### Building under Linux

```sh
cd path/to/feature_showcase

# Generate Ninja files to the 'build/linux' directory
# using the Ninja binary built by the bootstrap
cmake -S . -B build/linux -G "Ninja Multi-Config" \
    -DCMAKE_MAKE_PROGRAM="$PWD/../../build/tools/ninja" \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_CXX_FLAGS="-stdlib=libc++" \
    -DCMAKE_EXE_LINKER_FLAGS="-stdlib=libc++ -lc++abi"

# Building application
cmake --build build/linux --config Debug

# Run the application
./build/linux/Debug/feature_showcase \
    --archive-file ../../build/feature_showcase/shipping/linux/content.idx
```

To build in release mode, use `--config` option:

```sh
cmake --build build/linux --config Release
```

### Building under Mac and Xcode

```sh
cd path/to/feature_showcase

# Generate Xcode project files to the 'build/macos' directory
cmake -S . -B build/macos -G Xcode -DCMAKE_XCODE_GENERATE_SCHEME=ON

# Compiling source code
xcodebuild -project build/macos/feature_showcase.xcodeproj -configuration Debug
```

To build in release mode, use `-configuration` option:

```sh
xcodebuild -project build/macos/feature_showcase.xcodeproj -configuration Release
```

Open `build/macos/feature_showcase.xcodeproj` to develop in Xcode. To see startup
errors in the terminal, run the Debug executable inside the app bundle from
the sample directory.

```sh
./build/macos/Debug/feature_showcase.app/Contents/MacOS/feature_showcase \
    --archive-file ../../build/feature_showcase/shipping/macos/content.idx
```

For the [repository macOS build](../../docs/developing-pomdog-game-engine.md#building-on-macos),
run the executable from the repository root.

```sh
./build/macos/examples/feature_showcase/Debug/feature_showcase.app/Contents/MacOS/feature_showcase \
    --archive-file build/feature_showcase/shipping/macos/content.idx
```

### Building under Visual Studio 2026

```sh
# Git Bash (MinGW)
cd path/to/feature_showcase

# Generate projects for Visual Studio 2026 to the 'build/windows' directory
cmake -S . -B build/windows -G "Visual Studio 18 2026"

# Building projects using CMake and MSBuild
cmake --build build/windows --config Debug

# Run the application
./build/windows/Debug/feature_showcase.exe \
    --archive-file ../../build/feature_showcase/shipping/windows/content.idx
```

To build in release mode, use `--config` option:

```sh
cmake --build build/windows --config Release
```

Open `build/windows/feature_showcase.sln` to develop in Visual Studio.

## Verifying macOS behavior

Use **DevGUI Test** to check [text input](../../docs/text-input.md#verification)
and [clipboard access](../../docs/clipboard.md#verification). Use
**DisplaySettings Test** to check [display metrics](../../docs/high-dpi.md#checking-display-metrics).
Add `--graphics-backend gl4` to repeat the checks with OpenGL.
