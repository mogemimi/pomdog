// Copyright mogemimi. Distributed under the MIT license.

package main

import (
	"flag"
	"fmt"
	"os"
	"path/filepath"

	"github.com/mogemimi/pomdog/tools/pkg/metallib"
)

func main() {
	input := flag.String("i", "", "input SPIR-V file")
	output := flag.String("o", "", "output macOS Metal library")
	flag.Parse()
	if *input == "" || *output == "" || flag.NArg() != 0 {
		fmt.Fprintln(os.Stderr, "usage: spirv-to-metallib -i <input.spv> -o <output.metallib>")
		os.Exit(2)
	}
	if err := convert(*input, *output); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}

func convert(input, output string) error {
	data, err := os.ReadFile(input)
	if err != nil {
		return err
	}
	library, err := metallib.Compile(data)
	if err != nil {
		return fmt.Errorf("compile %s: %w", input, err)
	}
	file, err := os.CreateTemp(filepath.Dir(output), ".spirv-to-metallib-*")
	if err != nil {
		return err
	}
	defer os.Remove(file.Name())
	_, writeErr := file.Write(library)
	closeErr := file.Close()
	if writeErr != nil {
		return writeErr
	}
	if closeErr != nil {
		return closeErr
	}
	return os.Rename(file.Name(), output)
}
