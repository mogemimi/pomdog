# shader-ninja-gen

A code generator that produces [Ninja](https://ninja-build.org/) build files for the shader compilation pipeline. It reads a `shaderbuild.toml` recipe file and generates build rules to compile shaders from GLSL or Slang source to multiple backends (SPIR-V, GLSL, HLSL, Metal, DXBC, DXIL) with minification and reflection data.

## Features

- **Multi-backend output**: Generates build rules for GLSL (desktop 4.10 / ES 3.00), Metal library, DXBC (SM 4.0), DXIL (SM 6.0), and Vulkan SPIR-V targets
- **Dual frontend support**: Handles both `.glsl` (via glslang) and `.slang` (via slangc) source files
- **SPIR-V post-processing**: Strips `_std140` suffixes (`spirv-rename-blocks`), restores dead-code eliminated PS inputs (`spirv-patch-interface`), and strips debug info for Vulkan shipping (`spirv-strip-debug`)
- **GLSL minification**: Minifies transpiled GLSL output for shipping
- **Shader reflection**: Generates FlatBuffers-based reflection data (`.reflect`) from SPIR-V
- **Link validation**: Optionally validates VS/PS interface compatibility at build time using `[[link]]` entries
- **Metal library compilation**: Compiles Metal Shading Language 2.1 to a Metal library (`.metallib`) for macOS 13.0 and later via the Xcode Metal compiler on macOS
- **DXIL compilation**: Compiles HLSL to DXIL via DXC on Windows (SM 6.0)
- **DXBC compilation**: Compiles HLSL to DXBC via FXC on Windows (SM 4.0), using `fxc-wrapper` to suppress verbose success messages
- **Experimental DXBC conversion**: Optionally converts SPIR-V to DXBC with `spirv-to-dxbc` instead of FXC, on any OS
- **Experimental Metal library conversion**: Optionally converts SPIR-V to Metal libraries with `spirv-to-metallib` instead of the Xcode Metal compiler, on any OS

## Prerequisites

- **glslang** (optional): For compiling GLSL to SPIR-V
- **slangc**: For compiling Slang to SPIR-V
- **spirv-cross**: For transpiling SPIR-V to GLSL/HLSL/Metal
- **spirv-rename-blocks**: For stripping `_std140` suffix from UBO type names
- **spirv-patch-interface**: For restoring dead-code eliminated PS input variables
- **spirv-strip-debug**: For stripping debug and non-semantic instructions from Vulkan SPIR-V
- **glsl-minifier**: For minifying GLSL output
- **spirv-shader-reflect**: For generating reflection data
- **spirv-link-validate** (optional): For shader program link validation
- **spirv-entry-point-validate**: For checking that each SPIR-V module declares exactly one entry point of its stage
- **Xcode Metal toolchain** (macOS only): For compiling Metal to `.metallib` with `xcrun metal` and `xcrun metallib`. If Xcode installs it as a separate component, run `xcodebuild -downloadComponent metaltoolchain`
- **dxc** (Windows only): For compiling HLSL to DXIL
- **fxc** (Windows only): For compiling HLSL to DXBC
- **fxc-wrapper**: Wrapper around fxc that suppresses verbose success messages
- **spirv-to-dxbc** (optional): For converting SPIR-V to DXBC without fxc, with `-experimental-spirv-to-dxbc`
- **spirv-to-metallib** (optional): For converting SPIR-V to Metal libraries without Xcode, with `-experimental-spirv-to-metallib`

## Installation

```sh
cd tools/cmd/shader-ninja-gen
go build -o ../../../build/tools/shader-ninja-gen
```

## Usage

```sh
shader-ninja-gen [options]
```

### Options

| Option | Description |
|--------|-------------|
| `-recipe <path>` | Path to `shaderbuild.toml` recipe file (default: `assets/shaders/shaderbuild.toml`) |
| `-indir <path>` | Input shader source directory (default: `assets/shaders`) |
| `-outninja <path>` | Output Ninja build file path (default: `build/shaderbuild/build.ninja`) |
| `-outdir <path>` | Output content directory for shipping files (default: `examples/app/content`) |
| `-intdir <path>` | Intermediate build directory (default: `build/shaderbuild`) |
| `-tooldir <path>` | Directory containing build tools (default: `build/tools`) |
| `-dxc <path>` | Path to DirectX Shader Compiler executable (auto-detected on Windows) |
| `-fxc <path>` | Path to legacy HLSL compiler executable (auto-detected on Windows) |
| `-link-validate` | Enable shader program link validation using `[[link]]` entries in the recipe |
| `-experimental-spirv-to-dxbc` | Convert SPIR-V to DXBC with [spirv-to-dxbc](../spirv-to-dxbc/README.md) instead of compiling HLSL with fxc, on any OS. fxc is not needed |
| `-experimental-spirv-to-metallib` | Convert SPIR-V to Metal libraries with [spirv-to-metallib](../spirv-to-metallib/README.md) instead of compiling MSL with the Xcode Metal compiler, on any OS. Xcode is not needed |

### Examples

Generate Ninja build file for engine shaders:

```sh
./build/tools/shader-ninja-gen \
    -recipe ./assets/shaders/shaderbuild.toml \
    -indir ./assets/shaders \
    -outninja ./build/shaderbuild/build.ninja \
    -outdir ./build/exampleapp/content/shaders \
    -intdir ./build/shaderbuild \
    -tooldir ./build/tools
```

Generate with link validation:

```sh
./build/tools/shader-ninja-gen \
    -recipe ./examples/app/assets/shaders/shaderbuild.toml \
    -indir ./examples/app/assets/shaders \
    -outninja ./build/shaderbuild/build.ninja \
    -outdir ./build/exampleapp/content/shaders \
    -intdir ./build/shaderbuild \
    -tooldir ./build/tools \
    -link-validate
```

The archive recipe that lists the compiled shaders comes from [shader-archive-gen](../shader-archive-gen/README.md), which the asset build runs before it generates the archive build.

## Output Directory Structure

The tool produces the following output layout under `-outdir`:

```
<outdir>/
  reflect/          # FlatBuffers reflection data (.reflect)
  glsl/             # Minified GLSL 4.10 for desktop OpenGL
  webgl/            # Minified GLSL ES 3.00 for WebGL / Emscripten
  metal/            # Metal library (.metallib) compiled on macOS or converted with spirv-to-metallib
  d3d11/            # DXBC bytecode compiled with fxc or converted with spirv-to-dxbc (SM 4.0)
  d3d12/            # DXIL bytecode compiled with dxc (SM 6.0)
  vk/               # SPIR-V binary for Vulkan
```

## Pipeline

```
.slang ─► slangc ──┐
                   ├─►.spv
.glsl ──► glslang ─┘    │
                        │
  ┌─────────────────────┘
  │
  ▼
 rename: spirv-rename-blocks (Slang only, strips _std140)
 patch:  spirv-patch-interface (PS only, restores dead-code eliminated inputs)
  │
  ▼
.spv
  │   ┌─► spirv-shader-reflect ────────────────────────────────────────► reflect/*.reflect
  │   ├─► spirv-cross ─► GLSL ES 3.00 ─► rename-samplers ──► minifier ─► webgl/*.glsl
  │   ├─► spirv-cross ─► GLSL 4.10 ────► rename-samplers ──► minifier ─► glsl/*.glsl
  │   ├─► spirv-cross ─► Metal 2.1 ─► metal ─► metallib ───────────────► metal/*.metallib
  └───┼─► spirv-cross ─► HLSL ─┬─► dxc (SM 6.0) ───────────────────────► d3d12/*.dxil
      │                        └─► fxc (SM 4.0) ───────────────────────► d3d11/*.dxbc
      ├─► spirv-to-dxbc (SM 4.0, experimental) ────────────────────────► d3d11/*.dxbc
      ├─► spirv-to-metallib (experimental) ────────────────────────────► metal/*.metallib
      └─► strip-debug ─► copy ─────────────────────────────────────────► vk/*.spv
```

## Configuration

The tool reads TOML recipe files (`shaderbuild.toml`) that define shader compilation targets and optional link validation groups.

### `[[compile_vs]]` — Vertex shader compilation entries

| Field | Required | Description |
|-------|----------|-------------|
| `source` | Yes | Source shader file name (`.glsl` or `.slang`) |
| `name` | No | Output name (defaults to source filename without extension) |
| `entrypoint` | No | Entry point function name (default: `main`) |

### `[[compile_ps]]` — Pixel shader compilation entries

| Field | Required | Description |
|-------|----------|-------------|
| `source` | Yes | Source shader file name (`.glsl` or `.slang`) |
| `name` | No | Output name (defaults to source filename without extension) |
| `entrypoint` | No | Entry point function name (default: `main`) |
| `vsout` | No | Name of a `[[compile_vs]]` entry whose output interface this PS should inherit (enables `spirv-patch-interface`) |

### `[[link]]` — Shader program link validation entries

| Field | Required | Description |
|-------|----------|-------------|
| `name` | Yes | Name of the shader program |
| `vs` | Yes | Name of the vertex shader (must match a `[[compile_vs]]` entry) |
| `ps` | Yes | Name of the pixel shader (must match a `[[compile_ps]]` entry) |

Example `shaderbuild.toml`:

```toml
[[compile_vs]]
name = "example_vs"
source = "example.slang"
entrypoint = "example_vs"

[[compile_ps]]
name = "example_ps"
source = "example.slang"
entrypoint = "example_ps"
vsout = "example_vs"

[[link]]
name = "example"
vs = "example_vs"
ps = "example_ps"
```
