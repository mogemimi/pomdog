// Copyright mogemimi. Distributed under the MIT license.

package main

import (
	"bytes"
	"flag"
	"fmt"
	"log"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"

	ninja "github.com/mogemimi/pomdog/tools/pkg/ninja"
)

type Env struct {
	InRecipe        string
	InSourceDir     string
	OutNinjaFile    string
	OutContentDir   string
	IntermediateDir string
	ToolDir         string
	DxcPath         string
	FxcPath         string
	LinkValidate    bool
	SpirvToDXBC     bool
	SpirvToMetallib bool
}

func main() {
	env := &Env{}
	flag.StringVar(&env.InRecipe, "recipe", "assets/shaders/shaderbuild.toml", "recipe")
	flag.StringVar(&env.InSourceDir, "indir", "assets/shaders", "input shader source directory")
	flag.StringVar(&env.OutNinjaFile, "outninja", "build/shaderbuild/build.ninja", "output ninja")
	flag.StringVar(&env.OutContentDir, "outdir", "examples/app/content", "output directory")
	flag.StringVar(&env.IntermediateDir, "intdir", "build/shaderbuild", "intermediate directory")
	flag.StringVar(&env.ToolDir, "tooldir", "build/tools", "tool directory")
	flag.StringVar(&env.DxcPath, "dxc", "", "path to DirectX Shader Compiler executable (dxc.exe)")
	flag.StringVar(&env.FxcPath, "fxc", "", "path to legacy HLSL compiler executable (fxc.exe)")
	flag.BoolVar(&env.LinkValidate, "link-validate", false, "enable shader program link validation using [[link]] entries in the recipe")
	flag.BoolVar(&env.SpirvToDXBC, "experimental-spirv-to-dxbc", false, "convert SPIR-V to Direct3D 11 DXBC with spirv-to-dxbc instead of fxc, on any OS")
	flag.BoolVar(&env.SpirvToMetallib, "experimental-spirv-to-metallib", false, "convert SPIR-V to Metal libraries with spirv-to-metallib instead of the Metal toolchain, on any OS")
	flag.Parse()

	if runtime.GOOS == "windows" {
		windowsSDKDirs := []string{
			"${programfiles(x86)}/Windows Kits/10/bin/10.0.28000.0/x64",
			"${programfiles(x86)}/Windows Kits/10/bin/10.0.26100.0/x64",
			"${programfiles(x86)}/Windows Kits/10/bin/10.0.22621.0/x64",
			"${programfiles(x86)}/Windows Kits/10/bin/10.0.22000.0/x64",
			"${programfiles(x86)}/Windows Kits/10/bin/10.0.17134.0/x64",
			"${programfiles(x86)}/Windows Kits/10/bin/10.0.16299.0/x64",
		}

		if len(env.DxcPath) == 0 {
			for _, dir := range windowsSDKDirs {
				exe := filepath.ToSlash(filepath.Clean(os.ExpandEnv(dir + "/dxc.exe")))

				if _, err := os.Stat(exe); err != nil {
					if !os.IsNotExist(err) {
						log.Fatal(err)
					}
					continue
				}

				cmd := exec.Command(exe, "--version")
				var stdout bytes.Buffer
				var stderr bytes.Buffer
				cmd.Stdout = &stdout
				cmd.Stderr = &stderr
				if err := cmd.Run(); err == nil && len(stderr.Bytes()) == 0 {
					env.DxcPath = exe
					break
				}
			}

			if len(env.DxcPath) == 0 {
				fmt.Fprintln(os.Stderr, "dxc.exe: command not found")
				os.Exit(1)
			}
		}

		if len(env.FxcPath) == 0 && !env.SpirvToDXBC {
			for _, dir := range windowsSDKDirs {
				exe := filepath.ToSlash(filepath.Clean(os.ExpandEnv(dir + "/fxc.exe")))

				if _, err := os.Stat(exe); err != nil {
					if !os.IsNotExist(err) {
						log.Fatal(err)
					}
					continue
				}

				env.FxcPath = exe
				break
			}

			if len(env.FxcPath) == 0 {
				fmt.Fprintln(os.Stderr, "fxc.exe: command not found")
				os.Exit(1)
			}
		}
	}

	if err := run(env); err != nil {
		log.Fatal(err)
	}
}

