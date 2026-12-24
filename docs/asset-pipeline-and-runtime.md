# Asset Pipeline and Runtime

Pomdog favors doing work offline whenever it can be resolved before the game
runs. Asset tools validate, convert, and organize data into forms the runtime can
load and use with little setup. This keeps asset preparation out of the game loop
and reduces startup work, runtime complexity, and opportunities for bugs.

Moving that work offline can improve loading and frame times and reduce power
consumption. It also makes asset errors visible during the build, close to the
edit that caused them. Finding invalid references, malformed data, or incompatible
shader interfaces before launching the game helps iteration and game stability.

For shipping a finished game (creating a distributable package), see [Shipping](shipping.md).

## Overview

The pipeline separates editing, offline conversion, and runtime use. An asset
may convert directly to its runtime format or pass through several intermediate
formats. Converters can also emit debug information for development tools.

```mermaid
flowchart TD
    subgraph editing["Editors and authoring"]
        source(["Editable source data"])
    end
    subgraph offline["Asset pipeline: offline conversion"]
        convert["Validate and convert"]
        intermediate1(["Build intermediate data"])
        intermediate2(["Further intermediate data"])
        ready(["Optimized runtime-ready data"])
        debug(["Debug data: development only"])
        convert -->|direct conversion| ready
        convert --> intermediate1
        intermediate1 -->|transform| intermediate2
        intermediate2 -->|resolve and optimize| ready
        convert -.-> debug
        intermediate2 -.-> debug
    end
    subgraph runtime["Runtime application"]
        load["Load prepared assets"]
        use["Use data, render, and play"]
        load --> use
    end
    source --> convert
    ready -->|package and load| load
```

Dashed arrows show optional debug outputs for developer inspection. Editable source,
intermediate files, and debug data stay out of the product package. Only prepared
runtime assets cross into the shipped application. The diagram describes the
design direction; some loaders still convert source formats at runtime, such as
`loadTextureFromSVGFile()`, which parses and rasterizes an SVG image.

## Data roles

Choose a format for the job the data serves. Editing convenience and runtime
access patterns usually call for different representations.

| Data | Purpose | Examples | Shipped with the game |
|---|---|---|---|
| Editable source data | Authoritative inputs maintained by people and editors | TOML parameters, source images, audio, shader source | No |
| Build intermediate data | Outputs consumed by later conversion steps; can be regenerated | SPIR-V before cross-compilation, normalized tables, resolved references | No |
| Debug data | Explain optimized output during development | Hash-to-name dictionaries, readable indexes, conversion reports | No |
| Runtime-ready data | Optimized output loaded by the application | FlatBuffers tables, backend shaders, converted media, asset archives | Yes |

Editable data and runtime data need not use the same file boundaries. Authors can
split a table across small files; a converter can combine them into one runtime
buffer. Keep readable names and reverse-lookup dictionaries in separate debug
outputs when the runtime needs only numeric keys. Pomdog's `content.idx-debug`
is one example of a non-shipping debug output.

The source assets, schemas, conversion tools, and recipes should be sufficient to
regenerate the outputs. Make conversion deterministic: define output ordering,
resolve references, and detect duplicate keys or hash collisions during the build.
Sort lookup tables by their lookup key, but preserve authored order when it carries
meaning, such as draw order or credits. Do not serialize a Go map in iteration order.

## Why Go tools

Most of the offline tools are written in Go. Its standard tooling provides
formatting, package management, module dependency resolution, and cross-compilation.
This reduces decisions about how to structure, build, and distribute each small
tool. Standalone executables are convenient to share without asking each developer
to install a language runtime or recreate a dependency environment.

Pomdog favors portable tools so developers can build assets on Windows, macOS,
and Linux. Go tools coordinate specialized programs such as shader compilers and
media converters where needed; those programs still have their own platform
requirements. See [Shader Compilation](shader-compilation.md) for the shader tools.

## Prepare data for runtime access

