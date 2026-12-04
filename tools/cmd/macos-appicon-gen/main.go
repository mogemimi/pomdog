// Copyright mogemimi. Distributed under the MIT license.

package main

import (
	"flag"
	"fmt"
	"image"
	"image/color"
	"image/png"
	"math"
	"os"
	"path/filepath"
	"strconv"
	"strings"

	"golang.org/x/image/draw"
)

// NOTE: The macOS app icon grid places an 824x824 rounded square (the plate)
// at the center of a 1024x1024 canvas. The 100 px margins leave room for the
// drop shadow, and the system recognizes icons drawn on this grid.
const (
	canvasSize = 1024
	plateSize  = 824

	// NOTE: A superellipse |x|^5 + |y|^5 = 1 approximates the continuous-corner
	// rounded square of macOS icons. Its diagonal point lies within 1 px of the
	// diagonal point of an 824 px square with a 185.4 px corner radius.
	plateExponent = 5

	// NOTE: Subsamples per pixel axis for anti-aliasing the plate edge.
	plateSubsamples = 8

	// NOTE: The shadow follows the macOS icon templates: black at 30% opacity,
	// 10 px below the plate, with a 10 px blur.
	shadowOffsetY = 10
	shadowSigma   = 5.0
	shadowOpacity = 0.3
)

type iconEntry struct {
	Size  int // Size in points, as in "16x16"
	Scale int // 1 or 2
}

// NOTE: The ten images that an AppIcon.appiconset for macOS contains.
var iconEntries = []iconEntry{
	{Size: 16, Scale: 1},
	{Size: 16, Scale: 2},
	{Size: 32, Scale: 1},
	{Size: 32, Scale: 2},
	{Size: 128, Scale: 1},
	{Size: 128, Scale: 2},
	{Size: 256, Scale: 1},
	{Size: 256, Scale: 2},
	{Size: 512, Scale: 1},
	{Size: 512, Scale: 2},
}

func (e iconEntry) pixelSize() int {
	return e.Size * e.Scale
}

func (e iconEntry) filename() string {
	if e.Scale == 1 {
		return fmt.Sprintf("icon_%dx%d.png", e.Size, e.Size)
	}
	return fmt.Sprintf("icon_%dx%d@%dx.png", e.Size, e.Size, e.Scale)
}

type Options struct {
	InFile       string
	OutDir       string
	Background   string
	ContentScale float64
	Shadow       bool
}

func main() {
	var options Options
	flag.StringVar(&options.InFile, "in", "", "input artwork (*.png)")
	flag.StringVar(&options.OutDir, "o", "", "output directory (*.appiconset)")
	flag.StringVar(&options.Background, "background", "", "plate color (#RRGGBB or #RRGGBBAA)")
	flag.Float64Var(&options.ContentScale, "content-scale", 1.0, "artwork size relative to the plate")
	flag.BoolVar(&options.Shadow, "shadow", true, "draw the drop shadow below the plate")
	flag.Parse()

	if err := run(&options); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}

func run(options *Options) error {
	if options.InFile == "" {
		return fmt.Errorf("input file is required (-in)")
	}
	if options.OutDir == "" {
		return fmt.Errorf("output directory is required (-o)")
	}
	if options.Background == "" {
		return fmt.Errorf("plate color is required (-background)")
	}
	background, err := parseHexColor(options.Background)
	if err != nil {
		return fmt.Errorf("failed to parse plate color: %w", err)
	}
	if !(options.ContentScale > 0) {
		return fmt.Errorf("content scale must be > 0, got %v", options.ContentScale)
	}

	inFile, err := os.Open(options.InFile)
	if err != nil {
		return fmt.Errorf("failed to open input file: %w", err)
	}
	defer inFile.Close()

	artwork, _, err := image.Decode(inFile)
	if err != nil {
		return fmt.Errorf("failed to decode input file %s: %w", options.InFile, err)
	}

	master := composeIcon(artwork, background, options.ContentScale, options.Shadow)

	if err := os.MkdirAll(options.OutDir, os.ModePerm); err != nil {
		return fmt.Errorf("failed to create output directory: %w", err)
	}

	for _, entry := range iconEntries {
		size := entry.pixelSize()
		img := image.NewRGBA(image.Rect(0, 0, size, size))
		draw.CatmullRom.Scale(img, img.Bounds(), master, master.Bounds(), draw.Src, nil)

		if err := writePNG(filepath.Join(options.OutDir, entry.filename()), img); err != nil {
			return err
		}
	}

	contentsPath := filepath.Join(options.OutDir, "Contents.json")
	if err := os.WriteFile(contentsPath, []byte(generateContentsJSON()), 0644); err != nil {
		return fmt.Errorf("failed to write %s: %w", contentsPath, err)
	}
	return nil
}

