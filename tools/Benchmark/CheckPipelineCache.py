#!/usr/bin/env python3
"""Checks the Vulkan pipeline cache kept on disk (renderer.pipelinecache): a
second run of a program prepares every draw pipeline the first one used
before it draws, and creates none while drawing; GS memory is the same either
way; damaged files are ignored and replaced; and nothing is kept when the
cache is turned off. On both draw paths, at 1x and 2x resolution.

Exits 77 (a skipped test) when Vulkan can't run here.

Usage: CheckPipelineCache.py <playbench> <program.elf>
"""
import os
import re
import subprocess
import sys
import tempfile

SKIPPED = 77
HASH_FRAME = 20
FRAMES = 30

CONFIGURATIONS = [
	("interlock", []),
	("render passes", ["renderer.vulkan.basicfeatures=true"]),
	("interlock, upscaled", ["renderer.opengl.resfactor=2"]),
	("render passes, upscaled", ["renderer.vulkan.basicfeatures=true", "renderer.opengl.resfactor=2"]),
]


class Skipped(Exception):
	pass


def run(playbench, program, cacheFolder, settings):
	"""(prewarmed, created while drawing, GS memory hash)"""
	command = [playbench, "--warmup", "0", "--frames", str(FRAMES), "--gs", "vulkan",
	           "--gs-ram-hash", str(HASH_FRAME), "--setting", "renderer.cachedirectory=" + cacheFolder]
	for setting in settings:
		command += ["--setting", setting]
	command.append(program)
	result = subprocess.run(command, capture_output=True, text=True)
	if result.returncode == SKIPPED:
		raise Skipped()
	if result.returncode != 0:
		sys.exit("%s failed (%d):\n%s%s" % (" ".join(command), result.returncode, result.stdout, result.stderr))
	pipelines = re.search(r"vulkan pipelines: (\d+) prewarmed, (\d+) created while drawing", result.stdout)
	gsRamHash = re.search(r"gs_ram_hash frame \d+: ([0-9a-f]+)", result.stdout)
	if not pipelines or not gsRamHash:
		sys.exit("Unexpected output from %s:\n%s" % (" ".join(command), result.stdout))
	return int(pipelines.group(1)), int(pipelines.group(2)), gsRamHash.group(1)


def cache_files(cacheFolder):
	return sorted(os.path.join(root, name) for root, _, names in os.walk(cacheFolder) for name in names)


def damage(path):
	"""Flips a byte in the middle of the file."""
	with open(path, "r+b") as f:
		data = bytearray(f.read())
		data[len(data) // 2] ^= 0xFF
		f.seek(0)
		f.write(data)


def check_configuration(playbench, program, settings, folder):
	"""Descriptions of what's wrong."""
	problems = []
	cacheFolder = os.path.join(folder, "cache")

	prewarmed, created, firstHash = run(playbench, program, cacheFolder, settings)
	if prewarmed != 0 or created == 0:
		problems.append("first run: %d prewarmed, %d created while drawing (expected 0, some)" % (prewarmed, created))
	used = created
	files = cache_files(cacheFolder)
	if not any(path.endswith(".pipelines") for path in files) or not any(path.endswith(".bin") for path in files):
		problems.append("first run: kept %s, not a pipeline list and a driver cache" % files)

	# Prewarming counts draw pipelines; drawing also counts the ones that go
	# with them (render-pass loads and stores), so up to as many
	prewarmed, created, gsRamHash = run(playbench, program, cacheFolder, settings)
	if not (0 < prewarmed <= used) or created != 0:
		problems.append("second run: %d prewarmed, %d created while drawing (expected 1 to %d, 0)" % (prewarmed, created, used))
	if gsRamHash != firstHash:
		problems.append("second run: GS memory differs from the first run's")

	for path in cache_files(cacheFolder):
		damage(path)
	prewarmed, created, gsRamHash = run(playbench, program, cacheFolder, settings)
	if prewarmed != 0 or created != used:
		problems.append("damaged files: %d prewarmed, %d created while drawing (expected 0, %d)" % (prewarmed, created, used))
	if gsRamHash != firstHash:
		problems.append("damaged files: GS memory differs from the first run's")

	prewarmed, created, _ = run(playbench, program, cacheFolder, settings)
	if not (0 < prewarmed <= used) or created != 0:
		problems.append("after damaged files: %d prewarmed, %d created while drawing (expected 1 to %d, 0)" % (prewarmed, created, used))

	offFolder = os.path.join(folder, "off")
	for _ in range(2):
		prewarmed, created, gsRamHash = run(playbench, program, offFolder, settings + ["renderer.pipelinecache=false"])
	if prewarmed != 0 or created != used:
		problems.append("turned off: %d prewarmed, %d created while drawing (expected 0, %d)" % (prewarmed, created, used))
	if cache_files(offFolder):
		problems.append("turned off: kept %s" % cache_files(offFolder))
	if gsRamHash != firstHash:
		problems.append("turned off: GS memory differs")
	return problems


def main():
	if len(sys.argv) < 3:
		sys.exit(__doc__)
	playbench, program = sys.argv[1], sys.argv[2]
	failed = False
	try:
		for name, settings in CONFIGURATIONS:
			with tempfile.TemporaryDirectory() as folder:
				problems = check_configuration(playbench, program, settings, folder)
			print("%s: %s" % (name, "; ".join(problems) if problems else "ok"))
			failed = failed or bool(problems)
	except Skipped:
		print("Vulkan can't run here: skipped")
		return SKIPPED
	if failed:
		print("The pipeline cache is wrong.")
		return 1
	return 0


if __name__ == "__main__":
	sys.exit(main())
