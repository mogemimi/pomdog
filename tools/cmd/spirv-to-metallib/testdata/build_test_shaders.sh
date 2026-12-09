#!/usr/bin/env bash
set -euo pipefail

# build_test_shaders.sh builds each shader in tools/pkg/spirv/testdata/shaders
# the way the asset build does, for verify_metallib. It writes the MSL of
# spirv-cross to <out-dir>/msl, the library that the Metal toolchain builds
# from the MSL to <out-dir>/xcode, and the library that spirv-to-metallib
# converts to <out-dir>/converted. A shader named *_vs runs in the vertex
# stage, and one named *_ps runs in the fragment stage. Run it from the
# repository root after bootstrap.

if [ $# -ne 2 ]; then
    echo "usage: $0 <spirv-to-metallib> <out-dir>" >&2
    exit 2
fi

CONVERTER="$1"
OUT_DIR="$2"
TOOLS_DIR="$PWD/build/tools"
SHADER_DIR="$PWD/tools/pkg/spirv/testdata/shaders"

mkdir -p "$OUT_DIR/spirv" "$OUT_DIR/msl" "$OUT_DIR/air" "$OUT_DIR/xcode" "$OUT_DIR/converted"
for src in "$SHADER_DIR"/*.slang; do
    name="$(basename "$src" .slang)"
    case "$name" in
        *_vs)
            stage=vertex
            msl_stage=vert
            ;;
        *_ps)
            stage=fragment
            msl_stage=frag
            ;;
        *)
            echo "$src: expected a name that ends in _vs or _ps" >&2
            exit 1
            ;;
    esac
    spv="$OUT_DIR/spirv/$name.spv"
    renamed="$OUT_DIR/spirv/$name.renamed.spv"
    "$TOOLS_DIR/slang/bin/slangc" "$src" -target spirv -stage "$stage" -entry "$name" -o "$spv"
    "$TOOLS_DIR/spirv-rename-blocks" -i "$spv" -o "$renamed"
    "$TOOLS_DIR/spirv-cross" --msl --stage "$msl_stage" --msl-version 20100 --msl-decoration-binding \
        --relax-nan-checks --rename-entry-point main "$name" "$msl_stage" \
        --output "$OUT_DIR/msl/$name.metal" "$renamed"
    xcrun -sdk macosx metal -std=macos-metal2.1 -mmacosx-version-min=13.0 \
        -c "$OUT_DIR/msl/$name.metal" -o "$OUT_DIR/air/$name.air"
    xcrun -sdk macosx metallib "$OUT_DIR/air/$name.air" -o "$OUT_DIR/xcode/$name.metallib"
    "$CONVERTER" -i "$renamed" -o "$OUT_DIR/converted/$name.metallib"
    echo "$name"
done
