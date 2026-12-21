#!/usr/bin/env python3
"""Checks presentation (the pass that puts the picture in the window) on every
renderer that can present off screen here: where the picture lands for each
aspect ratio and scaling option.

Also checks the colours of the presented window and of a screenshot against
those the program draws.

The program must display a full 640x448 picture with no black at its edges
(gs_scenes does), so the picture's bounds are those of its non-black pixels.

Exits 77 (a skipped test) when no renderer can run here.

Usage: CheckPresentation.py <playbench> <program.elf> [flip]
"""
import os
import struct
import subprocess
import sys
import tempfile

SKIPPED = 77
RENDERERS = ("vulkan", "opengl")

# (name, window, settings, expected bounds: left, top, right, bottom)
CASES = [
	# A TV's 4:3, pillarboxed in a wider window
	("tv aspect", (1000, 600), [], (100, 0, 900, 600)),
	# The drawn pixels' 640:448, letterboxed
	("square pixels", (1000, 600), ["renderer.presentation.aspect=1"], (71, 0, 928, 600)),
	# 16:9, letterboxed in a 4:3 window
	("widescreen", (800, 600), ["renderer.widescreen=true"], (0, 75, 800, 525)),
	# Twice the height (896) doesn't fit 1000 lines wide at 4:3: once, 448 lines
	("integer scaling", (1000, 1000), ["renderer.presentation.integerscaling=true"], (201, 276, 798, 724)),
	# Three times the height of square pixels: 1344 lines, 1920 wide
	("integer scaling, square pixels", (2000, 1400),
	 ["renderer.presentation.integerscaling=true", "renderer.presentation.aspect=1"], (40, 28, 1960, 1372)),
]


# gs_scenes clears its picture to this, and draws nothing in this corner. Red and
# blue differ, so swapping them shows.
CORNER = (2, 2)
CORNER_COLOUR = (20, 20, 40)


def check_colour(renderer, name, colour):
	# Scaling and blending round
	if all(abs(found - expected) <= 2 for found, expected in zip(colour, CORNER_COLOUR)):
		return True
	print("%s, %s: the corner is %s, not %s" % (renderer, name, colour, CORNER_COLOUR))
	return False


def read_bmp(path):
	"""Returns (width, height, rows of (r, g, b) tuples), top row first."""
	with open(path, "rb") as f:
		data = f.read()
	if data[0:2] != b"BM":
		sys.exit("%s isn't a BMP file" % path)
	pixelOffset = struct.unpack_from("<I", data, 10)[0]
	width, height = struct.unpack_from("<ii", data, 18)
	bitCount = struct.unpack_from("<H", data, 28)[0]
	if bitCount not in (24, 32):
		sys.exit("%s: unexpected %d bits a pixel" % (path, bitCount))
	bytesPerPixel = bitCount // 8
	stride = (width * bytesPerPixel + 3) & ~3
	topDown = height < 0
	height = abs(height)
	rows = []
	for y in range(height):
		start = pixelOffset + (y if topDown else height - 1 - y) * stride
		row = data[start:start + width * bytesPerPixel]
		rows.append([(row[i + 2], row[i + 1], row[i]) for i in range(0, len(row), bytesPerPixel)])
	return width, height, rows


def bounds(rows):
	"""The bounds of the non-black pixels, right and bottom exclusive."""
	ys = [y for y, row in enumerate(rows) if any(any(pixel) for pixel in row)]
	if not ys:
		return None
	xs = [x for row in rows for x, pixel in enumerate(row) if any(pixel)]
	return (min(xs), ys[0], max(xs) + 1, ys[-1] + 1)


def present(playbench, program, flip, renderer, window, settings, path, screenshot):
	"""The presented window, or None when the renderer can't run here."""
	command = [playbench, "--warmup", "0", "--frames", str(flip + 2), "--gs", renderer,
	           "--gs-ram-hash", str(flip), "--present", "%dx%d" % window, "--present-capture", path,
	           "--screenshot", screenshot]
	for setting in settings:
		command += ["--setting", setting]
	command.append(program)
	result = subprocess.run(command, capture_output=True, text=True)
	if result.returncode == SKIPPED:
		return None
	if result.returncode != 0:
		sys.exit("playbench failed (%d):\n%s%s" % (result.returncode, result.stdout, result.stderr))
	return read_bmp(path)


def main():
	if len(sys.argv) < 3:
		sys.exit(__doc__)
	playbench, program = sys.argv[1], sys.argv[2]
	flip = int(sys.argv[3]) if len(sys.argv) > 3 else 6
	success = True
	ran = []
	with tempfile.TemporaryDirectory() as tmp:
		for renderer in RENDERERS:
			for name, window, settings, expected in CASES:
				path = os.path.join(tmp, "%s.bmp" % renderer)
				screenshot = os.path.join(tmp, "%s-screenshot.bmp" % renderer)
				image = present(playbench, program, flip, renderer, window, settings, path, screenshot)
				if image is None:
					print("%s: can't run here, skipped" % renderer)
					break
				width, height, rows = image
				found = bounds(rows)
				if (width, height) != window:
					print("%s, %s: the window is %dx%d, not %dx%d" % (renderer, name, width, height, window[0], window[1]))
					success = False
				elif found != expected:
					print("%s, %s: the picture is at %s, not %s" % (renderer, name, found, expected))
					success = False
				elif not check_colour(renderer, name, rows[expected[1] + CORNER[1]][expected[0] + CORNER[0]]):
					success = False
				if not check_colour(renderer, name + " screenshot", read_bmp(screenshot)[2][CORNER[1]][CORNER[0]]):
					success = False
			else:
				ran.append(renderer)
	if not ran:
		return SKIPPED
	print("Presentation is right on %s." % ", ".join(ran) if success else "Presentation is wrong.")
	return 0 if success else 1


if __name__ == "__main__":
	sys.exit(main())
