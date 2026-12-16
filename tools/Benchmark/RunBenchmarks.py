#!/usr/bin/env python3
"""Runs the benchmark suite with playbench and summarizes the results.

  RunBenchmarks.py <playbench> [--runs N] [--warmup N] [--frames N]
                   [--extra <file>]... [--out <dir>] [--baseline <results.json>]

Runs every program in tests/bench (and each --extra program or disc image, for
example a private game image that must never be committed), N times each, and
keeps the median. Writes <out>/results.json and <out>/summary.md, and prints the
summary. With --baseline, the summary also compares fps with an earlier
results.json. Comparisons only inform: nothing here fails on a slowdown, since
timings on shared machines vary too much for a hard threshold.
"""
import argparse
import json
import os
import platform
import statistics
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
BENCH_DIR = os.path.normpath(os.path.join(HERE, "..", "..", "tests", "bench"))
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
	return 1 if failed else 0


if __name__ == "__main__":
	sys.exit(main())
