module github.com/mogemimi/pomdog/tools/pkg/metallib

go 1.26.0

require (
	github.com/mogemimi/pomdog/tools/pkg/spirv v0.0.0-00010101000000-000000000000
	github.com/mogemimi/pomdog/tools/pkg/spvparse v0.0.0-00010101000000-000000000000
)

replace (
	github.com/mogemimi/pomdog/tools/pkg/spirv => ../spirv
	github.com/mogemimi/pomdog/tools/pkg/spvparse => ../spvparse
)
