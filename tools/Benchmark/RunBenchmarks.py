#!/usr/bin/env python3
"""Runs the benchmark suite with playbench and summarizes the results.

  RunBenchmarks.py <playbench> [--runs N] [--warmup N] [--frames N]
                   [--extra <file>]... [--out <dir>] [--baseline <results.json>]
                   [--instructions]

Runs every program in tests/bench (and each --extra program or disc image, for
example a private game image that must never be committed), N times each, and
keeps the median. Writes <out>/results.json and <out>/summary.md, and prints the
summary. With --baseline, the summary also compares fps with an earlier
results.json. Comparisons only inform: nothing here fails on a slowdown, since
timings on shared machines vary too much for a hard threshold.

--instructions also counts the host instructions each program takes, with
valgrind. The count is the same within 1 or 2% on any machine, so unlike fps it
shows small changes. A rise of over 3% since the baseline is pointed out, as a
warning on GitHub Actions.
"""
import argparse
import concurrent.futures
import json
import os
import platform
import re
import statistics
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
BENCH_DIR = os.path.normpath(os.path.join(HERE, "..", "..", "tests", "bench"))
# What the instruction counts cover: long enough for the program's own work to
# outweigh starting up, which is about 170 million instructions
COUNT_ARGS = ["--warmup", "5", "--frames", "30"]
COUNT_RUNS = 3
COUNT_WARNING = 1.03
SUITE = ["ee_int", "ee_fpu", "vu0_macro", "gif_path3", "vu1_xform"]


def cpu_name():
	try:
		with open("/proc/cpuinfo") as f:
			for line in f:
				if line.startswith("model name"):
					return line.split(":", 1)[1].strip()
	except OSError:
		pass
	return platform.processor() or platform.machine()


def run_one(playbench, path, name, args, tmp):
	json_path = os.path.join(tmp, "run.json")
	cmd = [playbench, "--warmup", str(args.warmup), "--frames", str(args.frames),
	       "--timeout", str(args.timeout), "--name", name, "--json", json_path, path]
	result = subprocess.run(cmd, capture_output=True, text=True)
	if result.returncode != 0:
		return None, (result.stdout + result.stderr).strip()
	with open(json_path) as f:
		return json.load(f), None


def count_instructions(playbench, path):
	"""Host instructions of one run, or None and what went wrong"""
	cmd = ["valgrind", "--tool=cachegrind", "--cache-sim=no", "--cachegrind-out-file=/dev/null",
	       "--smc-check=all-non-file", playbench] + COUNT_ARGS + ["--timeout", "300", path]
	result = subprocess.run(cmd, capture_output=True, text=True)
	match = re.search(r"I\s+refs:\s+([\d,]+)", result.stderr)
	if result.returncode != 0 or not match:
		return None, (result.stdout + result.stderr).strip()
	return int(match.group(1).replace(",", "")), None


def add_instructions(playbench, programs, benchmarks):
	"""Adds the lowest count of COUNT_RUNS runs to each benchmark. How the
	emulator's threads happen to interleave only ever adds to it."""
	ok = True
	with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
		runs = [[pool.submit(count_instructions, playbench, path) for _ in range(COUNT_RUNS)] for _, path in programs]
		for benchmark, futures in zip(benchmarks, runs):
			counts = [f.result() for f in futures]
			errors = [error for count, error in counts if count is None]
			if errors:
				ok = False
				print("%s: %s" % (benchmark["name"], errors[0]), file=sys.stderr)
			else:
				benchmark["instructions"] = min(count for count, _ in counts)
	return ok


def warn_of_rises(benchmarks, baseline):
	base = {b["name"]: b for b in (baseline or {}).get("benchmarks", [])}
	prefix = "::warning title=Slower::" if os.environ.get("GITHUB_ACTIONS") == "true" else "warning: "
	for r in benchmarks:
		before = base.get(r["name"], {}).get("instructions")
		if before and r.get("instructions", 0) > before * COUNT_WARNING:
			print("%s%s takes %.1f%% more instructions than the baseline (%.0fM, was %.0fM)" % (
			    prefix, r["name"], (r["instructions"] / before - 1) * 100, r["instructions"] / 1e6, before / 1e6))


