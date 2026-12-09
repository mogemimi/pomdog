# spirv-to-metallib

Compile a SPIR-V graphics shader to a macOS Metal library with Go, without Xcode. The package exposes `metallib.Compile(spirv)`, which returns a library that holds one vertex or fragment function for macOS 13, or an error. The command runs on any OS, so an asset build on Linux or Windows can produce the macOS archive.

This is an experimental alternative to the Metal toolchain of Xcode. The asset build uses the Metal toolchain unless you opt in (see [Use it in the asset build](#use-it-in-the-asset-build)).

## Supported input

- Little-endian SPIR-V 1.0 through 1.6 with the `Shader` capability, the Logical addressing model, and the GLSL450 memory model. Use the single-entry-point vertex and fragment modules emitted by the shader recipes, after `spirv-rename-blocks` and `spirv-patch-interface`.
- One entry function without calls. Function-scope variables must be declared in its first block.
- 32-bit floating-point and integer scalars, vectors, matrices, arrays, and structures. Uniform blocks need explicit member offsets and strides, can contain arrays of structures, and use bindings 0 to 30. Each uniform block takes the buffer slot of its binding.
- Combined `Sampler2D` bindings 0 to 15 with implicit sampling, bias, explicit LOD, gradients, and constant offsets. Each binding becomes the texture and sampler slot of the same number.
- Stage locations, `Position`, `FragCoord`, `FrontFacing`, `VertexIndex`, `InstanceIndex`, `BaseVertex`, `BaseInstance`, flat, centroid, and no-perspective varyings, and multiple render targets. Fragment entry points use `OriginUpperLeft`.
- Structured selections and loops, `switch`, `OpPhi`, and fragment discard.
- Arithmetic, comparison, logical, conversion, derivative, and matrix instructions, `OpIsNan` and `OpIsInf`, and the `GLSL.std.450` instructions `Round`, `RoundEven`, `Trunc`, `FAbs`, `SAbs`, `FSign`, `SSign`, `Floor`, `Ceil`, `Fract`, `Radians`, `Degrees`, `Sin`, `Cos`, `Tan`, `Atan`, `Pow`, `Exp`, `Log`, `Exp2`, `Log2`, `Sqrt`, `InverseSqrt`, `FMin`, `UMin`, `SMin`, `FMax`, `UMax`, `SMax`, `FClamp`, `UClamp`, `SClamp`, `FMix`, `Step`, `SmoothStep`, `Fma`, `Length`, `Distance`, `Cross`, `Normalize`, `Reflect`, `NMin`, `NMax`, and `NClamp`.
- Shaders whose results do not depend on NaN or infinity. Like the Metal compiler, the converter compiles floating-point operations with fast math (see [Experimental SPIR-V to Metal Libraries](../../../docs/shader-compilation.md#experimental-spir-v-to-metal-libraries)).

Other texture types and `sample` interpolation, which needs the `SampleRateShading` capability, are not supported. The converter reports an unsupported instruction or declaration with its SPIR-V word offset.

## Convert a shader

Run these commands from the repository root after an asset build. Convert the `.renamed.spv` or `.patched.spv` intermediate that Ninja passes to the Metal rules.

```sh
out="$PWD/build/metallib-experiment"
mkdir -p "$out"
go -C tools/cmd/spirv-to-metallib build -o "$out/spirv-to-metallib" .

"$out/spirv-to-metallib" \
    -i build/feature_showcase/shaderbuild/spirv/sprite_batch_ps.patched.spv \
    -o "$out/sprite_batch_ps.metallib"
```

## Use it in the asset build

Bootstrap builds `spirv-to-metallib` into `build/tools/`. Pass `--experimental-shader-converters` to the asset build:

```sh
./tools/script/assetbuild.sh --experimental-shader-converters
```

The script passes `-experimental-spirv-to-metallib` and `-experimental-spirv-to-dxbc` to `shader-ninja-gen`, which converts SPIR-V to Metal libraries instead of compiling the MSL of spirv-cross with Xcode, and to DXBC with [spirv-to-dxbc](../spirv-to-dxbc/README.md) instead of fxc. It passes every platform to `archive-ninja-gen` with `-platform`, so any OS generates every archive. Run the asset build without the option to return to the Metal toolchain.

## Verify the libraries on macOS

The verifier runs each Xcode-built library and its converted library on the default Metal device, and compares the results. Each run uses the same random uniform buffers, vertex inputs, and mipmapped textures with random texels in every level for both libraries, so the LOD of each sample, including its bias, changes the result. The uniform buffers of vertex functions hold values in `[-1, 1)`, because products of matrices with only positive entries map every vertex near one point and leave triangles without area. It reads the varyings and color outputs of each shader from the MSL that spirv-cross writes. A vertex function draws random triangles, and a generated fragment function writes the position and the varyings to float render targets. A fragment function draws a full-screen triangle whose varyings come from a generated vertex function. Fragment functions must match on every pixel. Vertex functions may differ on 0.1% of the pixels, where an edge moves across a pixel center.

Run these commands from the repository root. The first asset build keeps the Xcode-built libraries and the MSL as the reference, and the last one restores them in the content directory.

```sh
out="$PWD/build/metallib-experiment"
shaders=build/feature_showcase/content/shaders/metal
./tools/script/assetbuild.sh
mkdir -p "$out/xcode" "$out/msl"
cp "$shaders"/*.metallib "$out/xcode/"
cp build/feature_showcase/shaderbuild/metal/*.metal "$out/msl/"
./tools/script/assetbuild.sh --experimental-shader-converters
xcrun clang++ -std=c++20 -fobjc-arc -mmacosx-version-min=13.0 -framework Foundation -framework Metal \
    tools/cmd/spirv-to-metallib/testdata/verify_metallib.mm -o "$out/verify_metallib"
"$out/verify_metallib" "$out/xcode" "$shaders" "$out/msl" \
    $(cd "$shaders" && ls *.metallib | sed 's/\.metallib$//')
./tools/script/assetbuild.sh
```

Set `MTL_DEBUG_LAYER=1` to run the verifier with the Metal API validation layer.

The shaders of the asset build do not use every supported instruction. The Slang shaders in `tools/pkg/spirv/testdata/shaders`, which the Windows verifier of `spirv-to-dxbc` also runs, cover the other `GLSL.std.450` instructions, sampling with a bias, and `isnan()` and `isinf()`. `testdata/build_test_shaders.sh` builds each of them with the commands of the asset build and converts it. After building the verifier as above, run these commands from the repository root:

```sh
out="$PWD/build/metallib-experiment"
go -C tools/cmd/spirv-to-metallib build -o "$out/spirv-to-metallib" .
./tools/cmd/spirv-to-metallib/testdata/build_test_shaders.sh "$out/spirv-to-metallib" "$out/testdata"
"$out/verify_metallib" "$out/testdata/xcode" "$out/testdata/converted" "$out/testdata/msl" \
    $(cd "$out/testdata/msl" && ls *.metal | sed 's/\.metal$//')
```
