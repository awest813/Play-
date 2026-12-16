#!/usr/bin/env python3
"""Checks the boundary between the emulator core and its hosts.

Overhaul plan phase 1: frontends and host tools drive the emulator through
Play::CCore (Source/core/Core.h). They must not include the machine
(PS2VM.h) or the EE and IOP subsystems (ee/, iop/). The Qt debugger is the
exception: it inspects the machine by design.

Usage: CheckCoreBoundary.py [repository root]. Exits 1 on a violation.
"""

import os
import re
import sys

# Directories of hosts, relative to the repository root.
HOST_DIRECTORIES = [
    "Source/ui_android",
    "Source/ui_ios",
    "Source/ui_js",
    "Source/ui_libretro",
    "Source/ui_qt",
    "Source/ui_shared",
    "tools/AutoTest",
    "tools/Benchmark",
]

# Inside the host directories, these may use the machine.
EXCEPTIONS = [
    "Source/ui_qt/DebugSupport",
]

SOURCE_EXTENSIONS = (".c", ".cpp", ".h", ".hpp", ".m", ".mm")

FORBIDDEN_INCLUDE = re.compile(r'^\s*#\s*(include|import)\s*"(?:\.\./)*(PS2VM\.h|ee/[^"]*|iop/[^"]*)"')


def is_exception(relative_path):
    return any(relative_path == exception or relative_path.startswith(exception + "/") for exception in EXCEPTIONS)


def check(root):
    violations = []
    for host_directory in HOST_DIRECTORIES:
        for directory, subdirectories, files in os.walk(os.path.join(root, host_directory)):
            relative_directory = os.path.relpath(directory, root).replace(os.sep, "/")
            if is_exception(relative_directory):
                subdirectories[:] = []
                continue
            for file_name in files:
                if not file_name.endswith(SOURCE_EXTENSIONS):
                    continue
                path = os.path.join(directory, file_name)
                with open(path, encoding="utf-8", errors="replace") as source:
                    for line_number, line in enumerate(source, 1):
                        match = FORBIDDEN_INCLUDE.match(line)
                        if match:
                            violations.append("%s/%s:%d: includes \"%s\"" % (relative_directory, file_name, line_number, match.group(2)))
    return violations


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
    violations = check(root)
    for violation in violations:
        print(violation)
    if violations:
        print("Hosts must use Play::CCore (Source/core/Core.h), not the machine's internals.")
        return 1
    print("Core boundary: no host includes the machine's internals.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