// composeIcon draws the artwork on the plate of a canvas-sized icon.
func composeIcon(artwork image.Image, background color.NRGBA, contentScale float64, shadow bool) *image.RGBA {
	canvas := image.NewRGBA(image.Rect(0, 0, canvasSize, canvasSize))
	plateMask := plateCoverage(canvasSize, plateSize)

	if shadow {
		shadowMask := blurAlpha(shiftAlpha(plateMask, shadowOffsetY), shadowSigma)
		for i := range shadowMask.Pix {
			shadowMask.Pix[i] = uint8(math.Round(float64(shadowMask.Pix[i]) * shadowOpacity))
		}
		draw.DrawMask(canvas, canvas.Bounds(), image.NewUniform(color.Black), image.Point{}, shadowMask, image.Point{}, draw.Over)
	}

	draw.DrawMask(canvas, canvas.Bounds(), image.NewUniform(background), image.Point{}, plateMask, image.Point{}, draw.Over)

	// NOTE: Fit the artwork in a square of the content size at the center of the
	// plate, keeping its aspect ratio. The plate mask clips what extends past it.
	bounds := artwork.Bounds()
	box := float64(plateSize) * contentScale
	ratio := math.Min(box/float64(bounds.Dx()), box/float64(bounds.Dy()))
	width := int(math.Round(float64(bounds.Dx()) * ratio))
	height := int(math.Round(float64(bounds.Dy()) * ratio))
	minX := (canvasSize - width) / 2
	minY := (canvasSize - height) / 2

	layer := image.NewRGBA(canvas.Bounds())
	draw.CatmullRom.Scale(layer, image.Rect(minX, minY, minX+width, minY+height), artwork, bounds, draw.Src, nil)
	draw.DrawMask(canvas, canvas.Bounds(), layer, image.Point{}, plateMask, image.Point{}, draw.Over)

	return canvas
}

// plateCoverage returns the anti-aliased mask of a plate of plateSize pixels
// centered on a square canvas.
func plateCoverage(canvasSize, plateSize int) *image.Alpha {
	mask := image.NewAlpha(image.Rect(0, 0, canvasSize, canvasSize))
	center := float64(canvasSize) / 2
	halfSize := float64(plateSize) / 2

	const samples = plateSubsamples * plateSubsamples
	for y := 0; y < canvasSize; y++ {
		for x := 0; x < canvasSize; x++ {
			inside := 0
			for sy := 0; sy < plateSubsamples; sy++ {
				v := (float64(y) + (float64(sy)+0.5)/plateSubsamples - center) / halfSize
				for sx := 0; sx < plateSubsamples; sx++ {
					u := (float64(x) + (float64(sx)+0.5)/plateSubsamples - center) / halfSize
					if insidePlate(u, v) {
						inside++
					}
				}
			}
			mask.Pix[y*mask.Stride+x] = uint8((inside*255 + samples/2) / samples)
		}
	}
	return mask
}

// insidePlate reports whether the point (u, v), normalized so that the plate
// spans [-1, 1] on both axes, lies inside the plate.
func insidePlate(u, v float64) bool {
	return superellipseTerm(u)+superellipseTerm(v) <= 1
}

func superellipseTerm(t float64) float64 {
	t = math.Abs(t)
	result := 1.0
	for range plateExponent {
		result *= t
	}
	return result
}

// shiftAlpha returns a copy of the mask moved down by dy pixels.
func shiftAlpha(src *image.Alpha, dy int) *image.Alpha {
	dst := image.NewAlpha(src.Bounds())
	draw.Draw(dst, dst.Bounds().Add(image.Pt(0, dy)), src, src.Bounds().Min, draw.Src)
	return dst
}

