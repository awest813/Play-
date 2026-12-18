#!/usr/bin/env python3
"""Checks the post-processing of presentation (filtering, line blending and
scanlines, from GsPostProcess) on every renderer that can present off screen
here: the presented window must match the one computed here from the
displayed picture.

The program must display a 640x448 picture (gs_scenes does). The window is
1280x896 with square pixels, so the picture fills it at exactly twice its
size. Drawn at a resolution factor of f, the picture (as --screenshot writes
it) is f times as large and each line is f texels tall: window pixel (x, y)
shows it at ((x + 0.5) * f / 2, (y + 0.5) * f / 2).

Exits 77 (a skipped test) when no renderer can run here.

Usage: CheckPostProcess.py <playbench> <program.elf> [flip]
"""
import os
import subprocess
import sys
import tempfile

# Shares CheckPresentation's helpers without leaving bytecode in the source tree
sys.dont_write_bytecode = True
from CheckPresentation import SKIPPED, RENDERERS, read_bmp

WINDOW = (1280, 896)
LINES = 448
# Every STEP-th pixel, across and down, is checked: enough to cover every
# phase of the 2x scaling (STEP is odd) while keeping the test quick
STEP = 7
# Colours may differ by this much a channel: rounding on the GPU
TOLERANCE = 3
SCANLINE_STRENGTH = 60

# (name, settings, bilinear, blend lines, scanline strength)
CASES = [
	# Upscaled: the picture is the window's size, its lines two texels tall
	("upscaled, bilinear, blend lines, scanlines",
	 ["renderer.opengl.resfactor=2", "renderer.postprocess.deinterlace=1",
	  "renderer.postprocess.scanlines=%d" % SCANLINE_STRENGTH], True, True, SCANLINE_STRENGTH),
	("nearest", ["renderer.presentation.bilinear=false"], False, False, 0),
	("bilinear", [], True, False, 0),
	("blend lines", ["renderer.presentation.bilinear=false", "renderer.postprocess.deinterlace=1"], False, True, 0),
	("bilinear, blend lines, scanlines",
	 ["renderer.postprocess.deinterlace=1", "renderer.postprocess.scanlines=%d" % SCANLINE_STRENGTH],
	 True, True, SCANLINE_STRENGTH),
]


def fract(value):
	return value - int(value // 1)


def expected_pixel(picture, width, height, x, y, bilinear, blendLines, scanlineStrength):
	"""The window pixel at (x, y), from the picture: GsPostProcess::Generate."""
	lineScale = height // LINES

	def fetch(tx, ty):
		return picture[min(max(ty, 0), height - 1)][min(max(tx, 0), width - 1)]

	def lerp(a, b, t):
		return tuple(ca + (cb - ca) * t for ca, cb in zip(a, b))

	def sample(px, py):
		if not bilinear:
			return fetch(int(px), int(py))
		sx, sy = px + 0.5, py + 0.5
		wx, wy = fract(sx), fract(sy)
		nx, ny = int(sx - wx + 0.5), int(sy - wy + 0.5)
		top = lerp(fetch(nx - 1, ny - 1), fetch(nx, ny - 1), wx)
		bottom = lerp(fetch(nx - 1, ny), fetch(nx, ny), wx)
		return lerp(top, bottom, wy)

	px = (x + 0.5) * width / WINDOW[0]
	py = (y + 0.5) * height / WINDOW[1]
	if blendLines:
		above = sample(px, py - lineScale)
		below = sample(px, py + lineScale)
		color = tuple(c * 0.5 + (a + b) * 0.25 for c, a, b in zip(sample(px, py), above, below))
	else:
		color = sample(px, py)
	if scanlineStrength:
		edge = abs(fract(py / lineScale) * 2 - 1)
		brightness = 1 - (scanlineStrength / 100) * edge * edge
		color = tuple(c * brightness for c in color)
	return color


def run(playbench, program, flip, renderer, settings, screenshot, capture):
	"""False when the renderer can't run here."""
	command = [playbench, "--warmup", "0", "--frames", str(flip + 2), "--gs", renderer,
	           "--gs-ram-hash", str(flip), "--screenshot", screenshot,
	           "--present", "%dx%d" % WINDOW, "--present-capture", capture,
	           "--setting", "renderer.presentation.aspect=1"]
	for setting in settings:
		command += ["--setting", setting]
	command.append(program)
	result = subprocess.run(command, capture_output=True, text=True)
	if result.returncode == SKIPPED:
		return False
	if result.returncode != 0:
		sys.exit("%s failed (%d):\n%s%s" % (" ".join(command), result.returncode, result.stdout, result.stderr))
	return True


def check_case(renderer, case, screenshot, capture):
	"""A description of what's wrong, or None."""
	name, settings, bilinear, blendLines, scanlineStrength = case
	width, height, picture = read_bmp(screenshot)
	if (width * LINES != height * 640) or (height % LINES != 0):
		return "the picture is %dx%d, not 640x448 (or a multiple)" % (width, height)
	windowWidth, windowHeight, window = read_bmp(capture)
	if (windowWidth, windowHeight) != WINDOW:
		return "the window is %dx%d, not %dx%d" % ((windowWidth, windowHeight) + WINDOW)
	wrong = 0
	checked = 0
	worst = None
	for y in range(0, windowHeight, STEP):
		for x in range(0, windowWidth, STEP):
			expected = expected_pixel(picture, width, height, x, y, bilinear, blendLines, scanlineStrength)
			actual = window[y][x]
			error = max(abs(a - e) for a, e in zip(actual, expected))
			checked += 1
			if error > TOLERANCE:
				wrong += 1
				if worst is None or error > worst[0]:
					worst = (error, x, y, actual, tuple(round(c) for c in expected))
	if wrong:
		error, x, y, actual, expected = worst
		return "%d of %d pixels are wrong; the worst, at (%d, %d), is %s, not %s" % (
		    wrong, checked, x, y, actual, expected)
	return None


def main():
	if len(sys.argv) < 3:
		sys.exit(__doc__)
	playbench, program = sys.argv[1], sys.argv[2]
	flip = int(sys.argv[3]) if len(sys.argv) > 3 else 1
	failures = []
	ran = False
	with tempfile.TemporaryDirectory() as folder:
		screenshot = os.path.join(folder, "picture.bmp")
		capture = os.path.join(folder, "window.bmp")
		for renderer in RENDERERS:
			for case in CASES:
				if not run(playbench, program, flip, renderer, case[1], screenshot, capture):
					print("%s: can't run here, skipped" % renderer)
					break
				ran = True
				problem = check_case(renderer, case, screenshot, capture)
				print("%s, %s: %s" % (renderer, case[0], problem or "ok"))
				if problem:
					failures.append((renderer, case[0]))
	if not ran:
		return SKIPPED
	if failures:
		print("Post-processing is wrong.")
		return 1
	return 0


if __name__ == "__main__":
	sys.exit(main())
