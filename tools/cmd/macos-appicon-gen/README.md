# macos-appicon-gen

A tool for generating a macOS app icon set (`AppIcon.appiconset`) from a PNG image. It draws the image on a rounded square plate laid out on the macOS app icon grid, and writes the ten icon sizes with `Contents.json` for an Xcode asset catalog.

## Background

A macOS app icon is not a plain logo. On the icon grid, a 1024×1024 canvas holds an 824×824 rounded square with 100 px margins, and the margins hold a drop shadow. Icons with other shapes look larger or smaller than other apps in the Dock, and since macOS 26 the system shrinks them into a gray rounded square.

This tool turns logo artwork, such as the circular `assets/icons/pomdog_icon_logo.png`, into an icon on that grid:

1. Draw the drop shadow and the plate, filled with the color given by `-background`.
2. Scale the artwork to `-content-scale` times the plate size, center it, and clip it to the plate.
3. Downscale the 1024×1024 result to the ten sizes of a macOS `AppIcon.appiconset`.

For a logo with a solid circular background, pass the circle color as `-background` so that the circle edge blends into the plate.

The plate is a superellipse with exponent 5, which approximates the continuous-corner rounded square of macOS icons. If you have finished icon artwork from a designer, add it to the asset catalog in Xcode instead.

## Prerequisites

- **Go**: Required to build and run this tool

## Usage

```sh
macos-appicon-gen -in <input.png> -o <AppIcon.appiconset> -background <color> [options]
```

### Options

| Option | Default | Description |
|--------|---------|-------------|
| `-in <path>` | *(required)* | Input PNG file |
| `-o <path>` | *(required)* | Output directory (`*.appiconset`); created if missing. Existing files with the same names are overwritten |
| `-background <color>` | *(required)* | Plate color in `#RRGGBB` or `#RRGGBBAA` |
| `-content-scale <n>` | `1.0` | Artwork size relative to the plate. Values below 1 add space around the artwork |
| `-shadow` | `true` | Draw the drop shadow below the plate. Use `-shadow=false` to omit it |

### Output

```
AppIcon.appiconset/
├── Contents.json
├── icon_16x16.png        (16×16)
├── icon_16x16@2x.png     (32×32)
├── icon_32x32.png        (32×32)
├── icon_32x32@2x.png     (64×64)
├── icon_128x128.png      (128×128)
├── icon_128x128@2x.png   (256×256)
├── icon_256x256.png      (256×256)
├── icon_256x256@2x.png   (512×512)
├── icon_512x512.png      (512×512)
└── icon_512x512@2x.png   (1024×1024)
```

Xcode compiles the icon set into `Assets.car` and `AppIcon.icns` when the target sets `ASSETCATALOG_COMPILER_APPICON_NAME` to `AppIcon`.

### Examples

```sh
go run ./ \
    -in ../../../assets/icons/pomdog_icon_logo.png \
    -o ../../../examples/quickstart/platform/cocoa/Assets.xcassets/AppIcon.appiconset \
    -background "#202F3C" \
    -content-scale 0.9
```

`tools/script/generate_app_icons.sh` runs this tool for the example applications.
