#!/usr/bin/env python3
"""Checks that the Vulkan renderer's two draw paths draw the same thing.

The renderer draws with fragment shader interlock where the device has it, and
otherwise with render passes that load and store GS memory around each draw
(the setting renderer.vulkan.basicfeatures forces the second). This runs a
program once with each, off screen, and compares GS memory at one frame.

Bilinear filtering can round a value either way where a sample falls exactly
between two results, so bytes may differ by one, a few times. Anything more is
a difference between the paths.

Exits 77 (a skipped test) when there is no Vulkan device.

Usage: CompareVulkanPaths.py <playbench> <program.elf> [frame]
"""
import os
import subprocess
import sys
import tempfile

SKIPPED = 77
MAX_OFF_BY_ONE_BYTES = 16


def dump(playbench, program, frame, path, basic):
	command = [playbench, "--warmup", "0", "--frames", str(frame + 2), "--gs", "vulkan",
	           "--gs-ram-hash", str(frame), "--gs-ram-dump", path, program]
	if basic:
		command[1:1] = ["--setting", "renderer.vulkan.basicfeatures=true"]
	result = subprocess.run(command, capture_output=True, text=True)
	if result.returncode == SKIPPED:
		print(result.stdout.strip())
		sys.exit(SKIPPED)
	if result.returncode != 0:
		sys.exit("playbench failed (%d):\n%s%s" % (result.returncode, result.stdout, result.stderr))
	with open(path, "rb") as f:
		return f.read()


def main():
	if len(sys.argv) < 3:
		sys.exit(__doc__)
	playbench, program = sys.argv[1], sys.argv[2]
	frame = int(sys.argv[3]) if len(sys.argv) > 3 else 4
	with tempfile.TemporaryDirectory() as tmp:
		interlock = dump(playbench, program, frame, os.path.join(tmp, "interlock.bin"), False)
		renderPasses = dump(playbench, program, frame, os.path.join(tmp, "renderpasses.bin"), True)

	offByOne = []
	larger = []
	for address, (a, b) in enumerate(zip(interlock, renderPasses)):
		if a != b:
			(offByOne if abs(a - b) == 1 else larger).append((address, a, b))

	for address, a, b in (larger + offByOne)[:20]:
		print("  0x%06x: interlock %3d, render passes %3d" % (address, a, b))
	print("%s: %d bytes differ by one, %d by more" % (os.path.basename(program), len(offByOne), len(larger)))
	if larger or len(offByOne) > MAX_OFF_BY_ONE_BYTES:
		print("The draw paths differ.")
		return 1
	print("The draw paths match.")
	return 0


if __name__ == "__main__":
	sys.exit(main())
