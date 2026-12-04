# quickstart

A minimal Pomdog game project that demonstrates basic engine features: window creation, texture loading, shader compilation, and rendering a textured quad with rotation.

Before launching, run `./tools/script/bootstrap.sh` and then `./tools/script/assetbuild.sh` at the root of the repository that contains this project. The asset build compiles shaders, copies textures, and packs them into archive files. For details, see [Asset Pipeline and Runtime](../../docs/asset-pipeline-and-runtime.md).

A development build does not contain the archive, so the commands below pass it with `--archive-file`. Keep `content.idx` and `content.pak` together. The generated Xcode scheme and Visual Studio debugger configuration pass the same argument.

## How to build

Run the commands in this project directory.

### Building under Linux

```sh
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
./build/linux/Debug/quickstart \
    --archive-file ../../build/quickstart/shipping/linux/content.idx
```

To build in release mode, use `--config` option:

```sh
cmake --build build/linux --config Release
```

### Building under Mac and Xcode

```sh
# Generate Xcode project files to the 'build/macos' directory
cmake -S . -B build/macos -G Xcode -DCMAKE_XCODE_GENERATE_SCHEME=ON

# Compiling source code
xcodebuild -project build/macos/quickstart.xcodeproj -configuration Debug

# Run the application
./build/macos/Debug/quickstart.app/Contents/MacOS/quickstart \
    --archive-file ../../build/quickstart/shipping/macos/content.idx
```

To build in release mode, use `-configuration` option:

```sh
xcodebuild -project build/macos/quickstart.xcodeproj -configuration Release
```

Open `build/macos/quickstart.xcodeproj` to develop in Xcode. Run the executable inside the app bundle instead of using `open`, so that startup errors appear in the terminal.

### Building under Visual Studio 2026

```sh
# Git Bash (MinGW)
# Generate projects for Visual Studio 2026 to the 'build/windows' directory
cmake -S . -B build/windows -G "Visual Studio 18 2026"

# Building projects using CMake and MSBuild
cmake --build build/windows --config Debug

# Run the application
./build/windows/Debug/quickstart.exe \
    --archive-file ../../build/quickstart/shipping/windows/content.idx
```

To build in release mode, use `--config` option:

```sh
cmake --build build/windows --config Release
```

Open `build/windows/quickstart.sln` to develop in Visual Studio.

## Shipping

To create a distributable package, including the Web build, see [Shipping](../../docs/shipping.md).
