#!/usr/bin/env python3
"""Builds the benchmark programs in tests/bench/src into tests/bench/*.elf.

The ELFs are committed, so building and running the benchmarks needs no MIPS
toolchain. To rebuild them, install a MIPS cross-compiler that knows the R5900
(Debian/Ubuntu: gcc-mipsel-linux-gnu) and run this script. Name programs to
build only those (Build.py gs_scenes).
"""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "src")
PROGRAMS = ["ee_int", "ee_fpu", "vu0_macro", "gif_path3", "vu1_xform", "gs_scenes", "gs_readback", "gs_edges", "gs_exact", "pad_view", "card_save", "multitap_view"]
CFLAGS = [
	"-march=r5900", "-mabi=32", "-mhard-float", "-msingle-float",
	"-O2", "-ffreestanding", "-fno-pic", "-mno-abicalls", "-G0",
	"-fno-builtin", "-Wall", "-Wextra", "-Werror",
]

def run(cmd):
	subprocess.run(cmd, check=True)

def main():
	prefix = os.environ.get("CROSS_PREFIX", "mipsel-linux-gnu-")
	cc = prefix + "gcc"
	with tempfile.TemporaryDirectory() as tmp:
		run([sys.executable, os.path.join(HERE, "MakeVu1Microcode.py"), os.path.join(tmp, "vu1_microcode.h")])
		crt0 = os.path.join(tmp, "crt0.o")
		run([cc] + CFLAGS + ["-c", os.path.join(SRC, "crt0.S"), "-o", crt0])
		for name in (sys.argv[1:] or PROGRAMS):
			if name not in PROGRAMS:
				sys.exit("unknown program: %s" % name)
			obj = os.path.join(tmp, name + ".o")
			elf = os.path.join(HERE, name + ".elf")
			run([cc] + CFLAGS + ["-I", tmp, "-c", os.path.join(SRC, name + ".c"), "-o", obj])
			run([cc, "-nostdlib", "-static", "-no-pie", "-Wl,--build-id=none", "-Wl,-n",
			     "-T", os.path.join(SRC, "link.ld"), crt0, obj, "-lgcc", "-o", elf])
			run([prefix + "strip", "--strip-all", elf])
			undefined = subprocess.run([prefix + "nm", "-u", obj], check=True,
			                           capture_output=True, text=True).stdout.split()
			undefined = [s for s in undefined if s != "U"]
			if undefined:
				sys.exit("%s: undefined symbols: %s" % (name, " ".join(undefined)))
			print("built", os.path.relpath(elf))

if __name__ == "__main__":
	main()
