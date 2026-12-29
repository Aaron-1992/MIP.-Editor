# MIP Editor

MIP Editor is a small native Windows tile-level editor written in C++ with the
Win32 API and GDI. It has no third-party runtime libraries or bundled artwork.
The release contains the Windows executable only; **you supply your own
tileset**.

## Run

Download `MIPEditor.exe` from the latest GitHub Release and run it on 64-bit
Windows 10 or 11. The executable is a native PE32+ Windows GUI application.

Choose **File > Load Tileset...** and select a BMP or PNG image. Tiles are
16x16 pixels, read left-to-right and then top-to-bottom. Tile indices are
zero-based. Loading a tileset opens a separate **Tiles** window with 48x48
previews. Its grid preserves the PNG's original row and column order; use the
window's horizontal and vertical scrollbars to reach every tile. **View >
Tiles Window** reopens it after closing.

There is deliberately no built-in tileset in this repository or release.
PNG alpha transparency is preserved when tiles are drawn: transparent pixels
reveal the background and lower layers instead of becoming black. The same
alpha-aware path is used by the palette and BMP export. BMP export writes a
32-bit image and preserves transparent pixels instead of forcing them opaque.

A new level starts at **160x120 tiles**. The New Level dialog also offers
80x60, 160x120, and 320x240 presets, and accepts typed dimensions up to
4096x4096. The editor opens with a larger default window; use the window
maximize button or fullscreen for more canvas space.

## Editor rules

- Every cell starts with **tile 0 of the loaded tileset** as its background
  fill. Tile 0 is always drawn, even when the Background layer is hidden or
  its cell is empty.
- There are three independently editable layers: **Background**, **Main**, and
  **Foreground**. They render in that order: background, main, foreground.
- All layers use the same canvas coordinates and scroll together. There is no
  parallax.
- A value of `-1` in a TXT file means an empty layer cell. Other values are
  zero-based tileset indices.

## Levels and reusable parts

**File > Save Level** writes the complete level as a plain-text `.txt` file.
The format starts with `MIPL1`, followed by `COLS`, `ROWS`, `TILESET`, and
`TILESIZE`, then three grids labelled `BG`, `MAIN`, and `FG`.

To make a reusable piece:

1. Choose the **Select** tool and drag a rectangle on the canvas.
2. Choose **Edit > Save Part as TXT...**.
3. Later choose **Edit > Load Part from TXT...**, then click the canvas to
   stamp it. **Edit > Copy Part** copies the current selection into the same
   in-memory stamp buffer without writing a file.

A part file starts with `MIPP1`, followed by `W`, `H`, and the same three
layer grids. Stamping replaces the covered cells on all three layers; cells
outside the current level are clipped.

## Controls and extras

- Pencil, eraser, flood fill, tile picker, rectangular selection, and part
  stamping tools.
- Middle-drag on the canvas to move the camera. The hand cursor and mouse
  capture keep dragging smooth, even when the pointer leaves the window.
- Normal zoom runs from 1x to 8x with the View menu, `+`/`-`, `0` to reset,
  or Ctrl+mouse wheel. **View > Zoom to Fit** (Ctrl+0) fits the entire level,
  including fractional overviews for maps larger than the canvas. Fit view
  still supports editing; zoom in to return to integer zoom and camera
  panning. Home scrolls to the top-left. The mouse wheel scrolls the canvas
  without Ctrl.
- The separate tiles window uses large 48x48 previews (3x the source tiles),
  with crisp nearest-neighbor scaling and a white selection outline.
- The right-hand layer panel pairs each layer with its visibility switch.
  The active layer is white and says **ACTIVE**; other layers say **SELECT**.
  Visibility switches show a checkbox and **ON** or **OFF** explicitly.
- Grid toggle (`Ctrl+G`), undo (`Ctrl+Z`), select all (`Ctrl+A`), and clear
  selection (`Esc` or Delete).
- Fullscreen (`F11`), BMP export (`Ctrl+E`), and a status bar showing the
  current tool, layer, tile, zoom, and cell.
- Keyboard tools: `B` pencil, `E` eraser, `F` fill, `I` picker, `S` select,
  `P` paste/stamp. Number keys `1`, `2`, and `3` select Background, Main, and
  Foreground. Undo history is bounded by memory use so very large levels can
  still be edited without allowing the history to grow without limit.

The interface uses a plain black, gray, and white workspace. Active tools and
layers have high-contrast states rather than subtle color tints. Owner-drawn
controls, hard-edged borders, non-antialiased fonts, and buffered painting keep
the interface clear without flicker. No built-in artwork is required; your
tileset supplies the pixels.

## Build from source

On a machine with MinGW-w64 installed:

```sh
./build.sh
```

Or use Zig as the cross-compiler:

```sh
ZIG=/path/to/zig ./build.sh
```

The result is written to `dist/MIPEditor.exe`. Intermediate files go in
`build/`; both directories are ignored by Git. The build uses only the Windows
SDK/system libraries (`gdiplus`, `uxtheme`, `comdlg32`, and GDI/User32).

A GitHub Actions workflow is included at
`.github/workflows/build.yml` for rebuilding the executable on Windows.
