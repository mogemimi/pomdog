// Copyright mogemimi. Distributed under the MIT license.

package main

import (
	"bytes"
	"fmt"
	"os"
	"os/exec"
	"strings"
)

func main() {
	if len(os.Args) < 2 {
		fmt.Fprintln(os.Stderr, "usage: fxc-wrapper <fxc.exe> [fxc options...]")
		os.Exit(1)
	}

	fxcExe := os.Args[1]
	fxcArgs := os.Args[2:]

	cmd := exec.Command(fxcExe, fxcArgs...)

	var stdout bytes.Buffer
	var stderr bytes.Buffer
	cmd.Stdout = &stdout
	cmd.Stderr = &stderr

	err := cmd.Run()

	// NOTE: Forward stderr, which contains errors and warnings, except for
	// warning X3557. slangc turns a function with an early return into a loop
	// that runs once, `do { ... } while (false)` in the HLSL from spirv-cross.
	// fxc reports the loop with X3557 and unrolls it, which compiles correctly.
	if stderr.Len() > 0 {
		var lines []string
		for _, line := range strings.Split(stderr.String(), "\n") {
			if strings.Contains(line, "warning X3557:") {
				continue
			}
			lines = append(lines, line)
		}
		if text := strings.Join(lines, "\n"); strings.TrimSpace(text) != "" {
			os.Stderr.WriteString(text)
		}
	}

	// NOTE: Filter stdout: strip "compilation object save succeeded; see ..." lines.
	if stdout.Len() > 0 {
		for _, line := range strings.Split(stdout.String(), "\n") {
			trimmed := strings.TrimSpace(line)
			if trimmed == "" {
				continue
			}
			if strings.HasPrefix(trimmed, "compilation object save succeeded") {
				continue
			}
			fmt.Fprintln(os.Stdout, line)
		}
	}

	if err != nil {
		if exitErr, ok := err.(*exec.ExitError); ok {
			os.Exit(exitErr.ExitCode())
		}
		fmt.Fprintf(os.Stderr, "fxc-wrapper: %v\n", err)
		os.Exit(1)
	}
}
