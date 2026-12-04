// Copyright mogemimi. Distributed under the MIT license.

package main

import (
	"encoding/json"
	"image"
	"image/color"
	"image/png"
	"os"
	"path/filepath"
	"testing"
)

func TestParseHexColor(t *testing.T) {
	tests := []struct {
		input string
		want  color.NRGBA
	}{
		{"#202F3C", color.NRGBA{R: 0x20, G: 0x2f, B: 0x3c, A: 0xff}},
		{"#ffffff80", color.NRGBA{R: 0xff, G: 0xff, B: 0xff, A: 0x80}},
	}
	for _, tt := range tests {
		got, err := parseHexColor(tt.input)
		if err != nil {
			t.Errorf("parseHexColor(%q) returned error: %v", tt.input, err)
			continue
		}
		if got != tt.want {
			t.Errorf("parseHexColor(%q) = %v, want %v", tt.input, got, tt.want)
		}
	}

	for _, input := range []string{"", "202F3C", "#202F3", "#202F3CZZ", "#GGGGGG"} {
		if _, err := parseHexColor(input); err == nil {
			t.Errorf("parseHexColor(%q) returned no error", input)
		}
	}
}

func TestPlateCoverage(t *testing.T) {
	mask := plateCoverage(canvasSize, plateSize)
	alphaAt := func(x, y int) uint8 {
		return mask.AlphaAt(x, y).A
	}

	if a := alphaAt(canvasSize/2, canvasSize/2); a != 255 {
		t.Errorf("center alpha = %d, want 255", a)
	}
	// NOTE: The margins outside the plate stay transparent.
	if a := alphaAt(50, canvasSize/2); a != 0 {
		t.Errorf("margin alpha = %d, want 0", a)
	}
	// NOTE: The plate edge at the middle of each side is on the grid.
	if a := alphaAt(101, canvasSize/2); a != 255 {
		t.Errorf("left edge alpha = %d, want 255", a)
	}
	// NOTE: The rounded corners cut off the corners of the 824 px square.
	if a := alphaAt(105, 105); a != 0 {
		t.Errorf("corner alpha = %d, want 0", a)
	}
	// NOTE: The diagonal point is near (512 - 357.7) for a 185.4 px corner radius.
	if a := alphaAt(150, 150); a != 0 {
		t.Errorf("alpha outside the diagonal point = %d, want 0", a)
	}
	if a := alphaAt(160, 160); a != 255 {
		t.Errorf("alpha inside the diagonal point = %d, want 255", a)
	}
}

func TestRun(t *testing.T) {
	dir := t.TempDir()

	inPath := filepath.Join(dir, "input.png")
	input := image.NewRGBA(image.Rect(0, 0, 64, 32))
	for i := range input.Pix {
		input.Pix[i] = 0xff
	}
	writeTestPNG(t, inPath, input)

	outDir := filepath.Join(dir, "AppIcon.appiconset")
	options := Options{
		InFile:       inPath,
		OutDir:       outDir,
		Background:   "#202F3C",
		ContentScale: 0.9,
		Shadow:       true,
	}
	if err := run(&options); err != nil {
		t.Fatalf("run() returned error: %v", err)
	}

	for _, entry := range iconEntries {
		img := readTestPNG(t, filepath.Join(outDir, entry.filename()))
		if got := img.Bounds().Dx(); got != entry.pixelSize() {
			t.Errorf("%s width = %d, want %d", entry.filename(), got, entry.pixelSize())
		}
		if got := img.Bounds().Dy(); got != entry.pixelSize() {
			t.Errorf("%s height = %d, want %d", entry.filename(), got, entry.pixelSize())
		}
	}

	data, err := os.ReadFile(filepath.Join(outDir, "Contents.json"))
	if err != nil {
		t.Fatalf("failed to read Contents.json: %v", err)
	}
	var contents struct {
		Images []struct {
			Filename string `json:"filename"`
			Idiom    string `json:"idiom"`
			Scale    string `json:"scale"`
			Size     string `json:"size"`
		} `json:"images"`
	}
	if err := json.Unmarshal(data, &contents); err != nil {
		t.Fatalf("failed to parse Contents.json: %v", err)
	}
	if len(contents.Images) != len(iconEntries) {
		t.Fatalf("Contents.json has %d images, want %d", len(contents.Images), len(iconEntries))
	}
	for i, entry := range contents.Images {
		if entry.Filename != iconEntries[i].filename() || entry.Idiom != "mac" {
			t.Errorf("unexpected image %d in Contents.json: %+v", i, entry)
		}
	}
}

func TestRunRequiresBackground(t *testing.T) {
	options := Options{
		InFile:       "input.png",
		OutDir:       t.TempDir(),
		ContentScale: 1,
	}
	if err := run(&options); err == nil {
		t.Errorf("run() without -background returned no error")
	}
}

func writeTestPNG(t *testing.T, path string, img image.Image) {
	t.Helper()
	f, err := os.Create(path)
	if err != nil {
		t.Fatalf("failed to create %s: %v", path, err)
	}
	defer f.Close()
	if err := png.Encode(f, img); err != nil {
		t.Fatalf("failed to encode %s: %v", path, err)
	}
}

func readTestPNG(t *testing.T, path string) image.Image {
	t.Helper()
	f, err := os.Open(path)
	if err != nil {
		t.Fatalf("failed to open %s: %v", path, err)
	}
	defer f.Close()
	img, err := png.Decode(f)
	if err != nil {
		t.Fatalf("failed to decode %s: %v", path, err)
	}
	return img
}
