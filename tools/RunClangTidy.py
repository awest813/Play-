#!/usr/bin/env python3
"""Runs clang-tidy, with the checks in .clang-tidy, on the project's own code.

  RunClangTidy.py <build dir> [-j N] [--out <dir>] [file or folder]...

The build directory must have a compile_commands.json
(-DCMAKE_EXPORT_COMPILE_COMMANDS=ON) from Clang. Every file it builds from
Source and tools is checked, or only those in the files and folders given. What
isn't in that build, such as another platform's code, isn't checked. The
libraries in deps are left out.

Prints each finding once and exits 1 if there are any. With --out, also writes
<out>/findings.txt and <out>/summary.md.
"""
import argparse
import concurrent.futures
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OURS = ("Source" + os.sep, "tools" + os.sep)
FINDING = re.compile(r"^(/[^:]+):(\d+):(\d+): (?:warning|error): (.*) \[([^\]]+)\]$")


def is_ours(path):
	return os.path.relpath(path, ROOT).startswith(OURS)


def files_to_check(build, only):
	with open(os.path.join(build, "compile_commands.json")) as f:
		commands = json.load(f)
	files = {os.path.normpath(os.path.join(c["directory"], c["file"])) for c in commands}
	files = {f for f in files if is_ours(f) and f.endswith(".cpp")}
	if only:
		only = [os.path.abspath(p) for p in only]
		files = {f for f in files if any(f == p or f.startswith(p + os.sep) for p in only)}
	return sorted(files)


def check(tidy, build, path):
	"""The findings in a file and our headers it includes, and why it couldn't
	be checked, if it couldn't."""
	command = [tidy, "-p", build, "--quiet", "--header-filter=/(Source|tools)/", path]
	result = subprocess.run(command, capture_output=True, text=True, cwd=ROOT)
	findings = set()
	problem = None
	for line in result.stdout.splitlines():
		match = FINDING.match(line)
		if not match:
			continue
		name, row, column, text, checks = match.groups()
		if "clang-diagnostic-error" in checks:
			problem = "%s:%s: %s" % (name, row, text)
			continue
		name = os.path.normpath(name)
		if is_ours(name):
			checks = checks.replace(",-warnings-as-errors", "")
			findings.add((os.path.relpath(name, ROOT), int(row), int(column), text, checks))
	# clang-tidy exits with 1 when it has findings, vendored headers included
	if result.returncode not in (0, 1):
		problem = problem or "clang-tidy exited with %d: %s" % (result.returncode, result.stderr.strip()[-500:])
	return findings, problem


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("build")
	parser.add_argument("only", nargs="*")
	parser.add_argument("-j", type=int, default=os.cpu_count())
	parser.add_argument("--clang-tidy", default="clang-tidy")
	parser.add_argument("--out")
	args = parser.parse_args()

	files = files_to_check(args.build, args.only)
	if not files:
		sys.exit("No files to check in %s" % args.build)
	findings = set()
	problems = []
	with concurrent.futures.ThreadPoolExecutor(args.j) as pool:
		for found, problem in pool.map(lambda f: check(args.clang_tidy, args.build, f), files):
			findings |= found
			if problem:
				problems.append(problem)

	lines = ["%s:%d:%d: %s [%s]" % f for f in sorted(findings)]
	lines += ["not checked: %s" % p for p in problems]
	summary = "%d files checked, %d findings" % (len(files) - len(problems), len(findings))
	if problems:
		summary += ", %d files that couldn't be checked" % len(problems)
	print("\n".join(lines + [summary]))
	if args.out:
		os.makedirs(args.out, exist_ok=True)
		with open(os.path.join(args.out, "findings.txt"), "w") as f:
			f.write("\n".join(lines + [summary]) + "\n")
		with open(os.path.join(args.out, "summary.md"), "w") as f:
			f.write("### clang-tidy\n\n%s.\n" % summary)
			if lines:
				f.write("\n```\n%s\n```\n" % "\n".join(lines[:200]))
	return 1 if lines else 0


if __name__ == "__main__":
	sys.exit(main())