Resolve as much as possible during conversion: compute lookup hashes, replace
asset references with indices where appropriate, and sort searchable tables.
For example, an offline-sorted array of hash keys lets the runtime find an entry
with binary search over the loaded data. It need not copy the entries into STL
containers, sort them at startup, or construct a hash map for that lookup.

FlatBuffers fits this approach because its generated accessors read fields and
vectors from the loaded byte buffer. They do not require deserializing the data
into a separate object graph. Keep the buffer alive while using those accessors,
and validate it before access. Pomdog's archive index uses this layout: the build
stores sorted keys, and VFS searches them to locate bytes in the pack file.

File I/O, buffer verification, required decoding, GPU uploads, and playback still
happen at runtime. The goal is to avoid repeating preparation whose result could
have been stored in the asset.

## Convert authoring formats offline

Authoring formats such as Spine JSON, glTF, and MagicaVoxel are converted
offline into optimized runtime data, leaving the runtime to load and play the
result.

2D skeletal animation follows this direction: `spine-json-to-skeletal2d`
converts a Spine JSON file into skeleton, skin, and clip files that store
angles in turns and refer to joints by index and to names by hash,
`animation-graph-json-to-skeletal2d` converts an animation graph into a file
that refers to nodes by index and to names by hash, and the runtime loads those
files. Particle clips follow it as well: `particle-clip-json-to-particles`
validates a particle clip JSON and converts its angles from degrees to turns.

3D meshes are converted in two steps. `gltf-to-mesh3d-source` imports a glTF
binary file into a mesh source: build intermediate data with the vertex data
decoded into arrays of floats, which keeps the names, materials, and scene
hierarchy for later tools and does not depend on the source format.
`mesh3d-source-to-mesh3d` then lays the vertices out for the GPU. It writes a
small mesh file that the runtime can keep in memory, with the vertex layouts and
the ranges that each draw call uses but no vertex or material data, and two raw
files without headers, which the runtime loads into GPU buffers as they are.

MagicaVoxel files are converted into voxel models first. `vox-to-voxelmodel`
writes a `.voxelmodel` file: FlatBuffers voxel data that keeps the grids, the
palette, the materials, and the scene graph, and that `voxelmodel-to-vox`
converts back to a `.vox` file. Tools and the runtime can thus make or edit
voxel data without the `.vox` format and still open the result in MagicaVoxel;
the runtime reads and writes voxel models with `voxelmodel::loadVoxelModel()`
and `voxelmodel::saveVoxelModel()`. To draw voxels, `voxelmodel-to-mesh3d-source`
turns each grid into a mesh of a mesh source, which `mesh3d-source-to-mesh3d`
then lays out as it does for glTF.

## Ninja and iteration

Ninja provides parallel execution, incremental builds, and fast no-op builds.
That makes it practical to invoke the asset build after each edit. These benefits
depend on accurate dependencies: when adding a converter, declare its input and
output files, including included source files and secondary debug outputs.
Track changes to schemas, converter binaries, and conversion options as well.
Use explicit dependencies or depfiles for inputs discovered during conversion.
Missing a dependency can leave stale runtime data even though the build succeeds.

The sections below describe the example applications' build scripts, output
layout, and runtime loading APIs. For packaging the results, see [Shipping](shipping.md).

## Running the Asset Build

Before building assets, bootstrap the pipeline tools:

```sh
./tools/script/bootstrap.sh
```

This compiles the Go-based tools, builds C++ tools such as `ninja`, `spirv-cross`, and `zstd` from `thirdparty/`, and downloads external binaries such as `slangc` into `build/tools/`.

Then build all assets for every example application:

```sh
./tools/script/assetbuild.sh
```

Asset output is written to `build/<app>/` for each application listed in the script (`quickstart`, `pong`, `feature_showcase`).

> [!NOTE]
> `assetbuild.sh` is written for the built-in example applications. For your own application, use it as a reference and write a similar script that calls the same tools.

