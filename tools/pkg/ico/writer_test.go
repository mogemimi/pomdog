// Copyright mogemimi. Distributed under the MIT license.

package ico

import (
	"bytes"
	"encoding/binary"
	"image"
	"slices"
	"testing"
)

func TestEncodeMultiWritesSizes(t *testing.T) {
	var buf bytes.Buffer
	if err := EncodeMulti(&buf, image.NewRGBA(image.Rect(0, 0, 1, 1)), []int{16, 255, 256, 300}); err != nil {
		t.Fatalf("EncodeMulti() failed: %v", err)
	}

	var header IconDirectoryHeader
	if err := binary.Read(&buf, binary.LittleEndian, &header); err != nil {
		t.Fatalf("binary.Read() failed: %v", err)
	}
	if header.ImageCount != 4 {
		t.Fatalf("ImageCount = %d, want 4", header.ImageCount)
	}

	// NOTE: 256 is written as 0, and 300 is capped to 256.
	var widths, heights []uint8
	for range header.ImageCount {
		var entry IconDirectoryEntry
		if err := binary.Read(&buf, binary.LittleEndian, &entry); err != nil {
			t.Fatalf("binary.Read() failed: %v", err)
		}
		widths = append(widths, entry.ImageWidth)
		heights = append(heights, entry.ImageHeight)
	}
	want := []uint8{16, 255, 0, 0}
	if !slices.Equal(widths, want) || !slices.Equal(heights, want) {
		t.Errorf("widths = %v, heights = %v, want %v", widths, heights, want)
	}
}

func TestEncodeMultiFailsOnNonPositiveSize(t *testing.T) {
	for _, size := range []int{0, -16} {
		var buf bytes.Buffer
		if err := EncodeMulti(&buf, image.NewRGBA(image.Rect(0, 0, 1, 1)), []int{size}); err == nil {
			t.Errorf("EncodeMulti() with size %d succeeded, want an error", size)
		}
	}
}