// blurAlpha returns a copy of the mask blurred by a Gaussian with the given sigma.
func blurAlpha(src *image.Alpha, sigma float64) *image.Alpha {
	radius := int(math.Ceil(sigma * 3))
	kernel := make([]float64, 2*radius+1)
	sum := 0.0
	for i := range kernel {
		d := float64(i - radius)
		kernel[i] = math.Exp(-(d * d) / (2 * sigma * sigma))
		sum += kernel[i]
	}
	for i := range kernel {
		kernel[i] /= sum
	}

	bounds := src.Bounds()
	width, height := bounds.Dx(), bounds.Dy()
	sample := func(pix []float64, x, y int) float64 {
		if x < 0 || x >= width || y < 0 || y >= height {
			return 0
		}
		return pix[y*width+x]
	}

	pix := make([]float64, width*height)
	for y := 0; y < height; y++ {
		for x := 0; x < width; x++ {
			pix[y*width+x] = float64(src.Pix[y*src.Stride+x])
		}
	}

	// NOTE: The Gaussian is separable, so blur rows first and then columns.
	horizontal := make([]float64, width*height)
	for y := 0; y < height; y++ {
		for x := 0; x < width; x++ {
			acc := 0.0
			for i, k := range kernel {
				acc += k * sample(pix, x+i-radius, y)
			}
			horizontal[y*width+x] = acc
		}
	}

	dst := image.NewAlpha(bounds)
	for y := 0; y < height; y++ {
		for x := 0; x < width; x++ {
			acc := 0.0
			for i, k := range kernel {
				acc += k * sample(horizontal, x, y+i-radius)
			}
			dst.Pix[y*dst.Stride+x] = uint8(math.Min(math.Round(acc), 255))
		}
	}
	return dst
}

func parseHexColor(s string) (color.NRGBA, error) {
	hex, ok := strings.CutPrefix(s, "#")
	if !ok || (len(hex) != 6 && len(hex) != 8) {
		return color.NRGBA{}, fmt.Errorf("invalid color %q: use #RRGGBB or #RRGGBBAA", s)
	}
	value, err := strconv.ParseUint(hex, 16, 32)
	if err != nil {
		return color.NRGBA{}, fmt.Errorf("invalid color %q: %w", s, err)
	}
	if len(hex) == 6 {
		value = value<<8 | 0xff
	}
	return color.NRGBA{
		R: uint8(value >> 24),
		G: uint8(value >> 16),
		B: uint8(value >> 8),
		A: uint8(value),
	}, nil
}

func writePNG(path string, img image.Image) error {
	outFile, err := os.Create(path)
	if err != nil {
		return fmt.Errorf("failed to create output file: %w", err)
	}
	defer outFile.Close()

	encoder := png.Encoder{CompressionLevel: png.BestCompression}
	if err := encoder.Encode(outFile, img); err != nil {
		return fmt.Errorf("failed to encode %s: %w", path, err)
	}
	return nil
}

// generateContentsJSON returns Contents.json in the format that Xcode writes,
// so that opening the asset catalog in Xcode does not rewrite the file.
func generateContentsJSON() string {
	var b strings.Builder
	b.WriteString("{\n")
	b.WriteString("  \"images\" : [\n")
	for i, entry := range iconEntries {
		b.WriteString("    {\n")
		fmt.Fprintf(&b, "      \"filename\" : \"%s\",\n", entry.filename())
		b.WriteString("      \"idiom\" : \"mac\",\n")
		fmt.Fprintf(&b, "      \"scale\" : \"%dx\",\n", entry.Scale)
		fmt.Fprintf(&b, "      \"size\" : \"%dx%d\"\n", entry.Size, entry.Size)
		if i+1 < len(iconEntries) {
			b.WriteString("    },\n")
		} else {
			b.WriteString("    }\n")
		}
	}
	b.WriteString("  ],\n")
	b.WriteString("  \"info\" : {\n")
	b.WriteString("    \"author\" : \"xcode\",\n")
	b.WriteString("    \"version\" : 1\n")
	b.WriteString("  }\n")
	b.WriteString("}\n")
	return b.String()
}