## How It Works

For each application, `assetbuild.sh` generates Ninja files for shaders, copying,
conversion, and archiving. `subninja-gen` includes them in one top-level
`build.ninja`, then the script invokes Ninja once for that application.
Ninja can schedule independent work across those stages in parallel while
respecting dependencies between them. The combined build also shares incremental
state: an edit rebuilds the affected outputs and their dependents, and a no-op
build returns without rerunning converters. Keeping the stages in one build graph
lets them share Ninja's scheduling and dependency tracking across file boundaries.

The individual build stages are:

1. **Shader build (engine)**: `shader-ninja-gen` generates a Ninja file that compiles engine shaders from `assets/shaders/shaderbuild.toml`.
2. **Shader build (app)**: Same tool, for the application's own shaders in `examples/<app>/assets/shaders/shaderbuild.toml`.
3. **Asset copy (engine)**: `copy-ninja-gen` generates a Ninja file that copies engine assets (fonts, etc.) into the content directory.
4. **Asset copy (app)**: Same tool, for the application's own assets (textures, models, etc.).
5. **Asset conversion (engine and app)**: `asset-convert-ninja-gen` generates conversion rules from each `assetconvert.toml`, including audio preprocessing,
   the conversion of Spine skeletons, animation graphs, particle clips, 3D meshes, and voxel models, the compaction of the root certificates, and the hashes of the distrusted keys.
6. **Shader archive recipes**: `shader-archive-gen` lists the compiled shaders of each platform in archive recipes under `archive/build/`.
   It rewrites a recipe only when its content changes, so an unchanged recipe does not rebuild the archives.
7. **Archive**: `archive-ninja-gen` reads the archive settings (`assets/archive/archive_settings.toml`) and recipes,
   and generates a Ninja file that compresses files with zstd and packs everything into `content.idx` + `content.pak`, producing separate archives for each platform (windows, macos, linux, web).
8. **Combined build**: `subninja-gen` aggregates all the above Ninja files using Ninja's `subninja` feature.

Each stage can also be run independently by invoking `ninja` on the individual `.ninja` file.

### Cleaning

To clean built assets, either run `ninja -t clean` in the build directory, or delete the application's build folder (e.g. `build/feature_showcase`).

## Build Output Directory Structure

Each application's asset build produces the following directory layout under `build/<app>/`:

```
build/<app>/
├── shaderbuild/          # Shader compilation intermediates
│   ├── shaders_pomdog.ninja
│   └── shaders_app.ninja
├── copybuild/            # Asset copy build files
│   ├── copy_pomdog.ninja
│   └── copy_app.ninja
├── content/              # Converted assets (pre-archive)
│   ├── shaders/
│   │   ├── glsl/
│   │   ├── webgl/
│   │   ├── d3d11/
│   │   ├── metal/
│   │   ├── vk/
│   │   └── reflect/
│   ├── fonts/
│   ├── textures/
│   └── ...
├── archive/
│   └── build/            # Auto-generated archive recipes
├── archivebuild/
│   ├── build.ninja
│   ├── windows/
│   │   └── content.idx-debug
│   ├── macos/
│   │   └── content.idx-debug
│   ├── linux/
│   │   └── content.idx-debug
│   └── web/
│       ├── content.idx-debug
│       └── zstd/
│           ├── files/        # A zstd frame for each file that requests zstd
│           └── dictionaries/ # Trained zstd dictionaries and their file lists
├── shipping/
│   ├── windows/          # Windows platform archive
│   │   ├── content.idx
│   │   └── content.pak
│   ├── macos/            # macOS platform archive
│   │   ├── content.idx
│   │   └── content.pak
│   ├── linux/            # Linux platform archive
│   │   ├── content.idx
│   │   └── content.pak
│   └── web/              # WebGL / Emscripten archive
│       ├── content.idx
│       └── content.pak
└── build.ninja           # Top-level combined build file
```

