// Copyright mogemimi. Distributed under the MIT license.

// Package metallib compiles a subset of SPIR-V to Metal libraries for macOS.
package metallib

import (
	"crypto/sha256"
	"encoding/binary"
	"fmt"
	"math"

	"github.com/mogemimi/pomdog/tools/pkg/spirv"
	"github.com/mogemimi/pomdog/tools/pkg/spvparse"
)

// Compile translates a single vertex or fragment entry point to a macOS 13
// Metal library. It accepts the little-endian SPIR-V subset used by Pomdog's
// shader recipes, including combined 2D samplers and explicitly laid out buffers.
// See tools/cmd/spirv-to-metallib/README.md for the supported subset.
func Compile(data []byte) ([]byte, error) {
	m, err := spirv.Parse(data)
	if err != nil {
		return nil, err
	}
	shader, err := lower(m)
	if err != nil {
		return nil, err
	}
	bitcode := encodeAIR(shader)
	if uint64(len(bitcode)) > math.MaxUint32 {
		return nil, fmt.Errorf("AIR bitcode exceeds the wrapper size field")
	}
	return encodeLibrary(shader, wrapBitcode(bitcode)), nil
}

var le = binary.LittleEndian

// Fields of the libraries that xcrun metallib writes for macOS 13.
const (
	// The header holds the target platform, the format version, the file
	// type, the operating system and its version, the file size, and the
	// offset and size of each of the four sections.
	libraryHeaderSize   = 88
	libraryPlatform     = 0x8001
	libraryVersionMajor = 2
	libraryVersionMinor = 7
	libraryExecutable   = 0
	libraryOSMacOS      = 0x81
	libraryOSMajor      = 13
	libraryOSMinor      = 0

	// Values of the TYPE tag of a function.
	functionVertex   = 0
	functionFragment = 1

	// xcrun metallib sets this bit in the index of each vertex attribute.
	vertexAttributeFlag = 0x8000

	// The LLVM bitcode wrapper header holds the magic number, the version,
	// the offset and size of the bitcode, and an unspecified CPU type.
	bitcodeWrapperMagic      = 0x0b17c0de
	bitcodeWrapperVersion    = 0
	bitcodeWrapperHeaderSize = 20
	bitcodeWrapperCPUType    = math.MaxUint32
)

// wrapBitcode wraps AIR bitcode in an LLVM bitcode wrapper, padded to 16 bytes.
func wrapBitcode(bitcode []byte) []byte {
	air := le.AppendUint32(nil, bitcodeWrapperMagic)
	air = le.AppendUint32(air, bitcodeWrapperVersion)
	air = le.AppendUint32(air, bitcodeWrapperHeaderSize)
	air = le.AppendUint32(air, uint32(len(bitcode)))
	air = le.AppendUint32(air, bitcodeWrapperCPUType)
	air = append(air, bitcode...)
	return append(air, make([]byte, -len(air)&15)...)
}

// encodeLibrary writes a library of one function: the header, the function
// list, the public and private metadata, and the wrapped AIR.
func encodeLibrary(shader *airShader, air []byte) []byte {
	hash := sha256.Sum256(air)
	kind := byte(functionVertex)
	if shader.stage == spvparse.ExecutionModelFragment {
		kind = functionFragment
	}

	tags := appendTag(nil, "NAME", append([]byte(shader.name), 0))
	tags = appendTag(tags, "TYPE", []byte{kind})
	tags = appendTag(tags, "HASH", hash[:])
	tags = appendTag(tags, "MDSZ", le.AppendUint64(nil, uint64(len(air))))
	tags = appendTag(tags, "OFFT", make([]byte, 24)) // first record of each section
	tags = appendTag(tags, "VERS", []byte{airMajor, 0, airMinor, 0, mslMajor, 0, mslMinor, 0})
	tags = append(tags, "ENDT"...)

	// The function list length covers the function records, excluding its
	// function count and its own terminator. Each record includes its length.
	functionSize := uint32(4 + len(tags))
	functions := le.AppendUint32(nil, 1)
	functions = le.AppendUint32(functions, functionSize)
	functions = append(functions, tags...)
	functions = append(functions, "ENDT"...)

	var publicTags []byte
	if shader.stage == spvparse.ExecutionModelVertex {
		attributes := le.AppendUint16(nil, 0)
		types := le.AppendUint16(nil, 0)
		var count uint16
		for _, arg := range shader.arguments {
			if arg.kind != kindVertexInput {
				continue
			}
			count++
			attributes = append(attributes, arg.name...)
			attributes = append(attributes, 0)
			attributes = le.AppendUint16(attributes, uint16(arg.location)|vertexAttributeFlag)
			types = append(types, arg.attributeType)
		}
		if count > 0 {
			le.PutUint16(attributes, count)
			le.PutUint16(types, count)
			publicTags = appendTag(publicTags, "VATT", attributes)
			publicTags = appendTag(publicTags, "VATY", types)
		}
	}
	public := tagGroup(publicTags)
	private := tagGroup(nil)

	size := libraryHeaderSize + len(functions) + len(public) + len(private) + len(air)
	data := make([]byte, 0, size)
	data = append(data, "MTLB"...)
	data = le.AppendUint16(data, libraryPlatform)
	data = le.AppendUint16(data, libraryVersionMajor)
	data = le.AppendUint16(data, libraryVersionMinor)
	data = append(data, libraryExecutable, libraryOSMacOS)
	data = le.AppendUint16(data, libraryOSMajor)
	data = le.AppendUint16(data, libraryOSMinor)
	data = le.AppendUint64(data, uint64(size))
	offset := uint64(libraryHeaderSize)
	data = appendSection(data, offset, uint64(functionSize))
	offset += uint64(len(functions))
	data = appendSection(data, offset, uint64(len(public)))
	offset += uint64(len(public))
	data = appendSection(data, offset, uint64(len(private)))
	offset += uint64(len(private))
	data = appendSection(data, offset, uint64(len(air)))
	data = append(data, functions...)
	data = append(data, public...)
	data = append(data, private...)
	return append(data, air...)
}

func appendSection(data []byte, offset, size uint64) []byte {
	data = le.AppendUint64(data, offset)
	return le.AppendUint64(data, size)
}

func appendTag(dst []byte, name string, data []byte) []byte {
	dst = append(dst, name...)
	dst = le.AppendUint16(dst, uint16(len(data)))
	return append(dst, data...)
}

// tagGroup returns a metadata section entry: its length, its tags, and the
// terminator.
func tagGroup(tags []byte) []byte {
	dst := le.AppendUint32(nil, uint32(len(tags)+4))
	dst = append(dst, tags...)
	return append(dst, "ENDT"...)
}
