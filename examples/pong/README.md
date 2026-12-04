# pong

![Screenshot at Pong](screen_shot.png)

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
cd path/to/pong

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
./build/linux/Debug/pong \
    --archive-file ../../build/pong/shipping/linux/content.idx
```

To build in release mode, use `--config` option:

```sh
cmake --build build/linux --config Release
```

### Building under Mac and Xcode

```sh
cd path/to/pong

# Generate Xcode project files to the 'build/macos' directory
cmake -S . -B build/macos -G Xcode -DCMAKE_XCODE_GENERATE_SCHEME=ON

# Compiling source code
xcodebuild -project build/macos/pong.xcodeproj -configuration Debug

# Run the application
./build/macos/Debug/pong.app/Contents/MacOS/pong \
    --archive-file ../../build/pong/shipping/macos/content.idx
```

To build in release mode, use `-configuration` option:

```sh
xcodebuild -project build/macos/pong.xcodeproj -configuration Release
```

Open `build/macos/pong.xcodeproj` to develop in Xcode. Run the executable
inside the app bundle instead of using `open`, so that startup errors appear in
the terminal.

For the [repository macOS build](../../docs/developing-pomdog-game-engine.md#building-on-macos),
run the executable from the repository root.

```sh
./build/macos/examples/pong/Debug/pong.app/Contents/MacOS/pong \
    --archive-file build/pong/shipping/macos/content.idx
```

### Building under Visual Studio 2026

```sh
# Git Bash (MinGW)
cd path/to/pong

# Generate projects for Visual Studio 2026 to the 'build/windows' directory
cmake -S . -B build/windows -G "Visual Studio 18 2026"

# Building projects using CMake and MSBuild
cmake --build build/windows --config Debug

# Run the application
./build/windows/Debug/pong.exe \
    --archive-file ../../build/pong/shipping/windows/content.idx
```

To build in release mode, use `--config` option:

```sh
cmake --build build/windows --config Release
```

Open `build/windows/pong.sln` to develop in Visual Studio.