- **`content/`** contains converted assets before archiving.
  During development, this directory can be mounted as a VFS overlay so you can edit individual files without rebuilding the archive (see [Virtual File System](#virtual-file-system-vfs)).
- **`shipping/windows/`**, **`shipping/macos/`**, **`shipping/linux/`**, and **`shipping/web/`** contain the archived assets for each platform.
  Platform-specific packaging scripts further assemble these into distributable packages (see [Shipping](shipping.md)).
- **`archivebuild/`** contains debug index files (`content.idx-debug`) that map human-readable paths to their hash keys, and the zstd frames and dictionaries that the archives store.
  These are not included in shipping output.

## Shader Compilation

All shaders are written in [Slang](https://github.com/shader-slang/slang) (`.slang` files) and compiled to SPIR-V,
then cross-compiled to every target backend (GLSL, HLSL, Metal, SPIR-V) via `spirv-cross`.
The `shader-ninja-gen` tool reads a `shaderbuild.toml` recipe and generates a Ninja build file that orchestrates the full pipeline.

For details on the shader compilation toolchain, SPIR-V post-processing, known pitfalls, and the GLSL → Slang conversion reference, see [Shader Compilation](shader-compilation.md).

## Archive System

### File Layout

The archive system produces two companion files:

| File | Description |
|------|-------------|
| `content.idx` | FlatBuffers index: sorted array of xxHash-64 keys mapping to file offsets, sizes, and compression methods, and the zstd dictionaries |
| `content.pak` | Binary blob: the stored data of the files, each file stored as-is or as one zstd frame |
| `content.idx-debug` | Debug-only: maps human-readable paths to their hash keys, content hashes, and requested compression methods |

### FlatBuffers Schema (`schemas/archive.fbs`)

```flatbuffers
// schemas/archive_enum.fbs, shared with the debug index
enum ArchiveCompression : uint8 {
    None = 0,                    // Stored as-is
    Zstd = 1,                    // One Zstandard frame
    ZstdDictionary = 2,          // One Zstandard frame that needs a dictionary
}

// A struct, so the entries array stores each entry inline in 16 bytes
struct ArchiveEntry {
    start_offset : uint32;       // Byte offset into the .pak file
    uncompressed_size : uint32;  // Size of the original file
    compressed_size : uint32;    // Bytes stored in the .pak file
    compression : ArchiveCompression;
    dictionary_index : uint8;    // Index into the dictionaries array
}

// A struct, so the keys array stores each key inline in 16 bytes
struct ArchiveKey {
    key : uint64(key);           // xxHash-64 of the virtual file path
    index : uint32;              // Index into the entries array
}

table ArchiveDictionary {
    data : [uint8];              // A dictionary in the Zstandard dictionary format
}

table Archive {
    keys : [ArchiveKey];         // Sorted for O(log n) binary search
    entries : [ArchiveEntry];
    dictionaries : [ArchiveDictionary];
}
```

### Hashing

All path-to-key lookups use xxHash with a fixed seed:

```go
// tools/pkg/stringhash/string_hash.go
const Seed32 = uint32(20160723)   // xxHash-32 for shader reflection names
const Seed64 = uint64(20160723)   // xxHash-64 for archive file keys
```

### Archive Recipe

The `archive-content` tool accepts one or more TOML recipe files that list which files to include. Recipes can optionally target specific platforms:

```toml
# assets/archive/archive_fonts.toml
[[group]]
paths = [
    "fonts/NotoEmoji-Medium.ttf",
    "fonts/NotoSans-Regular.ttf",
    "fonts/NotoSansJP-Regular.ttf",
    "fonts/NotoSansKR-Regular.ttf",
    "fonts/NotoSansSC-Regular.ttf",
    "fonts/NotoSansTC-Regular.ttf",
    "fonts/NotoSansThai-Regular.ttf",
]
```

```toml
# Generated by shader-archive-gen
[[group]]
target_platforms = ["windows", "linux", "macos"]
paths = [
    "shaders/glsl/basic_effect_vs.glsl",
    "shaders/glsl/basic_effect_ps.glsl",
]

[[group]]
target_platforms = ["web"]
paths = [
    "shaders/webgl/basic_effect_vs.glsl",
    "shaders/webgl/basic_effect_ps.glsl",
]
```

`archive-content` skips groups whose `target_platforms` do not include the platform passed with `--platform`, producing a platform-specific archive.

> [!WARNING]
> Font files are large, so leave the fonts that an application does not use out of its archive, and include the fonts that it does use.
> The examples list only the fonts they load in their own `archive.toml`.
> An application that can ship every engine font may pass `assets/archive/archive_fonts.toml` to `archive-ninja-gen` instead.
> Because `assets/copybuild.toml` copies every engine font into the content directory,
> a font missing from the archive still loads during development when the content directory is mounted as an overlay, but fails to load in a shipping build, which reads only the archive.
> Make sure the archive includes every font that the application loads.

The `shader-archive-gen` tool can automatically generate archive recipes from `shaderbuild.toml`, listing all compiled shader outputs for each platform.
This avoids manually maintaining archive recipes for large numbers of shader files.
`archive-ninja-gen` reads every recipe when it generates the archive build, so the asset build runs `shader-archive-gen` before it.

### Compression

An archive settings file decides how the archive of each platform stores files.
`archive-ninja-gen` and `archive-content` require it with `-settings` and
`--settings`. Pomdog provides `assets/archive/archive_settings.toml`, which the
example asset build uses; a game can pass its own copy to change the strategies.
Each `[[strategy]]` applies to its target platforms, and every platform whose
archive is built must belong to one strategy. The default settings store the
desktop archives as-is, so memory-mapped archives serve reads without decoding,
and compress the web archive, where download size matters most:

```toml
[[strategy]]
target_platforms = ["windows", "macos", "linux"]
compression = "none"

[[strategy]]
target_platforms = ["web"]
compression = "zstd"

[strategy.zstd]
level = 19
min_saved_bytes = 32
max_ratio_percent = 95

[[strategy.zstd.dictionary]]
name = "structured"
max_size = 4096
paths = [
    "**/*.json",
    "**/*.svg",
    "**/*.tileset",
    "shaders/reflect/*.reflect",
    "shaders/webgl/*.glsl",
]
```

Decoding takes time while loading, so a zstd frame must save enough to be worth
it. `archive-content` stores a file as-is unless its frame saves at least
`min_saved_bytes` and is at most `max_ratio_percent` of the file size. Tiny
files and already-compressed data, such as PNG and Ogg Vorbis files, stay
uncompressed without separate recipe groups. A recipe group can still set
`compression` to override the strategy's method for its files.

Many assets are small structured files, such as shaders, JSON, and FlatBuffers
data, and zstd alone compresses a file of a few hundred bytes poorly. Such files
share much of their content, so a dictionary trained on them lets zstd compress
each file against that shared content. A `[[strategy.zstd.dictionary]]` is
trained on the files that request zstd and match its `paths`, and those files
are compressed with it. A file matches at most one dictionary. The archive index
stores the dictionaries that its entries use.

The asset build compresses offline with the zstd command-line tool, which
bootstrap builds from `thirdparty/zstd`. `archive-ninja-gen` reads the settings
and recipes when it generates the build, so Ninja trains each dictionary and
compresses each file in its own build edge. Ninja runs them in parallel and
reruns only the edges whose inputs changed. The frames and dictionaries go to
`build/<app>/archivebuild/<platform>/zstd/`, and `archive-content` only packs
them into the archive. Each zstd entry is one standard frame that stores the
content size and a checksum. Training uses one thread and a fixed dictionary ID,
so the same files and settings produce the same archive.

Files with identical stored bytes share them in the `.pak` file, even if they
restore different files, and keys of files stored in the same way share one
entry. The debug index records the method and dictionary requested for each file
and the size that they produced. `archive-inspect` lists the files stored as-is
after a fallback and the files that share stored bytes, and reports dictionaries
whose settings may be improved, which helps when tuning the settings.

VFS decodes a zstd entry on the first `view()` or nonempty `read()` call. The
engine's loaders use `view()`, which decodes the entry once into a buffer that
the file keeps until it is closed or destroyed. A whole-entry `read()` from the
beginning decodes directly into the caller's buffer; partial reads keep a decoded
copy in the file. A nonempty read of an entry declared empty still validates its
zstd frame. A file-stream archive passes the stored bytes to the decoder in
64 KiB chunks, so decoding needs a few hundred KiB besides the decoded content;
a memory-mapped archive decodes from the mapped bytes. An archive volume creates
the decoding dictionaries when it opens the index and keeps them in memory, so
an entry decodes without loading its dictionary again. A 4 KiB dictionary takes
about 30 KiB in memory.

## Virtual File System (VFS)

### Overview

The VFS API (`pomdog/vfs/`) lets asset loaders use the same virtual paths during
development, with loose files on disk, and in shipping builds, with packed
archives. The loading code can keep asking for `/assets/textures/player.png`
while the application chooses where that data comes from.

An overlay lets a loose file take priority over the matching archive entry. During
development, you can rebuild a texture into the overlay directory and load it
without repacking the archive. Files absent from the overlay still come from the
base archive.

A game with mod support can use the same mechanism for assets loaded by virtual
path: mount a mod directory over the shipped archive, and matching mod files take
priority when the game reads them. This changes which data the runtime sees while
leaving the product's archive files untouched. The game chooses which mods to
mount and how to reload assets it has already loaded.

### API

The application creates the VFS context and mounts its volumes before loading
assets. GameHost does not own the context or mount volumes.

```cpp
#include "pomdog/vfs/file_archive.h"
#include "pomdog/vfs/file_system.h"

// Create a VFS context
auto [fs, err] = vfs::create();

// Mount the base archive first. Prefer mmap where supported; use file I/O otherwise.
auto [vol, volErr] = vfs::openArchiveFile("content.idx", "content.pak", vfs::ArchiveIOMethod::PreferMmap);
auto mountErr = vfs::mount(fs, "/assets", std::move(vol), {.readOnly = true, .hashKeyLookup = true});

// Optionally overlay loose files at the same mount point.
auto overlayErr = vfs::mount(fs, "/assets", physicalPath, {.readOnly = true, .overlayFS = true});

// Open a file and view its whole content
auto [file, openErr] = vfs::open(fs, "/assets/textures/pomdog.png");
auto [bytes, viewErr] = file->view();
```

The snippet omits error handling for brevity.
Check each returned error before using the context, volume, or file.
`PreferMmap` falls back to standard I/O on platforms without mmap support; an actual open error must still be handled.
When no volume has the file, `vfs::isNotFound()` returns true for the error that `vfs::open()` returns, even after the caller wraps it.

For both reading and writing, lookup continues only on a not-found error;
permission errors and other failures are returned. `FileMode` requires read or
write access. Its `create`, `append`, and `truncate` flags require write access
and act independently: `create` permits creating a missing file, `truncate`
clears the file on open, and `append` writes at the end regardless of the seek
position. Without `create`, a missing file is an error. Set these flags to match
the intended write behavior.

### Mount Strategy

Applications typically configure VFS as follows:

1. **Archive mount**: Mount the packed archive at `/assets` with `hashKeyLookup = true`.
   This uses the sorted xxHash-64 key table in the `.idx` file for O(log n) lookup.
   The two-argument `openArchiveFile()` uses standard file I/O.
   The `PreferMmap` overload selects memory mapping on supported desktop platforms.
2. **Overlay mount**: Optionally mount a loose-file directory at the same `/assets` path with `overlayFS = true`.
   When overlay is enabled, loose files take priority over archive entries.
   This allows developers to iterate on individual assets without rebuilding the archive.

> [!NOTE]
> `File::view()` returns the whole content of a file as read-only
> bytes that stay valid until the file is closed or destroyed. For an
> uncompressed entry of a memory-mapped archive, the bytes are the mapping
> itself, so the loaders keep no copy of the file: the operating system pages
> the bytes in on access and can drop them under memory pressure. Other files
> read or decode their content once into a buffer that the file keeps.
> `File::read()` still copies data into the caller's buffer. A game keeps
> reading the archive it mapped until it opens the archive again;
> [archive-content](../tools/cmd/archive-content/README.md) can rebuild the
> archive while the game runs.

Check `getSize()` against the loader's resource limit before requesting a view;
a physical file or compressed entry may allocate its whole content. Check the
returned view size too, since a physical file can change. A file opened with
write access has no view, because later writes would make it stale; read such a
file with `read()`. `getSize()` flushes pending output before reporting the
current size. Opening an archive fails when its `.idx` or `.pak` file is empty,
and archive-content refuses to write an empty `.pak` file.

Views start at addresses aligned to `vfs::FileViewAlignment` (16 bytes), so
FlatBuffers data such as `.tileset` files can be read in place. archive-content
stores each entry at an aligned offset in the `.pak` file. In a memory-mapped
archive, `File::view()` returns an error for an entry at an unaligned offset,
which an archive built by an older archive-content has; rebuild such an archive.

The optional `pomdog::setupDefaultVFS()` helper in
`pomdog/vfs/default_vfs_setup.h` uses `PreferMmap`, requires the archive, and
adds a loose-file overlay when `assetsDir` is set. In a game application, call it
in `GameSetup::configure()` and transfer the context to the game before GameSetup
is destroyed.

VFS and this helper can also be used in a headless asset checker, a simulation,
or a CLI tool. Link `pomdog::vfs` and create the context from your own startup
code; no GameHost, window, or GPU is required. For layouts the helper does not
cover, such as loading only loose files, use `vfs::create()` and `vfs::mount()`
directly. See [Using Pomdog with CMake](using-pomdog-with-cmake.md) for library selection.

### Hash-Based Lookup

When `hashKeyLookup` is enabled, the VFS can look up files by their xxHash-64 key pair (mount volume hash + file path hash) instead of string comparison. This is the fast path used in shipping builds.

A lookup by hash key searches only the volumes mounted with `hashKeyLookup`.
A loose-file overlay cannot map a hash key back to a path, so it does not shadow archive entries for these lookups.
Load an asset by path to read its overlay file during development.

### Loader Functions

All loader functions accept a `std::shared_ptr<vfs::FileSystemContext>` as their first parameter:

```cpp
// Textures
auto [tex, err] = loadTexture2D(fs, graphicsDevice, "/assets/textures/pomdog.png");

// Shaders
auto [shader, err] = loadShaderAutomagically(fs, graphicsDevice, ...);

// Fonts
auto [font, err] = loadTrueTypeFont(fs, "/assets/fonts/NotoSans-Regular.ttf");

// 3D meshes, converted offline from glTF or MagicaVoxel
auto [mesh, err] = mesh3d::loadMeshData(fs, "/assets/glb/f15.mesh3d");
auto [buffers, err] = mesh3d::loadMeshBuffers(fs, graphicsDevice, *mesh,
    "/assets/glb/f15.mesh3dvertices",
    "/assets/glb/f15.mesh3dindices");

// Voxel data, converted offline from MagicaVoxel, which the runtime can edit
// and save to a writable volume
auto [voxelModel, err] = voxelmodel::loadVoxelModel(fs, "/assets/voxel_models/maidchan.voxelmodel");
auto err = voxelmodel::saveVoxelModel(fs, "/export/maidchan.voxelmodel", voxelModel);

// 2D skeletal animation data, converted offline from Spine JSON
auto [atlas, err] = createTextureAtlas(fs, graphicsDevice,
    "/assets/skeletal2d/skeleton.tileset",
    "/assets/skeletal2d/skeleton.png");
auto [skeleton, err] = skeletal2d::loadSkeletonData(fs, "/assets/skeletal2d/skeleton.skeleton_skel2d");
auto [skin, err] = skeletal2d::loadSkinData(fs, "/assets/skeletal2d/skeleton.skin_skel2d");
auto [clip, err] = skeletal2d::loadAnimationClipData(fs, "/assets/skeletal2d/skeleton.clip_skel2d");
auto [graph, err] = skeletal2d::loadAnimationGraph(fs, *clip, "/assets/skeletal2d/animgraph.animgraph_skel2d");

// SVG images
auto [tex, err] = loadTextureFromSVGFile(fs, graphicsDevice, "/assets/svg/icon.svg", 24, 24);

// Audio
auto [audio, err] = loadAudioClip(fs, audioEngine, "/assets/sounds/pong1.wav");

// Particles
auto [clip, err] = loadParticleClip(fs, "/assets/particles/fire2d.particlesclip");
```

## Build Tools Reference

All build tools are Go programs in `tools/cmd/`:

| Tool | Purpose |
|------|---------|
| `shader-ninja-gen` | Generates Ninja build files from `shaderbuild.toml` |
| `shader-archive-gen` | Converts `shaderbuild.toml` into archive recipe TOML |
| `spirv-rename-blocks` | Strips `_std140` suffix from UBO type names in SPIR-V |
| `spirv-patch-interface` | Restores dead-code eliminated PS input variables in SPIR-V |
| `spirv-strip-debug` | Strips debug and non-semantic instructions from SPIR-V |
| `spirv-shader-reflect` | Extracts reflection data (bindings) from SPIR-V |
| `glsl-rename-combined-samplers` | Rewrites `SPIRV_Cross_Combined*` sampler names back to original texture names |
| `spirv-link-validate` | Validates VS/PS interface compatibility |
| `spirv-entry-point-validate` | Validates that each SPIR-V module declares one entry point of its stage |
| `spine-json-to-skeletal2d` | Converts a Spine JSON skeleton to skeleton, skin, and clip files |
| `animation-graph-json-to-skeletal2d` | Converts an animation graph JSON to an animation graph file |
| `particle-clip-json-to-particles` | Converts a particle clip JSON to a particle clip file |
| `gltf-to-mesh3d-source` | Imports a glTF binary file into a mesh source |
| `mesh3d-source-to-mesh3d` | Optimizes a mesh source into a mesh file and raw vertices and indices files |
| `vox-to-voxelmodel` | Converts a MagicaVoxel file to a voxel model |
| `voxelmodel-to-vox` | Converts a voxel model to a MagicaVoxel file |
| `voxelmodel-to-mesh3d-source` | Turns the grids of a voxel model into the meshes of a mesh source |
| `archive-content` | Packs files into `.idx` + `.pak` archives |
| `archive-inspect` | Dumps archive contents for debugging |
| `archive-extract` | Restores the original files from `.idx` + `.pak` archives |
| `bootstrap-toolchain` | Downloads and sets up the build toolchain |
| `glsl-minifier` | Minifies GLSL source for shipping |

Shared packages live in `tools/pkg/`:

| Package | Purpose |
|---------|---------|
| `archives` | Archive recipes, archive settings, and the files that each archive stores |
| `magicavoxel` | MagicaVoxel `.vox` reader and writer |
| `ninja` | Ninja build file writer |
| `stringhash` | xxHash-32/64 with fixed seeds |
| `spirvreflect` | SPIR-V reflection data structures |
| `spvparse` | SPIR-V binary parser |
| `depfile` | Makefile-style dependency file parser |
| `zstdframe` | Zstandard frame and dictionary header parser |
| `voxelmodel` | Voxel model reader, writer, and validation |
