#!/usr/bin/env python3
"""Checks the Vulkan renderer's upscaling (setting renderer.opengl.resfactor).

Upscaling draws the buffers that get displayed again at a multiple of the
resolution, for presentation only: GS memory is still drawn at the console's
resolution. This runs a program off screen at 1x and 3x, with each draw path,
and checks that:

- GS memory is the same at both scales, byte for byte: upscaling mustn't
  change what games read back or texture from;
- the 3x image, sampled at the centre of each 3x3 block of pixels, shows what
  the 1x image shows. With an odd scale the centre of a block falls on the
  centre of the 1x pixel, where both scales sample triangles and sprites.

Lines stay one pixel wide when upscaled, so they're thinner and the centre
of a block can miss them: the area of gs_scenes.elf that draws lines isn't
compared. Colours interpolated along a triangle can round differently, so a
channel may be off by a little.

Exits 77 (a skipped test) when there is no Vulkan device.

Usage: CompareUpscaled.py <playbench> <gs_scenes.elf> [flip]
"""
import os
import struct
import subprocess
import sys
import tempfile

SKIPPED = 77
SCALE = 3
MAX_CHANNEL_DIFFERENCE = 16
#Where gs_scenes.elf draws lines, in 1x pixels: x0, y0, x1, y1 (exclusive)
LINES_AREA = (490, 55, 640, 106)


def run(playbench, program, flip, tmp, name, scale, basic):
	ramPath = os.path.join(tmp, name + ".bin")
	shotPath = os.path.join(tmp, name + ".bmp")
	command = [playbench, "--warmup", "0", "--frames", str(flip + 2), "--gs", "vulkan",
	           "--setting", "renderer.opengl.resfactor=%d" % scale,
	           "--gs-ram-hash", str(flip), "--gs-ram-dump", ramPath, "--screenshot", shotPath, program]
	if basic:
		command[1:1] = ["--setting", "renderer.vulkan.basicfeatures=true"]
	result = subprocess.run(command, capture_output=True, text=True)
	if result.returncode == SKIPPED:
		print(result.stdout.strip())
		sys.exit(SKIPPED)
	if result.returncode != 0:
		sys.exit("playbench failed (%d):\n%s%s" % (result.returncode, result.stdout, result.stderr))
	with open(ramPath, "rb") as f:
		ram = f.read()
	return ram, read_bmp(shotPath)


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


def compare(label, native, scaled):
	nativeWidth, nativeHeight, nativeRows = native
	scaledWidth, scaledHeight, scaledRows = scaled
	if (scaledWidth, scaledHeight) != (nativeWidth * SCALE, nativeHeight * SCALE):
		print("%s: the %dx image is %dx%d, for a %dx%d image at 1x" %
		      (label, SCALE, scaledWidth, scaledHeight, nativeWidth, nativeHeight))
		return False
	x0, y0, x1, y1 = LINES_AREA
	differences = []
	for y in range(nativeHeight):
		for x in range(nativeWidth):
			if x0 <= x < x1 and y0 <= y < y1:
				continue
			a = nativeRows[y][x]
			b = scaledRows[y * SCALE + SCALE // 2][x * SCALE + SCALE // 2]
			difference = max(abs(i - j) for i, j in zip(a, b))
			if difference > MAX_CHANNEL_DIFFERENCE:
				differences.append((x, y, a, b))
	for x, y, a, b in differences[:20]:
		print("  (%3d, %3d): 1x %s, %dx %s" % (x, y, a, SCALE, b))
	print("%s: %d pixels differ" % (label, len(differences)))
	return not differences


def main():
	if len(sys.argv) < 3:
		sys.exit(__doc__)
	playbench, program = sys.argv[1], sys.argv[2]
	flip = int(sys.argv[3]) if len(sys.argv) > 3 else 4
	success = True
	with tempfile.TemporaryDirectory() as tmp:
		for basic in (False, True):
			label = "render passes" if basic else "default draw path"
			nativeRam, nativeShot = run(playbench, program, flip, tmp, "native", 1, basic)
			scaledRam, scaledShot = run(playbench, program, flip, tmp, "scaled", SCALE, basic)
			if nativeRam != scaledRam:
				count = sum(1 for a, b in zip(nativeRam, scaledRam) if a != b)
				print("%s: GS memory differs at %dx (%d bytes)" % (label, SCALE, count))
				success = False
			if not compare(label, nativeShot, scaledShot):
				success = False
	print("Upscaling matches." if success else "Upscaling differs.")
	return 0 if success else 1


if __name__ == "__main__":
	sys.exit(main())
