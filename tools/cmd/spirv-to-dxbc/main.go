// Copyright mogemimi. Distributed under the MIT license.

package main

import (
	"flag"
	"fmt"
	"os"
	"path/filepath"

	"github.com/mogemimi/pomdog/tools/pkg/dxbc"
)

func main() {
	input := flag.String("i", "", "input SPIR-V file")
	output := flag.String("o", "", "output DXBC file")
	flag.Parse()
	if *input == "" || *output == "" || flag.NArg() != 0 {
		fmt.Fprintln(os.Stderr, "usage: spirv-to-dxbc -i <input.spv> -o <output.dxbc>")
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
	shader, err := dxbc.Compile(data)
	if err != nil {
		return fmt.Errorf("compile %s: %w", input, err)
	}
	file, err := os.CreateTemp(filepath.Dir(output), ".spirv-to-dxbc-*")
	if err != nil {
		return err
	}
	defer os.Remove(file.Name())
	_, writeErr := file.Write(shader)
	closeErr := file.Close()
	if writeErr != nil {
		return writeErr
	}
	if closeErr != nil {
		return closeErr
	}
	return os.Rename(file.Name(), output)
}
