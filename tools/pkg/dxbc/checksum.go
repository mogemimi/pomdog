// Copyright mogemimi. Distributed under the MIT license.

package dxbc

import (
	"encoding/binary"
	"math/bits"
)

// checksumOffset is the size of the magic number and the checksum, which the
// checksum skips.
const checksumOffset = 20

// computeChecksum returns the checksum that the Direct3D runtime verifies
// before it creates a shader. The checksum is MD5 of the container after the
// checksum field, with a variant of the MD5 padding that stores the bit count
// in the first and last words of the final block.
func computeChecksum(container []byte) [4]uint32 {
	data := container[checksumOffset:]
	state := [4]uint32{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476}
	full := len(data) &^ 63
	for offset := 0; offset < full; offset += 64 {
		md5Block(&state, data[offset:offset+64])
	}
	bitCount := uint32(len(data)) * 8
	tail := data[full:]
	var block [64]byte
	if len(tail) < 56 {
		binary.LittleEndian.PutUint32(block[0:], bitCount)
		copy(block[4:], tail)
		block[4+len(tail)] = 0x80
	} else {
		copy(block[:], tail)
		block[len(tail)] = 0x80
		md5Block(&state, block[:])
		block = [64]byte{}
		binary.LittleEndian.PutUint32(block[0:], bitCount)
	}
	binary.LittleEndian.PutUint32(block[60:], bitCount>>2|1)
	md5Block(&state, block[:])
	return state
}

var md5Shifts = [64]int{
	7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
	5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
	4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
	6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
}

var md5Constants = [64]uint32{
	0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
	0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
	0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
	0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
	0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
	0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
	0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
	0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
}

func md5Block(state *[4]uint32, block []byte) {
	var m [16]uint32
	for i := range m {
		m[i] = binary.LittleEndian.Uint32(block[i*4:])
	}
	a, b, c, d := state[0], state[1], state[2], state[3]
	for i := range 64 {
		var f uint32
		var g int
		switch i / 16 {
		case 0:
			f, g = b&c|^b&d, i
		case 1:
			f, g = d&b|^d&c, (5*i+1)%16
		case 2:
			f, g = b^c^d, (3*i+5)%16
		default:
			f, g = c^(b|^d), (7*i)%16
		}
		a, d, c, b = d, c, b, b+bits.RotateLeft32(a+f+md5Constants[i]+m[g], md5Shifts[i])
	}
	state[0] += a
	state[1] += b
	state[2] += c
	state[3] += d
}
