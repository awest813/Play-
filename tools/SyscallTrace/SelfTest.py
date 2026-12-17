#!/usr/bin/env python3
"""Checks playtrace and diff_traces.py (run by ctest).

Usage: SelfTest.py <playtrace> <ee program.elf> <iop module.irx>
"""

import io
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import diff_traces  # noqa: E402


def run_trace(playtrace, program, output):
    result = subprocess.run([playtrace, "--frames", "300", "--timeout", "120", "-o", output, program],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    if result.returncode != 0:
        raise AssertionError("playtrace failed on %s:\n%s" % (program, result.stdout))


def diff(a, b, *options):
    out = io.StringIO()
    saved = sys.stdout
    sys.stdout = out
    try:
        status = diff_traces.main([a, b] + list(options))
    finally:
        sys.stdout = saved
    return status, out.getvalue()


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def main(argv):
    playtrace, ee_program, iop_module = argv
    with tempfile.TemporaryDirectory() as work:
        for name, program, cpu, expected in [
            ("ee", ee_program, "ee", ("kernel", "osSleepThread")),
            ("iop", iop_module, "iop", ("thmsgbx", "ReceiveMbx")),
        ]:
            first = os.path.join(work, name + "1.trace")
            second = os.path.join(work, name + "2.trace")
            run_trace(playtrace, program, first)
            run_trace(playtrace, program, second)

            calls = diff_traces.read_trace(first)[cpu]
            check(calls, "%s: no %s calls traced" % (program, cpu))
            names = {(c.fields["module"], c.fields["function"]) for c in calls}
            check(expected in names, "%s: no %s.%s call in the trace" % (program, expected[0], expected[1]))
            check(any(c.fields["result"] != "-" for c in calls), "%s: no call has a result" % program)

            status, text = diff(first, second)
            check(status == 0, "%s: two runs differ:\n%s" % (program, text))

            # Change one call's result: the diff must find it, and say so.
            with open(first) as trace:
                lines = trace.readlines()
            target = next(i for i, line in enumerate(lines)
                          if not line.startswith("#") and line.split("\t")[1] == cpu
                          and line.split("\t")[7] not in ("-", "DEADBEEF"))
            fields = lines[target].split("\t")
            fields[7] = "DEADBEEF"
            lines[target] = "\t".join(fields)
            changed = os.path.join(work, name + "-changed.trace")
            with open(changed, "w") as trace:
                trace.writelines(lines)
            status, text = diff(first, changed)
            check(status == 1, "%s: the changed result was not found:\n%s" % (program, text))
            check("differs in: result" in text and "DEADBEEF" in text,
                  "%s: the report doesn't show the changed result:\n%s" % (program, text))
            check("(line %d)" % (target + 1) in text, "%s: the report points at the wrong line:\n%s" % (program, text))

            # The frame a call lands in is ignored unless asked for.
            with open(first) as trace:
                lines = trace.readlines()
            fields = lines[target].split("\t")
            fields[0] = str(int(fields[0]) + 1)
            lines[target] = "\t".join(fields)
            with open(changed, "w") as trace:
                trace.writelines(lines)
            status, text = diff(first, changed)
            check(status == 0, "%s: a frame change counted as a difference:\n%s" % (program, text))
            status, text = diff(first, changed, "--compare-all")
            check(status == 1, "%s: --compare-all missed a frame change:\n%s" % (program, text))
    print("SyscallTrace self-test passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
