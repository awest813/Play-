#!/usr/bin/env python3
"""Runs the tests of a coverage build and reports which code they run.

  RunCoverage.py <build dir> [--out <dir>] [-j N]

Build with the coverage preset first. Writes <out>/summary.md (coverage by
folder), <out>/summary.json (by file) and <out>/html (every line). The libraries
in deps and the tests themselves aren't counted.

Code the recompilers generate can't be measured, only the code that generates
it: a covered instruction was recompiled, and its result is what the tests check.
"""
import argparse
import collections
import glob
import json
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def test_programs(build):
	"""Every program the tests run"""
	result = subprocess.run(["ctest", "--test-dir", build, "--show-only=json-v1"],
	                        capture_output=True, text=True, check=True)
	programs = set()
	for test in json.loads(result.stdout)["tests"]:
		for arg in test.get("command", []):
			path = os.path.realpath(arg)
			if path.startswith(os.path.realpath(build) + os.sep) and os.path.isfile(path) and os.access(path, os.X_OK):
				programs.add(path)
	return sorted(programs)


def folder_of(name):
	"""The folder a file counts towards: Source, or a folder right inside it"""
	parts = name.split("/")
	return "/".join(parts[:2]) if len(parts) > 2 else parts[0]


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("build")
	parser.add_argument("--out", default="coverage")
	parser.add_argument("-j", type=int, default=os.cpu_count())
	args = parser.parse_args()

	build = os.path.abspath(args.build)
	out = os.path.abspath(args.out)
	raw = os.path.join(out, "raw")
	os.makedirs(raw, exist_ok=True)
	if os.listdir(raw):
		sys.exit("%s has the results of an earlier run: use another --out" % raw)

	# %m: one file for each program, that runs of the same program add to
	env = dict(os.environ, LLVM_PROFILE_FILE=os.path.join(raw, "%4m.profraw"))
	tests = subprocess.run(["ctest", "--test-dir", build, "--output-on-failure", "-j", str(args.j)], env=env)

	profile = os.path.join(out, "tests.profdata")
	subprocess.run(["llvm-profdata", "merge", "-sparse", "-o", profile] + glob.glob(os.path.join(raw, "*.profraw")),
	               check=True)
	programs = test_programs(build)
	objects = programs[:1] + [a for p in programs[1:] for a in ("-object", p)]
	select = ["-instr-profile", profile, "-ignore-filename-regex", "(^/usr/|/deps/|/tools/|/build_cmake/|%s/)" % build]

	exported = subprocess.run(["llvm-cov", "export", "-summary-only"] + objects + select,
	                          capture_output=True, text=True, check=True)
	files = {}
	for entry in json.loads(exported.stdout)["data"][0]["files"]:
		name = os.path.relpath(os.path.realpath(entry["filename"]), ROOT)
		if name.startswith("Source/"):
			files[name] = {"lines": entry["summary"]["lines"]["count"], "covered": entry["summary"]["lines"]["covered"]}
	if not files:
		sys.exit("No coverage of anything in Source: is this a coverage build?")
	subprocess.run(["llvm-cov", "show", "-format=html", "-output-dir", os.path.join(out, "html")] + objects + select,
	               check=True, stdout=subprocess.DEVNULL)

	folders = collections.defaultdict(lambda: [0, 0])
	for name, counts in files.items():
		for key in (folder_of(name), "**Total**"):
			folders[key][0] += counts["lines"]
			folders[key][1] += counts["covered"]
	lines = ["### Test coverage", "", "| Folder | Lines | Run by the tests |", "|---|---:|---:|"]
	total = folders.pop("**Total**")
	for name, (count, covered) in sorted(folders.items()) + [("**Total**", total)]:
		lines.append("| %s | %s | %.1f%% |" % (name, format(count, ","), 100.0 * covered / max(count, 1)))
	summary = "\n".join(lines) + "\n"
	with open(os.path.join(out, "summary.md"), "w") as f:
		f.write(summary)
	with open(os.path.join(out, "summary.json"), "w") as f:
		json.dump(files, f, indent=1, sort_keys=True)
		f.write("\n")
	print(summary, end="")
	return tests.returncode


if __name__ == "__main__":
	sys.exit(main())