def median_run(runs):
	"""The run with the median fps, so its zone times match its fps."""
	ordered = sorted(runs, key=lambda r: r["fps"])
	return dict(ordered[len(ordered) // 2], fpsRuns=[r["fps"] for r in runs])


def make_summary(results, baseline):
	zone_names = []
	for r in results["benchmarks"]:
		for zone, ms in r.get("zonesMsPerFrame", {}).items():
			if zone not in zone_names and ms > 0.0005:
				zone_names.append(zone)
	lines = []
	lines.append("Host: %s, %s" % (results["host"]["cpu"], results["host"]["system"]))
	lines.append("")
	header = ["benchmark", "fps", "ms/frame", "spread"]
	if baseline:
		header.append("vs baseline")
	counted = any("instructions" in r for r in results["benchmarks"])
	if counted:
		header.append("instructions")
		if baseline:
			header.append("vs baseline")
	header += ["%s ms" % z for z in zone_names]
	lines.append("| " + " | ".join(header) + " |")
	lines.append("|" + "|".join(["---"] + ["---:"] * (len(header) - 1)) + "|")
	base = {b["name"]: b for b in (baseline or {}).get("benchmarks", [])}
	for r in results["benchmarks"]:
		if "error" in r:
			lines.append("| %s | error: %s |" % (r["name"], r["error"].splitlines()[-1]))
			continue
		runs = r["fpsRuns"]
		spread = (max(runs) - min(runs)) / r["fps"] * 100 if len(runs) > 1 else 0
		row = [r["name"], "%.1f" % r["fps"], "%.3f" % (1000.0 / r["fps"]), "%.1f%%" % spread]
		if baseline:
			b = base.get(r["name"])
			row.append("%+.1f%%" % ((r["fps"] / b["fps"] - 1) * 100) if b and "fps" in b else "")
		if counted:
			count = r.get("instructions")
			row.append("%.0fM" % (count / 1e6) if count else "")
			if baseline:
				before = base.get(r["name"], {}).get("instructions")
				row.append("%+.1f%%" % ((count / before - 1) * 100) if count and before else "")
		zones = r.get("zonesMsPerFrame", {})
		row += ["%.3f" % zones[z] if z in zones else "" for z in zone_names]
		lines.append("| " + " | ".join(row) + " |")
	if not zone_names:
		lines.append("")
		lines.append("No time per zone: playbench was built without PROFILE (use the 'profile' preset).")
	return "\n".join(lines) + "\n"


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("playbench")
	parser.add_argument("--runs", type=int, default=3)
	parser.add_argument("--warmup", type=int, default=120)
	parser.add_argument("--frames", type=int, default=600)
	parser.add_argument("--timeout", type=int, default=600)
	parser.add_argument("--extra", action="append", default=[], help="another program or disc image to run")
	parser.add_argument("--out", default=".")
	parser.add_argument("--baseline")
	parser.add_argument("--instructions", action="store_true", help="also count host instructions (needs valgrind)")
	args = parser.parse_args()

	programs = [(name, os.path.join(BENCH_DIR, name + ".elf")) for name in SUITE]
	programs += [(os.path.basename(p), p) for p in args.extra]

	results = {
		"host": {"cpu": cpu_name(), "system": "%s %s" % (platform.system(), platform.machine()),
		         "cpuCount": os.cpu_count()},
		"settings": {"runs": args.runs, "warmupFrames": args.warmup, "frames": args.frames},
		"benchmarks": [],
	}
	failed = False
	with tempfile.TemporaryDirectory() as tmp:
		for name, path in programs:
			runs = []
			error = None
			for _ in range(args.runs):
				run, error = run_one(args.playbench, path, name, args, tmp)
				if run is None:
					break
				runs.append(run)
			if error:
				failed = True
				print("%s: %s" % (name, error), file=sys.stderr)
				results["benchmarks"].append({"name": name, "error": error})
			else:
				results["benchmarks"].append(median_run(runs))

	if args.instructions and not add_instructions(args.playbench, programs, results["benchmarks"]):
		failed = True

	baseline = None
	if args.baseline:
		with open(args.baseline) as f:
			baseline = json.load(f)
	summary = make_summary(results, baseline)
	os.makedirs(args.out, exist_ok=True)
	with open(os.path.join(args.out, "results.json"), "w") as f:
		json.dump(results, f, indent=2)
		f.write("\n")
	with open(os.path.join(args.out, "summary.md"), "w") as f:
		f.write(summary)
	print(summary, end="")
	warn_of_rises(results["benchmarks"], baseline)
	return 1 if failed else 0


if __name__ == "__main__":
	sys.exit(main())
