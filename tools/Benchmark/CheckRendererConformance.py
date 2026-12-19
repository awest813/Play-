#!/usr/bin/env python3
"""Checks that the Vulkan and OpenGL renderers draw the same picture: the
displayed picture of gs_scenes (as --screenshot writes it) must match between
them, a pixel's channels within TOLERANCE, except in the areas KNOWN_GAPS
lists, where OpenGL can't do what the GS does or the GS itself gives no one
answer.

GS memory isn't compared: the OpenGL renderer keeps what it draws in its own
frame buffers and doesn't write it back, so only the picture is comparable.

Exits 77 (a skipped test) unless both renderers can run here.

Usage: CheckRendererConformance.py <playbench> <gs_scenes.elf> [flip]
"""
import os
import subprocess
import sys
import tempfile

# Shares CheckPresentation's helpers without leaving bytecode in the source tree
sys.dont_write_bytecode = True
from CheckPresentation import SKIPPED, read_bmp

RENDERERS = ("vulkan", "opengl")
SIZE = (640, 448)
# Colours may differ by this much a channel: rounding in bilinear filtering
TOLERANCE = 3

# Areas of gs_scenes where the renderers may differ: (why, rectangles as
# (left, top, right, bottom), how many pixels may differ). Keep
# docs/RENDERERS.md in step.
KNOWN_GAPS = [
	# Textured from the frame buffer it draws to, overlapping its source: what
	# the GS reads depends on its texture cache, so there's no one answer
	("sprite overlapping its own source", [(110, 70, 170, 110)], None),
	# COLCLAMP off: the GS wraps blended colours; OpenGL blends in fixed
	# function, which clamps
	("blending without colour clamping", [(420, 70, 470, 108)], None),
	# OpenGL rasterises lines with its diamond rule: a pixel more where a line
	# steps (one a line here)
	("line ends", [(485, 55, 640, 105)], 8),
	# OpenGL masks whole channels: FBMSK bits within a channel need the
	# destination in the shader, which GLES doesn't have. The 24 bit view of the
	# frame buffer, drawn over its middle, is still checked.
	("frame buffer mask within a channel",
	 [(340, 250, 470, 270), (340, 300, 470, 330), (340, 270, 400, 300), (440, 270, 470, 300)], None),
	# OpenGL has no mipmapping: it always samples the base level
	("mipmaps and fixed LOD", [(270, 345, 470, 448)], None),
]


def screenshot(playbench, program, flip, renderer, path):
	"""False when the renderer can't run here."""
	command = [playbench, "--warmup", "0", "--frames", str(flip + 2), "--gs", renderer,
	           "--gs-ram-hash", str(flip), "--screenshot", path, program]
	result = subprocess.run(command, capture_output=True, text=True)
	if result.returncode == SKIPPED:
		return False
	if result.returncode != 0:
		sys.exit("%s failed (%d):\n%s%s" % (" ".join(command), result.returncode, result.stdout, result.stderr))
	return True


def gap_at(x, y):
	for index, (_, rectangles, _) in enumerate(KNOWN_GAPS):
		for left, top, right, bottom in rectangles:
			if left <= x < right and top <= y < bottom:
				return index
	return None


def compare(reference, other):
	"""Descriptions of what's wrong (empty when the pictures match)."""
	problems = []
	gapCounts = [0] * len(KNOWN_GAPS)
	wrong = []
	for y in range(SIZE[1]):
		for x in range(SIZE[0]):
			a, b = reference[y][x], other[y][x]
			if max(abs(p - q) for p, q in zip(a, b)) <= TOLERANCE:
				continue
			gap = gap_at(x, y)
			if gap is None:
				wrong.append((x, y, a, b))
			else:
				gapCounts[gap] += 1
	if wrong:
		x, y, a, b = wrong[0]
		problems.append("%d pixels differ outside the known gaps; the first, at (%d, %d), is %s on %s, %s on %s" % (
		    len(wrong), x, y, a, RENDERERS[0], b, RENDERERS[1]))
	for (why, _, allowed), count in zip(KNOWN_GAPS, gapCounts):
		print("  known gap, %s: %d pixels differ" % (why, count))
		if allowed is not None and count > allowed:
			problems.append("%s: %d pixels differ, more than the %d expected" % (why, count, allowed))
	return problems


def main():
	if len(sys.argv) < 3:
		sys.exit(__doc__)
	playbench, program = sys.argv[1], sys.argv[2]
	flip = int(sys.argv[3]) if len(sys.argv) > 3 else 1
	pictures = []
	with tempfile.TemporaryDirectory() as folder:
		for renderer in RENDERERS:
			path = os.path.join(folder, renderer + ".bmp")
			if not screenshot(playbench, program, flip, renderer, path):
				print("%s: can't run here, skipped" % renderer)
				return SKIPPED
			width, height, rows = read_bmp(path)
			if (width, height) != SIZE:
				sys.exit("%s: the picture is %dx%d, not %dx%d" % ((renderer, width, height) + SIZE))
			pictures.append(rows)
	problems = compare(pictures[0], pictures[1])
	for problem in problems:
		print(problem)
	if problems:
		print("The renderers disagree.")
		return 1
	print("The renderers agree outside the known gaps.")
	return 0


if __name__ == "__main__":
	sys.exit(main())