func run(env *Env) error {
	if abs, err := filepath.Abs(env.IntermediateDir); err == nil {
		env.IntermediateDir = filepath.Clean(abs)
	}
	if abs, err := filepath.Abs(env.InSourceDir); err == nil {
		env.InSourceDir = filepath.Clean(abs)
	}
	if abs, err := filepath.Abs(env.OutContentDir); err == nil {
		env.OutContentDir = filepath.Clean(abs)
	}
	if abs, err := filepath.Abs(env.OutNinjaFile); err == nil {
		env.OutNinjaFile = filepath.Clean(abs)
	}
	if abs, err := filepath.Abs(env.ToolDir); err == nil {
		env.ToolDir = filepath.Clean(abs)
	}

	recipe := &Recipe{}
	if err := recipe.ReadFile(env.InRecipe); err != nil {
		return fmt.Errorf("os.ReadFile() failed: %w", err)
	}

	gen := &ninja.Generator{}

	gen.AddVariable(ninja.NewVariableAsPath("glslang_exe", filepath.Join(env.ToolDir, "glslang")))
	gen.AddRule(&ninja.Rule{
		Name:    "compile_glsl_to_spirv",
		Command: "$glslang_exe -S $stage --entry-point $entrypoint --client vulkan100 -o $out $in",
	})

	gen.AddVariable(ninja.NewVariableAsPath("slangc_exe", filepath.Join(env.ToolDir, "slang", "bin", "slangc")))
	gen.AddRule(&ninja.Rule{
		Name:    "compile_slang_to_spirv",
		Command: "$slangc_exe $in -target spirv -stage $stage -entry $entrypoint -o $out",
	})

	gen.AddVariable(ninja.NewVariableAsPath("spirv_cross_exe", filepath.Join(env.ToolDir, "spirv-cross")))
	// NOTE: slangc emits min, max, and clamp as the NaN-aware NMin, NMax, and
	// NClamp of SPIR-V, as HLSL defines them. --relax-nan-checks turns them into
	// the plain min, max, and clamp of each target, which GLSL otherwise wraps
	// in isnan() checks and MSL emits as precise::min. HLSL keeps min and max
	// either way. Shaders that need NaN to win or lose a comparison should
	// check isnan() themselves.
	gen.AddRule(&ninja.Rule{
		Name:    "transpile_spirv_to_glsl_es300",
		Command: "$spirv_cross_exe --es --version 300 --remove-unused-variables --relax-nan-checks --stage $stage --rename-entry-point main $entrypoint $stage --output $out $in",
	})
	gen.AddRule(&ninja.Rule{
		Name:    "transpile_spirv_to_glsl_desktop330",
		Command: "$spirv_cross_exe --no-es --version 410 --remove-unused-variables --no-420pack-extension --relax-nan-checks --stage $stage --rename-entry-point main $entrypoint $stage --output $out $in",
	})
	// NOTE: --msl-decoration-binding makes the [[buffer(n)]], [[texture(n)]], and
	// [[sampler(n)]] indices follow the SPIR-V binding numbers, as HLSL registers
	// do. Without it, spirv-cross numbers only the resources that the shader uses,
	// so an unused binding shifts the others away from the slots that the engine sets.
	gen.AddRule(&ninja.Rule{
		Name:    "transpile_spirv_to_metal",
		Command: "$spirv_cross_exe --msl --stage $stage --msl-version 20100 --msl-decoration-binding --relax-nan-checks --rename-entry-point main $entrypoint $stage --output $out $in",
	})
	gen.AddRule(&ninja.Rule{
		Name:    "transpile_spirv_to_hlsl_sm60",
		Command: "$spirv_cross_exe --hlsl --stage $stage --shader-model 60 --relax-nan-checks --rename-entry-point main $entrypoint $stage --output $out $in",
	})
	gen.AddRule(&ninja.Rule{
		Name:    "transpile_spirv_to_hlsl_sm40",
		Command: "$spirv_cross_exe --hlsl --stage $stage --shader-model 40 --relax-nan-checks --rename-entry-point main $entrypoint $stage --output $out $in",
	})

	gen.AddVariable(ninja.NewVariableAsPath("glsl_minifier_exe", filepath.Join(env.ToolDir, "glsl-minifier")))
	gen.AddRule(&ninja.Rule{
		Name:    "minify_glsl",
		Command: "$glsl_minifier_exe -i $in -o $out",
	})

	gen.AddVariable(ninja.NewVariableAsPath("glsl_rename_combined_samplers_exe", filepath.Join(env.ToolDir, "glsl-rename-combined-samplers")))
	gen.AddRule(&ninja.Rule{
		Name:    "rename_combined_samplers",
		Command: "$glsl_rename_combined_samplers_exe --spirvcross $spirv_cross_exe -spv $spv -i $in -o $out",
	})

	gen.AddVariable(ninja.NewVariableAsPath("spirv_shader_reflect_exe", filepath.Join(env.ToolDir, "spirv-shader-reflect")))
	gen.AddRule(&ninja.Rule{
		Name:    "reflect_spirv",
		Command: "$spirv_shader_reflect_exe --spirvcross $spirv_cross_exe -i $in -o $out",
	})

	gen.AddVariable(ninja.NewVariableAsPath("spirv_patch_interface_exe", filepath.Join(env.ToolDir, "spirv-patch-interface")))
	gen.AddRule(&ninja.Rule{
		Name:    "patch_spirv_interface",
		Command: "$spirv_patch_interface_exe -vs $vs_spv -ps $in -o $out",
	})

	gen.AddVariable(ninja.NewVariableAsPath("spirv_rename_blocks_exe", filepath.Join(env.ToolDir, "spirv-rename-blocks")))
	gen.AddRule(&ninja.Rule{
		Name:    "rename_spirv_blocks",
		Command: "$spirv_rename_blocks_exe -i $in -o $out",
	})

	gen.AddVariable(ninja.NewVariableAsPath("spirv_strip_debug_exe", filepath.Join(env.ToolDir, "spirv-strip-debug")))
	gen.AddRule(&ninja.Rule{
		Name:    "strip_spirv_debug",
		Command: "$spirv_strip_debug_exe --strip-debug --strip-nonsemantic -i $in -o $out",
	})

	gen.AddVariable(ninja.NewVariableAsPath("spirv_entry_point_validate_exe", filepath.Join(env.ToolDir, "spirv-entry-point-validate")))
	gen.AddRule(&ninja.Rule{
		Name:    "validate_entry_point",
		Command: "$spirv_entry_point_validate_exe -i $in -stage $stage -stamp $out",
	})

	if env.LinkValidate {
		gen.AddVariable(ninja.NewVariableAsPath("spirv_link_validate_exe", filepath.Join(env.ToolDir, "spirv-link-validate")))
		gen.AddRule(&ninja.Rule{
			Name:    "validate_link",
			Command: "$spirv_link_validate_exe -vs $vs_spv -ps $ps_spv -stamp $out",
		})
	}

	// NOTE: -std matches the Metal Shading Language version that spirv-cross
	// emits (--msl-version 20100), and -mmacosx-version-min matches the minimum
	// macOS version of the engine (MACOSX_DEPLOYMENT_TARGET in cmake/pomdog),
	// so that the .metallib loads on every macOS version that the engine supports.
	gen.AddRule(&ninja.Rule{
		Name:    "compile_metal",
		Command: "xcrun -sdk macosx metal -std=macos-metal2.1 -mmacosx-version-min=13.0 -c $in -o $out -MMD -MF $out.d",
		DepFile: "$out.d",
		Deps:    "gcc",
	})
	gen.AddRule(&ninja.Rule{
		Name:    "link_metal",
		Command: "xcrun -sdk macosx metallib $in -o $out",
	})

	// NOTE: spirv-to-metallib converts the SPIR-V subset of the recipes to
	// Metal libraries for macOS 13 without Xcode, so the experimental mode
	// builds .metallib files on every OS. See docs/shader-compilation.md.
	// Each conversion depends on the converter, so a rebuilt converter converts
	// the shaders again.
	spirvToMetallibExe := filepath.Join(env.ToolDir, "spirv-to-metallib")
	if runtime.GOOS == "windows" {
		spirvToMetallibExe += ".exe"
	}
	gen.AddVariable(ninja.NewVariableAsPath("spirv_to_metallib_exe", spirvToMetallibExe))
	gen.AddRule(&ninja.Rule{
		Name:    "convert_spirv_to_metallib",
		Command: "$spirv_to_metallib_exe -i $in -o $out",
	})

	gen.AddVariable(ninja.NewVariableAsPath("dxc_exe", env.DxcPath))
	gen.AddRule(&ninja.Rule{
		Name:    "compile_dxil",
		Command: "$dxc_exe -T $stage -E $entrypoint -Fo $out $in",
	})

	gen.AddVariable(ninja.NewVariableAsPath("fxc_exe", env.FxcPath))
	gen.AddVariable(ninja.NewVariableAsPath("fxc_wrapper_exe", filepath.Join(env.ToolDir, "fxc-wrapper")))
	gen.AddRule(&ninja.Rule{
		Name:    "compile_dxbc",
		Command: `$fxc_wrapper_exe "$fxc_exe" /nologo /T $stage /E $entrypoint /Fo $out $in`,
	})

	// NOTE: spirv-to-dxbc converts the SPIR-V subset of the recipes to
	// Shader Model 4.0 DXBC without fxc, so the experimental mode builds DXBC
	// on every OS. See docs/shader-compilation.md. Each conversion depends on
	// the converter, so a rebuilt converter converts the shaders again.
	spirvToDXBCExe := filepath.Join(env.ToolDir, "spirv-to-dxbc")
	if runtime.GOOS == "windows" {
		spirvToDXBCExe += ".exe"
	}
	gen.AddVariable(ninja.NewVariableAsPath("spirv_to_dxbc_exe", spirvToDXBCExe))
	gen.AddRule(&ninja.Rule{
		Name:    "convert_spirv_to_dxbc",
		Command: "$spirv_to_dxbc_exe -i $in -o $out",
	})

	gen.AddRule(&ninja.Rule{
		Name:    "copy_file",
		Command: "cp $in $out",
	})

	intermediateSpirvDir := filepath.Join(env.IntermediateDir, "spirv")
	intermediateGLSLDesktop330Dir := filepath.Join(env.IntermediateDir, "glsl_desktop330")
	intermediateGLSLES300Dir := filepath.Join(env.IntermediateDir, "glsl_es300")
	intermediateMetalDir := filepath.Join(env.IntermediateDir, "metal")
	intermediateHLSLD3D11Dir := filepath.Join(env.IntermediateDir, "hlsl_d3d11")
	intermediateHLSLD3D12Dir := filepath.Join(env.IntermediateDir, "hlsl_d3d12")
	intermediateEntryPointDir := filepath.Join(env.IntermediateDir, "entry_point_validate")

	outReflectDir := filepath.Join(env.OutContentDir, "reflect")
	outGLSLDesktopDir := filepath.Join(env.OutContentDir, "glsl")
	outGLSLWebGLDir := filepath.Join(env.OutContentDir, "webgl")
	outMetalDir := filepath.Join(env.OutContentDir, "metal")
	outD3D11Dir := filepath.Join(env.OutContentDir, "d3d11")
	outD3D12Dir := filepath.Join(env.OutContentDir, "d3d12")
	outVulkanDir := filepath.Join(env.OutContentDir, "vk")

	// NOTE: Pre-compute post-rename SPV paths for cross-referencing (e.g. vsout references).
	renamedSpvPath := make(map[string]string)
	for _, build := range recipe.Builds {
		spv := filepath.Join(intermediateSpirvDir, build.Name+".spv")
		if strings.HasSuffix(build.Source, ".slang") {
			spv = filepath.Join(intermediateSpirvDir, build.Name+".renamed.spv")
		}
		if build.VSOut != "" {
			spv = filepath.Join(intermediateSpirvDir, build.Name+".patched.spv")
		}
		renamedSpvPath[build.Name] = spv
	}

	for _, build := range recipe.Builds {
		isSlang := strings.HasSuffix(build.Source, ".slang")

		frontendStage, backendStage := func() (string, string) {
			switch build.Stage {
			case "vs":
				if isSlang {
					return "vertex", "vert"
				}
				return "vert", "vert"
			case "ps":
				if isSlang {
					return "fragment", "frag"
				}
				return "frag", "frag"
			}
			return "unknown", "unknown"
		}()

		// NOTE: The stage names that spirv-entry-point-validate takes.
		validateStage := func() string {
			switch build.Stage {
			case "vs":
				return "vertex"
			case "ps":
				return "fragment"
			}
			return "unknown"
		}()

		compileRule := "compile_glsl_to_spirv"
		if isSlang {
			compileRule = "compile_slang_to_spirv"
		}

		slangcSpv := filepath.Join(intermediateSpirvDir, build.Name+".spv")
		gen.AddBuild(&ninja.Build{
			Rule:    compileRule,
			OutFile: slangcSpv,
			InFiles: []string{filepath.Join(env.InSourceDir, build.Source)},
			Variables: []*ninja.Variable{
				ninja.NewVariableAsString("stage", frontendStage),
				ninja.NewVariableAsString("entrypoint", build.EntryPoint),
			},
		})
		spvFile := slangcSpv

		// NOTE: Strip _std140 suffix from UBO type names added by slangc
		if isSlang {
			renamedSpv := filepath.Join(intermediateSpirvDir, build.Name+".renamed.spv")
			gen.AddBuild(&ninja.Build{
				Rule:    "rename_spirv_blocks",
				OutFile: renamedSpv,
				InFiles: []string{spvFile},
			})
			spvFile = renamedSpv
		}

		// NOTE: Patch PS SPIR-V to restore interface variables eliminated by slangc
		if build.VSOut != "" {
			vsSpv, ok := renamedSpvPath[build.VSOut]
			if !ok {
				return fmt.Errorf("failed to find renamed SPIR-V path for %q", build.VSOut)
			}
			patchedSpv := filepath.Join(intermediateSpirvDir, build.Name+".patched.spv")
			gen.AddBuild(&ninja.Build{
				Rule:            "patch_spirv_interface",
				OutFile:         patchedSpv,
				InFiles:         []string{spvFile},
				ImplicitInFiles: []string{vsSpv},
				Variables: []*ninja.Variable{
					ninja.NewVariableAsPath("vs_spv", vsSpv),
				},
			})
			spvFile = patchedSpv
		}

		// NOTE: Check that the SPIR-V declares one entry point of the stage before
		// any backend uses it. The Metal backend takes the only function of each
		// .metallib, so every output depends on the stamp of this check.
		entryPointStamp := filepath.Join(intermediateEntryPointDir, build.Name+".stamp")
		gen.AddBuild(&ninja.Build{
			Rule:    "validate_entry_point",
			OutFile: entryPointStamp,
			InFiles: []string{spvFile},
			Variables: []*ninja.Variable{
				ninja.NewVariableAsString("stage", validateStage),
			},
		})

		{
			transpiled := filepath.Join(intermediateGLSLES300Dir, build.Name+".glsl")
			renamed := filepath.Join(intermediateGLSLES300Dir, build.Name+".renamed.glsl")
			minified := filepath.Join(intermediateGLSLES300Dir, build.Name+".minified.glsl")
			shipping := filepath.Join(outGLSLWebGLDir, build.Name+".glsl")

			gen.AddBuild(&ninja.Build{
				Rule:            "transpile_spirv_to_glsl_es300",
				OutFile:         transpiled,
				InFiles:         []string{spvFile},
				ImplicitInFiles: []string{entryPointStamp},
				Variables: []*ninja.Variable{
					ninja.NewVariableAsString("stage", backendStage),
					ninja.NewVariableAsString("entrypoint", build.EntryPoint),
				},
			})

			gen.AddBuild(&ninja.Build{
				Rule:            "rename_combined_samplers",
				OutFile:         renamed,
				InFiles:         []string{transpiled},
				ImplicitInFiles: []string{spvFile},
				Variables: []*ninja.Variable{
					ninja.NewVariableAsPath("spv", spvFile),
				},
			})

			gen.AddBuild(&ninja.Build{
				Rule:    "minify_glsl",
				OutFile: minified,
				InFiles: []string{renamed},
				Variables: []*ninja.Variable{
					ninja.NewVariableAsString("stage", backendStage),
					ninja.NewVariableAsString("entrypoint", build.EntryPoint),
				},
			})

			gen.AddBuild(&ninja.Build{
				Rule:    "copy_file",
				OutFile: shipping,
				InFiles: []string{minified},
			})
		}
		{
			transpiled := filepath.Join(intermediateGLSLDesktop330Dir, build.Name+".glsl")
			renamed := filepath.Join(intermediateGLSLDesktop330Dir, build.Name+".renamed.glsl")
			minified := filepath.Join(intermediateGLSLDesktop330Dir, build.Name+".minified.glsl")
			shipping := filepath.Join(outGLSLDesktopDir, build.Name+".glsl")

			gen.AddBuild(&ninja.Build{
				Rule:            "transpile_spirv_to_glsl_desktop330",
				OutFile:         transpiled,
				InFiles:         []string{spvFile},
				ImplicitInFiles: []string{entryPointStamp},
				Variables: []*ninja.Variable{
					ninja.NewVariableAsString("stage", backendStage),
					ninja.NewVariableAsString("entrypoint", build.EntryPoint),
				},
			})

			gen.AddBuild(&ninja.Build{
				Rule:            "rename_combined_samplers",
				OutFile:         renamed,
				InFiles:         []string{transpiled},
				ImplicitInFiles: []string{spvFile},
				Variables: []*ninja.Variable{
					ninja.NewVariableAsPath("spv", spvFile),
				},
			})

			gen.AddBuild(&ninja.Build{
				Rule:    "minify_glsl",
				OutFile: minified,
				InFiles: []string{renamed},
				Variables: []*ninja.Variable{
					ninja.NewVariableAsString("stage", backendStage),
					ninja.NewVariableAsString("entrypoint", build.EntryPoint),
				},
			})

			gen.AddBuild(&ninja.Build{
				Rule:    "copy_file",
				OutFile: shipping,
				InFiles: []string{minified},
			})
		}
		{
			transpiled := filepath.Join(intermediateMetalDir, build.Name+".metal")
			compiled := filepath.Join(intermediateMetalDir, build.Name+".air")
			shipping := filepath.Join(outMetalDir, build.Name+".metallib")

			if env.SpirvToMetallib {
				gen.AddBuild(&ninja.Build{
					Rule:            "convert_spirv_to_metallib",
					OutFile:         shipping,
					InFiles:         []string{spvFile},
					ImplicitInFiles: []string{entryPointStamp, spirvToMetallibExe},
				})
			} else {
				gen.AddBuild(&ninja.Build{
					Rule:            "transpile_spirv_to_metal",
					OutFile:         transpiled,
					InFiles:         []string{spvFile},
					ImplicitInFiles: []string{entryPointStamp},
					Variables: []*ninja.Variable{
						ninja.NewVariableAsString("stage", backendStage),
						ninja.NewVariableAsString("entrypoint", build.EntryPoint),
					},
				})
			}

			// NOTE: The compile_metal and link_metal rules run the Metal compiler
			// through `xcrun`, which comes with Xcode, so the build ships .metallib
			// files only on macOS, as it ships DXIL and DXBC only on Windows.
			if os := runtime.GOOS; os == "darwin" && !env.SpirvToMetallib {
				gen.AddBuild(&ninja.Build{
					Rule:    "compile_metal",
					OutFile: compiled,
					InFiles: []string{transpiled},
				})

				gen.AddBuild(&ninja.Build{
					Rule:    "link_metal",
					OutFile: shipping,
					InFiles: []string{compiled},
				})
			}
		}
		{
			transpiledD3D12 := filepath.Join(intermediateHLSLD3D12Dir, build.Name+".hlsl")
			transpiledD3D11 := filepath.Join(intermediateHLSLD3D11Dir, build.Name+".hlsl")
			shippingD3D12 := filepath.Join(outD3D12Dir, build.Name+".dxil")
			shippingD3D11 := filepath.Join(outD3D11Dir, build.Name+".dxbc")

			gen.AddBuild(&ninja.Build{
				Rule:            "transpile_spirv_to_hlsl_sm60",
				OutFile:         transpiledD3D12,
				InFiles:         []string{spvFile},
				ImplicitInFiles: []string{entryPointStamp},
				Variables: []*ninja.Variable{
					ninja.NewVariableAsString("stage", backendStage),
					ninja.NewVariableAsString("entrypoint", build.EntryPoint),
				},
			})

			if env.SpirvToDXBC {
				gen.AddBuild(&ninja.Build{
					Rule:            "convert_spirv_to_dxbc",
					OutFile:         shippingD3D11,
					InFiles:         []string{spvFile},
					ImplicitInFiles: []string{entryPointStamp, spirvToDXBCExe},
				})
			} else {
				gen.AddBuild(&ninja.Build{
					Rule:            "transpile_spirv_to_hlsl_sm40",
					OutFile:         transpiledD3D11,
					InFiles:         []string{spvFile},
					ImplicitInFiles: []string{entryPointStamp},
					Variables: []*ninja.Variable{
						ninja.NewVariableAsString("stage", backendStage),
						ninja.NewVariableAsString("entrypoint", build.EntryPoint),
					},
				})
			}

			if os := runtime.GOOS; os == "windows" {
				dxilProfile := func() string {
					switch build.Stage {
					case "vs":
						return "vs_6_0"
					case "ps":
						return "ps_6_0"
					}
					return "unknown"
				}()

				gen.AddBuild(&ninja.Build{
					Rule:    "compile_dxil",
					OutFile: shippingD3D12,
					InFiles: []string{transpiledD3D12},
					Variables: []*ninja.Variable{
						ninja.NewVariableAsString("stage", dxilProfile),
						ninja.NewVariableAsString("entrypoint", build.EntryPoint),
					},
				})

				if !env.SpirvToDXBC {
					dxbcProfile := func() string {
						switch build.Stage {
						case "vs":
							return "vs_4_0"
						case "ps":
							return "ps_4_0"
						}
						return "unknown"
					}()

					gen.AddBuild(&ninja.Build{
						Rule:    "compile_dxbc",
						OutFile: shippingD3D11,
						InFiles: []string{transpiledD3D11},
						Variables: []*ninja.Variable{
							ninja.NewVariableAsString("stage", dxbcProfile),
							ninja.NewVariableAsString("entrypoint", build.EntryPoint),
						},
					})
				}
			}
		}
		{
			strippedSpv := filepath.Join(intermediateSpirvDir, build.Name+".stripped.spv")
			shipping := filepath.Join(outVulkanDir, build.Name+".spv")

			gen.AddBuild(&ninja.Build{
				Rule:            "strip_spirv_debug",
				OutFile:         strippedSpv,
				InFiles:         []string{spvFile},
				ImplicitInFiles: []string{entryPointStamp},
			})

			gen.AddBuild(&ninja.Build{
				Rule:    "copy_file",
				OutFile: shipping,
				InFiles: []string{strippedSpv},
			})
		}
		{
			reflection := filepath.Join(outReflectDir, build.Name+".reflect")

			gen.AddBuild(&ninja.Build{
				Rule:            "reflect_spirv",
				OutFile:         reflection,
				InFiles:         []string{spvFile},
				ImplicitInFiles: []string{entryPointStamp},
			})
		}
	}

	// NOTE: Add link validation build edges
	intermediateLinkDir := filepath.Join(env.IntermediateDir, "link_validate")
	if env.LinkValidate {
		for _, link := range recipe.Links {
			vsSpv, ok := renamedSpvPath[link.VS]
			if !ok {
				return fmt.Errorf("failed to find renamed SPIR-V path for %q", link.VS)
			}
			psSpv, ok := renamedSpvPath[link.PS]
			if !ok {
				return fmt.Errorf("failed to find renamed SPIR-V path for %q", link.PS)
			}
			stampFile := filepath.Join(intermediateLinkDir, link.Name+".stamp")

			gen.AddBuild(&ninja.Build{
				Rule:    "validate_link",
				OutFile: stampFile,
				InFiles: []string{vsSpv, psSpv},
				Variables: []*ninja.Variable{
					ninja.NewVariableAsPath("vs_spv", vsSpv),
					ninja.NewVariableAsPath("ps_spv", psSpv),
				},
			})
		}
	}

	if err := os.MkdirAll(env.IntermediateDir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(intermediateSpirvDir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(intermediateGLSLDesktop330Dir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(intermediateGLSLES300Dir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(intermediateMetalDir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(intermediateEntryPointDir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if env.LinkValidate && len(recipe.Links) > 0 {
		if err := os.MkdirAll(intermediateLinkDir, os.ModePerm); err != nil {
			return fmt.Errorf("os.MkdirAll() failed: %w", err)
		}
	}
	if err := os.MkdirAll(outReflectDir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(outGLSLDesktopDir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(outGLSLWebGLDir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(outMetalDir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(intermediateHLSLD3D11Dir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(intermediateHLSLD3D12Dir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(outD3D11Dir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(outD3D12Dir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}
	if err := os.MkdirAll(outVulkanDir, os.ModePerm); err != nil {
		return fmt.Errorf("os.MkdirAll() failed: %w", err)
	}

	content := gen.Generate()

	f, err := os.Create(env.OutNinjaFile)
	if err != nil {
		return fmt.Errorf("os.Create() failed: %w", err)
	}
	defer f.Close()

	if _, err := f.WriteString(content); err != nil {
		return fmt.Errorf("f.WriteString() failed: %w", err)
	}

	return nil
}
