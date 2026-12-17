#!/usr/bin/env python3
"""Compares two playtrace files (see README.md).

The EE and IOP calls are compared as two separate sequences, since how the
two processors interleave can change without either one behaving
differently. For each processor it prints the first call that differs, with
the calls around it, then the functions whose call counts differ.

Exit status: 0 if the traces match, 1 if they differ, 2 on bad input.
"""

import argparse
import collections
import sys

FIELDS = ["frame", "cpu", "thread", "module", "function", "id", "args", "result", "address"]
# Compared unless --ignore says otherwise. The frame a call lands in depends
# on timing, which is not what this tool checks by default.
DEFAULT_IGNORED = {"frame"}


class Call:
    __slots__ = ["line", "fields"]

    def __init__(self, line, fields):
        self.line = line
        self.fields = fields

    def key(self, compared):
        return tuple(self.fields[name] for name in compared)

    def describe(self):
        f = self.fields
        result = f["result"]
        return "frame %s  thread %s  %s.%s(%s) -> %s  @%s" % (
            f["frame"], f["thread"], f["module"], f["function"],
            ", ".join(f["args"].split()), result, f["address"])


def read_trace(path):
    calls = {"ee": [], "iop": []}
    with open(path, "r", encoding="utf-8", errors="replace") as trace:
        for number, text in enumerate(trace, 1):
            text = text.rstrip("\n")
            if not text or text.startswith("#"):
                continue
            parts = text.split("\t")
            if len(parts) != len(FIELDS):
                raise ValueError("%s:%d: expected %d fields, got %d" % (path, number, len(FIELDS), len(parts)))
            fields = dict(zip(FIELDS, parts))
            if fields["cpu"] not in calls:
                raise ValueError("%s:%d: unknown processor '%s'" % (path, number, fields["cpu"]))
            calls[fields["cpu"]].append(Call(number, fields))
    return calls


def first_difference(left, right, compared):
    for index in range(min(len(left), len(right))):
        if left[index].key(compared) != right[index].key(compared):
            return index
    if len(left) != len(right):
        return min(len(left), len(right))
    return None


def count_by_function(calls):
    return collections.Counter("%s.%s" % (c.fields["module"], c.fields["function"]) for c in calls)


def report(cpu, left, right, compared, context, out):
    index = first_difference(left, right, compared)
    if index is None:
        out.write("%s: %d calls, identical\n" % (cpu, len(left)))
        return False

    out.write("%s: traces differ at call %d (%d calls in A, %d in B)\n" % (cpu, index + 1, len(left), len(right)))
    start = max(0, index - context)
    for i in range(start, index):
        out.write("    %s\n" % left[i].describe())
    if index < len(left):
        out.write("  A %s   (line %d)\n" % (left[index].describe(), left[index].line))
    else:
        out.write("  A (trace ends)\n")
    if index < len(right):
        out.write("  B %s   (line %d)\n" % (right[index].describe(), right[index].line))
    else:
        out.write("  B (trace ends)\n")
    if index < len(left) and index < len(right):
        changed = [name for name in compared if left[index].fields[name] != right[index].fields[name]]
        out.write("    differs in: %s\n" % ", ".join(changed))

    left_counts = count_by_function(left)
    right_counts = count_by_function(right)
    changes = []
    for name in set(left_counts) | set(right_counts):
        if left_counts[name] != right_counts[name]:
            changes.append((abs(left_counts[name] - right_counts[name]), name))
    if changes:
        out.write("  call counts that differ (A -> B):\n")
        for _, name in sorted(changes, key=lambda c: (-c[0], c[1]))[:20]:
            out.write("    %-40s %8d -> %d\n" % (name, left_counts[name], right_counts[name]))
    return True


def main(argv):
    parser = argparse.ArgumentParser(description="Compares two playtrace files.")
    parser.add_argument("a", help="first trace (A)")
    parser.add_argument("b", help="second trace (B)")
    parser.add_argument("--ignore", default=",".join(sorted(DEFAULT_IGNORED)),
                        help="comma-separated fields not to compare (default: frame). Fields: "
                             + ", ".join(f for f in FIELDS if f != "cpu"))
    parser.add_argument("--compare-all", action="store_true", help="compare every field, the frame too")
    parser.add_argument("--context", type=int, default=5, help="calls to show before a difference (default 5)")
    parser.add_argument("--cpu", choices=["ee", "iop"], help="compare one processor only")
    args = parser.parse_args(argv)

    ignored = set() if args.compare_all else {f for f in args.ignore.split(",") if f}
    unknown = ignored - set(FIELDS)
    if unknown or "cpu" in ignored:
        parser.error("can't ignore: %s" % ", ".join(sorted(unknown | ({"cpu"} & ignored))))
    compared = [f for f in FIELDS if f not in ignored and f != "cpu"]

    try:
        left = read_trace(args.a)
        right = read_trace(args.b)
    except (OSError, ValueError) as error:
        sys.stderr.write("error: %s\n" % error)
        return 2

    differ = False
    for cpu in (["ee", "iop"] if args.cpu is None else [args.cpu]):
        differ |= report(cpu, left[cpu], right[cpu], compared, args.context, sys.stdout)
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
