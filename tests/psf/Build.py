#!/usr/bin/env python3
"""Builds tone.zip, an archive with a PSF file that the PSF players can open.

The archive is committed, so testing with it needs no MIPS toolchain. To rebuild
it, install a MIPS cross-compiler (Debian/Ubuntu: gcc-mipsel-linux-gnu) and run
this script.
"""
import os
import struct
import subprocess
import tempfile
import zipfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "src")
TEXT_ADDRESS = 0x80010000
TAGS = {"title": "Tone", "artist": "Play!", "game": "Tests"}

def main():
	prefix = os.environ.get("CROSS_PREFIX", "mipsel-linux-gnu-")
	with tempfile.TemporaryDirectory() as tmp:
		elf = os.path.join(tmp, "tone.elf")
		text = os.path.join(tmp, "tone.bin")
		subprocess.run([
			prefix + "gcc", "-march=r3000", "-mabi=32", "-msoft-float", "-O2",
			"-ffreestanding", "-fno-builtin", "-fno-pic", "-mno-abicalls", "-G0",
			"-Wall", "-Wextra", "-Werror", "-nostdlib", "-static", "-no-pie",
			"-Wl,--build-id=none", "-T", os.path.join(SRC, "link.ld"),
			os.path.join(SRC, "crt0.S"), os.path.join(SRC, "tone.c"), "-o", elf], check=True)
		subprocess.run([prefix + "objcopy", "-O", "binary", elf, text], check=True)
		with open(text, "rb") as file:
			program = file.read()

	# _start is the first thing in the program
	header = bytearray(0x800)
	header[0:8] = b"PS-X EXE"
	struct.pack_into("<4I", header, 0x10, TEXT_ADDRESS, 0, TEXT_ADDRESS, len(program))
	struct.pack_into("<I", header, 0x30, 0x801FFF00)
	packed = zlib.compress(bytes(header) + program, 9)
	psf = b"PSF\x01" + struct.pack("<3I", 0, len(packed), zlib.crc32(packed)) + packed
	psf += b"[TAG]" + "".join("%s=%s\n" % tag for tag in TAGS.items()).encode()

	path = os.path.join(HERE, "tone.zip")
	with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
		archive.writestr(zipfile.ZipInfo("tone.psf", (2026, 1, 1, 0, 0, 0)), psf)
	print("built", os.path.relpath(path))

if __name__ == "__main__":
	main()
