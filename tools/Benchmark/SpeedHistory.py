#!/usr/bin/env python3
"""Keeps the benchmark results of each commit, and draws them as a web page.

  SpeedHistory.py <dir> --add <results.json> --commit <sha> --date <ISO 8601>
                  [--subject <text>] [--repository <url>]

Adds a results.json from RunBenchmarks.py to <dir>/history.json, replacing what
that commit had, and writes <dir>/index.html, which needs no other file.
<dir>/results.json becomes a copy of the results, for RunBenchmarks.py
--baseline. The Tests workflow does this for each push to the default branch
(docs/TESTING.md).
"""
import argparse
import json
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# Enough for years. Keeps the page from growing without limit.
MAX_COMMITS = 2000


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("dir")
	parser.add_argument("--add", required=True)
	parser.add_argument("--commit", required=True)
	parser.add_argument("--date", required=True)
	parser.add_argument("--subject", default="")
	parser.add_argument("--repository", default="")
	args = parser.parse_args()

	with open(args.add) as f:
		results = json.load(f)
	benchmarks = {}
	for r in results["benchmarks"]:
		values = {key: r[key] for key in ("instructions", "fps") if key in r}
		if values:
			benchmarks[r["name"]] = values
	if not benchmarks:
		sys.exit("%s has no results" % args.add)

	os.makedirs(args.dir, exist_ok=True)
	path = os.path.join(args.dir, "history.json")
	history = []
	if os.path.exists(path):
		with open(path) as f:
			history = json.load(f)
	history = [c for c in history if c["commit"] != args.commit]
	history.append({"commit": args.commit, "date": args.date, "subject": args.subject,
	                "cpu": results["host"]["cpu"], "benchmarks": benchmarks})
	history = history[-MAX_COMMITS:]
	with open(path, "w") as f:
		json.dump(history, f, indent=1)
		f.write("\n")
	shutil.copyfile(args.add, os.path.join(args.dir, "results.json"))

	with open(os.path.join(HERE, "SpeedHistory.html")) as f:
		page = f.read()
	# In a script element, "</script" in a commit's subject would end it
	data = json.dumps({"repository": args.repository, "commits": history}).replace("<", "\\u003c")
	with open(os.path.join(args.dir, "index.html"), "w") as f:
		f.write(page.replace("/*DATA*/null", data))
	print("%d commits in %s" % (len(history), path))


if __name__ == "__main__":
	main()
