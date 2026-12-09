module github.com/mogemimi/pomdog/tools/cmd/spirv-to-metallib

go 1.26.0

require github.com/mogemimi/pomdog/tools/pkg/metallib v0.0.0-00010101000000-000000000000

require (
	github.com/mogemimi/pomdog/tools/pkg/spirv v0.0.0-00010101000000-000000000000 // indirect
	github.com/mogemimi/pomdog/tools/pkg/spvparse v0.0.0-00010101000000-000000000000 // indirect
)

replace (
	github.com/mogemimi/pomdog/tools/pkg/metallib => ../../pkg/metallib
	github.com/mogemimi/pomdog/tools/pkg/spirv => ../../pkg/spirv
	github.com/mogemimi/pomdog/tools/pkg/spvparse => ../../pkg/spvparse
)
