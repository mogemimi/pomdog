// Copyright mogemimi. Distributed under the MIT license.

package main

import (
	"bufio"
	"bytes"
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"time"
)

// smallCorpusWarning is the start of the warning that zstd --train prints when
// it has less than 10 times the dictionary size of training data.
//
// NOTE: The asset build trains each dictionary on the files that use it, so the
// files to archive are also the training data. When they are small, as in the
// examples, the dictionary size in the archive settings (max_size) is too large
// compared to the training data, and zstd warns that the dictionary may be
// subpar. The warning does not mean that the training failed. zstd still writes
// a valid dictionary and exits with 0, and the files compressed with it
// decompress correctly. Only the compression ratio may be worse than it could
// be, and archive-inspect reports the same condition as small_training_data
// with a hint to lower max_size. So the warning only adds noise to every asset
// build that trains a dictionary, and dropping it is safe.
//
// zstd prints the warning at the level of errors, so -q keeps it, and -qq,
// which drops it, also drops the errors. The wrapper drops only this warning.
var smallCorpusWarning = []byte("WARNING: The maximum dictionary size ")

func main() {
	if len(os.Args) < 2 {
		fmt.Fprintln(os.Stderr, "usage: zstd-wrapper <zstd> [zstd options...] -o <output> [inputs...]")
		os.Exit(1)
	}

	exitCode, err := run(os.Args[1], os.Args[2:], os.Stderr)
	if err != nil {
		fmt.Fprintf(os.Stderr, "zstd-wrapper: %v\n", err)
	}
	os.Exit(exitCode)
}

// outputFile returns the file that follows the only `-o` option in args.
func outputFile(args []string) (string, error) {
	output := ""
	for i := 0; i < len(args); i++ {
		if args[i] != "-o" {
			continue
		}
		if i+1 >= len(args) {
			return "", errors.New("-o has no file")
		}
		if output != "" {
			return "", errors.New("-o is given more than once")
		}
		output = args[i+1]
		i++
	}
	if output == "" {
		return "", errors.New("-o is required")
	}
	return output, nil
}

// forwardStderr copies the lines of src to dst, except the lines that begin
// with smallCorpusWarning. It reads src to the end even after a write to dst
// fails, so zstd never blocks on a full pipe.
func forwardStderr(dst io.Writer, src io.Reader) error {
	r := bufio.NewReader(src)
	var writeErr error
	for {
		line, err := r.ReadBytes('\n')
		if len(line) > 0 && writeErr == nil && !bytes.HasPrefix(line, smallCorpusWarning) {
			_, writeErr = dst.Write(line)
		}
		if err == io.EOF {
			return writeErr
		}
		if err != nil {
			return err
		}
	}
}

// run runs zstdExe with args, forwards its stderr to stderr through
// forwardStderr, and gives the output file the current time as its
// modification time. It returns the exit code for the wrapper.
func run(zstdExe string, args []string, stderr io.Writer) (int, error) {
	output, err := outputFile(args)
	if err != nil {
		return 1, err
	}

	cmd := exec.Command(zstdExe, args...)
	cmd.Stdout = os.Stdout
	zstdStderr, err := cmd.StderrPipe()
	if err != nil {
		return 1, fmt.Errorf("cmd.StderrPipe() failed: %w", err)
	}
	if err := cmd.Start(); err != nil {
		return 1, err
	}

	// NOTE: Wait closes the pipe, so read all of stderr before waiting.
	forwardErr := forwardStderr(stderr, zstdStderr)
	if err := cmd.Wait(); err != nil {
		var exitErr *exec.ExitError
		if errors.As(err, &exitErr) {
			return exitErr.ExitCode(), nil
		}
		return 1, err
	}
	if forwardErr != nil {
		return 1, fmt.Errorf("forwarding the stderr of zstd failed: %w", forwardErr)
	}

	// NOTE: zstd gives its output file the modification time of the input file,
	// so the output would look older than its inputs to build tools such as
	// Ninja. Touch it, as if zstd had written it now.
	now := time.Now()
	if err := os.Chtimes(output, now, now); err != nil {
		return 1, fmt.Errorf("os.Chtimes() failed: %w", err)
	}
	return 0, nil
}
