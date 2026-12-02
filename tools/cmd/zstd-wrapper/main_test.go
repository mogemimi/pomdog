// Copyright mogemimi. Distributed under the MIT license.

package main

import (
	"bytes"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

// NOTE: When this variable is set, the test binary stands for zstd, so the
// tests need no zstd executable.
const fakeZstdEnv = "ZSTD_WRAPPER_FAKE_ZSTD"

// oldTime is the modification time that the fake zstd gives its output.
var oldTime = time.Date(2000, 1, 1, 0, 0, 0, 0, time.UTC)

func TestMain(m *testing.M) {
	if mode := os.Getenv(fakeZstdEnv); mode != "" {
		os.Exit(fakeZstd(mode, os.Args[1:]))
	}
	os.Exit(m.Run())
}

// smallCorpusWarningLine is the warning that zstd --train prints when the
// training data is small.
const smallCorpusWarningLine = "WARNING: The maximum dictionary size 4096 is too large compared to the source size 26179! size(source)/size(dictionary) = 6.391357, but it should be >= 10! This may lead to a subpar dictionary! We recommend training on sources at least 10x, and preferably 100x the size of the dictionary! \n"

// fakeZstd writes its arguments to the file after -o and gives the file an old
// modification time, as zstd copies the time of its input. With the "fail"
// mode, it fails without writing the file. With the "warn" mode, it also prints
// the warning about small training data and another line to stderr.
func fakeZstd(mode string, args []string) int {
	output, err := outputFile(args)
	if err != nil {
		return 2
	}
	if mode == "fail" {
		fmt.Fprintln(os.Stderr, "fake zstd failed")
		return 7
	}
	if mode == "warn" {
		fmt.Fprint(os.Stderr, smallCorpusWarningLine)
		fmt.Fprintln(os.Stderr, "fake zstd warning")
	}
	if err := os.WriteFile(output, []byte(strings.Join(args, " ")), 0o644); err != nil {
		return 3
	}
	if err := os.Chtimes(output, oldTime, oldTime); err != nil {
		return 4
	}
	return 0
}

func TestRunTouchesOutput(t *testing.T) {
	t.Setenv(fakeZstdEnv, "write")
	output := filepath.Join(t.TempDir(), "a.json.zst")
	args := []string{"-q", "-f", "-19", "a.json", "-o", output}

	start := time.Now().Add(-time.Second)
	exitCode, err := run(os.Args[0], args, os.Stderr)
	if err != nil || exitCode != 0 {
		t.Fatalf("run() = %d, %v, want 0, nil", exitCode, err)
	}

	buf, err := os.ReadFile(output)
	if err != nil {
		t.Fatalf("os.ReadFile() failed: %v", err)
	}
	if got, want := string(buf), strings.Join(args, " "); got != want {
		t.Errorf("zstd got arguments %q, want %q", got, want)
	}

	stat, err := os.Stat(output)
	if err != nil {
		t.Fatalf("os.Stat() failed: %v", err)
	}
	if stat.ModTime().Before(start) {
		t.Errorf("output modification time is %v, want the time when zstd ran", stat.ModTime())
	}
}

func TestRunDropsSmallCorpusWarning(t *testing.T) {
	t.Setenv(fakeZstdEnv, "warn")
	output := filepath.Join(t.TempDir(), "1.dict")

	var stderr bytes.Buffer
	exitCode, err := run(os.Args[0], []string{"--train", "-q", "-o", output, "--filelist=files"}, &stderr)
	if err != nil || exitCode != 0 {
		t.Fatalf("run() = %d, %v, want 0, nil", exitCode, err)
	}
	if got, want := stderr.String(), "fake zstd warning\n"; got != want {
		t.Errorf("stderr is %q, want %q", got, want)
	}
}

func TestRunFailure(t *testing.T) {
	t.Setenv(fakeZstdEnv, "fail")
	output := filepath.Join(t.TempDir(), "a.json.zst")

	var stderr bytes.Buffer
	exitCode, err := run(os.Args[0], []string{"-q", "a.json", "-o", output}, &stderr)
	if err != nil {
		t.Fatalf("run() failed: %v", err)
	}
	if exitCode != 7 {
		t.Errorf("exit code %d, want the exit code 7 of zstd", exitCode)
	}
	if got, want := stderr.String(), "fake zstd failed\n"; got != want {
		t.Errorf("stderr is %q, want %q", got, want)
	}
	if _, err := os.Stat(output); !os.IsNotExist(err) {
		t.Errorf("os.Stat() = %v, want no output file", err)
	}
}

func TestOutputFile(t *testing.T) {
	for _, tc := range []struct {
		args []string
		want string
		err  string
	}{
		{[]string{"-q", "a.json", "-o", "a.json.zst"}, "a.json.zst", ""},
		{[]string{"--train", "-o", "text.dict", "--filelist=files"}, "text.dict", ""},
		{[]string{"-q", "a.json"}, "", "-o is required"},
		{[]string{"-q", "a.json", "-o"}, "", "-o has no file"},
		{[]string{"-o", "a.zst", "-o", "b.zst"}, "", "-o is given more than once"},
	} {
		got, err := outputFile(tc.args)
		if tc.err != "" {
			if err == nil || !strings.Contains(err.Error(), tc.err) {
				t.Errorf("outputFile(%q) = %q, %v, want an error with %q", tc.args, got, err, tc.err)
			}
			continue
		}
		if err != nil || got != tc.want {
			t.Errorf("outputFile(%q) = %q, %v, want %q", tc.args, got, err, tc.want)
		}
	}
}

func TestForwardStderr(t *testing.T) {
	for _, tc := range []struct {
		in   string
		want string
	}{
		{"", ""},
		{"zstd: error\n", "zstd: error\n"},
		{smallCorpusWarningLine, ""},
		{"a\n" + smallCorpusWarningLine + "b\n", "a\nb\n"},
		{"a\r\n" + strings.ReplaceAll(smallCorpusWarningLine, "\n", "\r\n") + "b\r\n", "a\r\nb\r\n"},
		{"a\nno newline at the end", "a\nno newline at the end"},
		{"zstd: WARNING: The maximum dictionary size\n", "zstd: WARNING: The maximum dictionary size\n"},
	} {
		var dst bytes.Buffer
		if err := forwardStderr(&dst, strings.NewReader(tc.in)); err != nil {
			t.Errorf("forwardStderr(%q) failed: %v", tc.in, err)
			continue
		}
		if got := dst.String(); got != tc.want {
			t.Errorf("forwardStderr(%q) wrote %q, want %q", tc.in, got, tc.want)
		}
	}
}

// failingWriter fails every write.
type failingWriter struct{}

func (failingWriter) Write([]byte) (int, error) {
	return 0, errors.New("write failed")
}

func TestForwardStderrReadsAllAfterWriteError(t *testing.T) {
	src := strings.NewReader(strings.Repeat("zstd: error\n", 100000))
	if err := forwardStderr(failingWriter{}, src); err == nil {
		t.Errorf("forwardStderr() succeeded, want the write error")
	}
	if src.Len() != 0 {
		t.Errorf("forwardStderr() left %d bytes unread, want none", src.Len())
	}
}
