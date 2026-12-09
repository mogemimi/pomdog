# spirv-to-dxbc

Compile a SPIR-V graphics shader to Direct3D 11 shader bytecode (DXBC) with Go, without fxc. The package exposes `dxbc.Compile(spirv)`, which returns a `vs_4_0` or `ps_4_0` shader in a DXBC container or an error. The command runs on any OS, so an asset build on Linux or macOS can produce the Windows archive.

This is an experimental alternative to fxc. The asset build uses fxc unless you opt in (see [Use it in the asset build](#use-it-in-the-asset-build)).

## Supported input

- Little-endian SPIR-V 1.0 through 1.6 with the `Shader` capability, the Logical addressing model, and the GLSL450 memory model. Use the single-entry-point vertex and fragment modules emitted by the shader recipes, after `spirv-rename-blocks` and `spirv-patch-interface`.
- One entry function without calls. Function-scope variables must be declared in its first block.
- 32-bit floating-point and integer scalars, vectors, matrices, arrays, and structures. Uniform blocks need explicit member offsets and strides, can contain arrays of structures, and use bindings 0 to 13. Each uniform block takes the constant buffer slot of its binding.
- Combined `Sampler2D` bindings 0 to 15 with implicit sampling, bias, explicit LOD, gradients, and constant offsets. Each binding becomes the texture and sampler slot of the same number.
- Stage locations, `Position`, `FragCoord`, `FrontFacing`, flat varyings, and multiple render targets. Fragment entry points use `OriginUpperLeft`.
- Structured selections and loops with `break` of the innermost loop, `switch` with only a default label, and fragment discard.
- Arithmetic, comparison, logical, conversion, derivative, and matrix instructions, `OpIsNan` and `OpIsInf`, and the `GLSL.std.450` instructions `Round`, `RoundEven`, `Trunc`, `FAbs`, `SAbs`, `FSign`, `SSign`, `Floor`, `Ceil`, `Fract`, `Radians`, `Degrees`, `Sin`, `Cos`, `Tan`, `Atan`, `Pow`, `Exp`, `Log`, `Exp2`, `Log2`, `Sqrt`, `InverseSqrt`, `FMin`, `UMin`, `SMin`, `FMax`, `UMax`, `SMax`, `FClamp`, `UClamp`, `SClamp`, `FMix`, `Step`, `SmoothStep`, `Fma`, `Length`, `Distance`, `Cross`, `Normalize`, `Reflect`, `NMin`, `NMax`, and `NClamp`.

Dynamic indexing, function calls, multi-level breaks, and other texture types are not supported. Neither are `SV_VertexID` and `SV_InstanceID`, from which Slang subtracts the `BaseVertex` and `BaseInstance` built-ins, nor `continue`, which Slang turns into a break out of a nested loop. The converter reports an unsupported instruction or declaration with its SPIR-V word offset.

## Output

The container holds the `ISGN`, `OSGN`, and `SHDR` chunks and the checksum that Direct3D validates. It omits the `RDEF` reflection and `STAT` statistics chunks of fxc, which the engine does not read.

The input and output signatures are byte-identical to those that fxc compiles from the HLSL of spirv-cross, so the converted and the fxc shaders link with each other and with the input layouts of the engine. Varyings get `TEXCOORD<location>` semantics and are packed into registers in the order of fxc.

The instructions follow the expansions of fxc for the `GLSL.std.450` instructions, so results match fxc on the same device. Like fxc, the converter folds constants, removes dead code, selects the results of small branches with `movc`, contracts multiplies and adds into `mad`, combines independent scalar operations into one vector instruction, and packs scalar temporaries into the components of registers. It also adds the constants of two adds in a row, multiplies by the constant factor of a product last or folds it into another constant factor, and adds the constant factors of two products that share their other factor, because fxc rounds products and sums in that order. For the 50 shaders of the examples, it emits 0.91 times as many instructions as fxc and 0.91 times as many temporary registers.

## Convert a shader

Run these commands from the repository root after an asset build. Convert the `.renamed.spv` or `.patched.spv` intermediate that Ninja passes to the Direct3D 11 rule.

```sh
out="$PWD/build/dxbc-experiment"
mkdir -p "$out"
go -C tools/cmd/spirv-to-dxbc build -o "$out/spirv-to-dxbc" .

"$out/spirv-to-dxbc" \
    -i build/feature_showcase/shaderbuild/spirv/sprite_batch_ps.patched.spv \
    -o "$out/sprite_batch_ps.dxbc"
```

## Use it in the asset build

Bootstrap builds `spirv-to-dxbc` into `build/tools/`. Pass `--experimental-shader-converters` to the asset build:

```sh
./tools/script/assetbuild.sh --experimental-shader-converters
```

The script passes `-experimental-spirv-to-dxbc` and `-experimental-spirv-to-metallib` to `shader-ninja-gen`, which converts SPIR-V to DXBC instead of compiling the HLSL of spirv-cross with fxc, and to Metal libraries with [spirv-to-metallib](../spirv-to-metallib/README.md) instead of the Metal toolchain. It passes every platform to `archive-ninja-gen` with `-platform`, so any OS generates every archive. DXIL for Direct3D 12 still needs dxc on Windows, but no archive ships DXIL. Run the asset build without the option to return to fxc.

## Verify the shaders on Windows

The verifier runs each fxc shader and its converted shader on a Direct3D 11 WARP device with the debug layer, and compares the results. Each run uses the same random constant buffers, vertex inputs, and mipmapped textures with random texels in every level for both shaders, so the LOD of each sample, including its bias, changes the result. Vertex shader outputs are captured with stream output, and pixel shaders draw a full-screen triangle to render targets of the types of their outputs. The vertex shader of that triangle gives its outputs the interpolation modes of the pixel shader inputs, and an error of the debug layer, such as a mismatch between the stages, fails the shader. Floating-point results may differ by a relative error of 1e-3, and integer results must match. The verifier also compares the input and output signatures byte for byte.

Build the verifier from the repository root in an x64 Developer Command Prompt for Visual Studio:

```bat
mkdir build\dxbc-experiment
cl /nologo /std:c++20 /EHsc /O2 tools\cmd\spirv-to-dxbc\testdata\verify_dxbc.cpp /Fo:build\dxbc-experiment\ /Fe:build\dxbc-experiment\verify_dxbc.exe d3d11.lib d3dcompiler.lib dxguid.lib
```

Then run these commands from the repository root in Git Bash. The first asset build keeps the fxc shaders as the reference, and the last one restores them in the content directory.

```sh
out="$PWD/build/dxbc-experiment"
shaders=build/feature_showcase/content/shaders/d3d11
./tools/script/assetbuild.sh
mkdir -p "$out/fxc"
cp "$shaders"/*.dxbc "$out/fxc/"
./tools/script/assetbuild.sh --experimental-shader-converters
"$out/verify_dxbc.exe" "$out/fxc" "$shaders" $(cd "$shaders" && ls *.dxbc | sed 's/\.dxbc$//')
./tools/script/assetbuild.sh
```

The debug layer needs the Graphics Tools optional feature of Windows. Without it, the verifier prints a note and runs without the layer. Set `VERIFY_DXBC_DUMP=1` to print the first expected and actual values of each shader.

The shaders of the asset build do not use every supported instruction. The Slang shaders in `tools/pkg/spirv/testdata/shaders`, which the macOS verifier of `spirv-to-metallib` also runs, cover the other `GLSL.std.450` instructions, sampling with a bias, `isnan()` and `isinf()`, and integer render targets. `testdata/build_test_shaders.sh` builds each of them with the commands of the asset build, compiles the HLSL with the fxc that you pass, and converts it. After building the verifier as above, run these commands from the repository root in Git Bash, with the fxc of your Windows SDK:

```sh
out="$PWD/build/dxbc-experiment"
fxc="/c/Program Files (x86)/Windows Kits/10/bin/10.0.28000.0/x64/fxc.exe"
go -C tools/cmd/spirv-to-dxbc build -o "$out/spirv-to-dxbc" .
./tools/cmd/spirv-to-dxbc/testdata/build_test_shaders.sh "$fxc" "$out/spirv-to-dxbc" "$out/testdata"
"$out/verify_dxbc.exe" "$out/testdata/fxc" "$out/testdata/converted" \
    $(cd "$out/testdata/fxc" && ls *.dxbc | sed 's/\.dxbc$//')
```
