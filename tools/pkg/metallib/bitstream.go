// Copyright mogemimi. Distributed under the MIT license.

package metallib

// bitstream writes LLVM bitcode blocks using unabbreviated records and
// least-significant-bit-first fields. Every block uses two-bit record IDs.
// https://llvm.org/docs/BitCodeFormat.html
type bitstream struct {
	data []byte
	used uint // bits used in the last byte, modulo eight
}

func (w *bitstream) bits(value uint64, width uint) {
	for width > 0 {
		if w.used == 0 {
			w.data = append(w.data, 0)
		}
		n := min(width, 8-w.used)
		w.data[len(w.data)-1] |= byte(value&((1<<n)-1)) << w.used
		w.used = (w.used + n) % 8
		value >>= n
		width -= n
	}
}

func (w *bitstream) vbr(value uint64, width uint) {
	more := uint64(1) << (width - 1)
	for value >= more {
		w.bits(more|(value&(more-1)), width)
		value >>= width - 1
	}
	w.bits(value, width)
}

func (w *bitstream) alignWord() {
	w.used = 0
	w.data = append(w.data, make([]byte, -len(w.data)&3)...)
}

func (w *bitstream) block(id uint64, emit func()) {
	w.bits(1, 2) // ENTER_SUBBLOCK
	w.vbr(id, 8)
	w.vbr(2, 4) // width of record IDs inside the block
	w.alignWord()
	sizeOffset := len(w.data)
	w.data = le.AppendUint32(w.data, 0)

	emit()
	w.bits(0, 2) // END_BLOCK
	w.alignWord()
	le.PutUint32(w.data[sizeOffset:], uint32((len(w.data)-sizeOffset-4)/4))
}

func (w *bitstream) recordHeader(code uint64, size int) {
	w.bits(3, 2) // UNABBREV_RECORD
	w.vbr(code, 6)
	w.vbr(uint64(size), 6)
}

func (w *bitstream) record(code uint64, operands ...uint64) {
	w.recordHeader(code, len(operands))
	for _, operand := range operands {
		w.vbr(operand, 6)
	}
}

func (w *bitstream) stringRecord(code uint64, s string, prefix ...uint64) {
	w.recordHeader(code, len(prefix)+len(s))
	for _, operand := range prefix {
		w.vbr(operand, 6)
	}
	for i := range len(s) {
		w.vbr(uint64(s[i]), 6)
	}
}
