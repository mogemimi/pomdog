#!/usr/bin/env bash
set -euo pipefail

# build_test_shaders.sh builds each shader in tools/pkg/spirv/testdata/shaders
# the way the asset build does, for verify_dxbc. It writes the HLSL of
# spirv-cross to <out-dir>/hlsl, the shader that fxc compiles from the HLSL to
# <out-dir>/fxc, and the shader that spirv-to-dxbc converts to
# <out-dir>/converted. A shader named *_vs runs in the vertex stage, and one
# named *_ps runs in the pixel stage. Run it from the repository root in Git
# Bash after bootstrap.

if [ $# -ne 3 ]; then
    echo "usage: $0 <fxc.exe> <spirv-to-dxbc> <out-dir>" >&2
    exit 2
fi

FXC="$1"
CONVERTER="$2"
OUT_DIR="$3"
TOOLS_DIR="$PWD/build/tools"
SHADER_DIR="$PWD/tools/pkg/spirv/testdata/shaders"

mkdir -p "$OUT_DIR/spirv" "$OUT_DIR/hlsl" "$OUT_DIR/fxc" "$OUT_DIR/converted"
for src in "$SHADER_DIR"/*.slang; do
    name="$(basename "$src" .slang)"
    case "$name" in
        *_vs)
            stage=vertex
            hlsl_stage=vert
            profile=vs_4_0
            ;;
        *_ps)
            stage=fragment
            hlsl_stage=frag
            profile=ps_4_0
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
    "$TOOLS_DIR/spirv-cross" --hlsl --stage "$hlsl_stage" --shader-model 40 --relax-nan-checks \
        --rename-entry-point main "$name" "$hlsl_stage" \
        --output "$OUT_DIR/hlsl/$name.hlsl" "$renamed"
    # Git Bash rewrites arguments that start with a slash, so pass the options
    # of fxc with a dash.
    "$FXC" -nologo -T "$profile" -E "$name" -Fo "$OUT_DIR/fxc/$name.dxbc" "$OUT_DIR/hlsl/$name.hlsl" >/dev/null
    "$CONVERTER" -i "$renamed" -o "$OUT_DIR/converted/$name.dxbc"
    echo "$name"
done
