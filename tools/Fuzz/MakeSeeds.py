#!/usr/bin/env python3
"""Regenerates the seed inputs in tests/fuzz/<target>/seed-*.

Seeds are small, valid files that give the fuzzer a starting point inside each
format. Needs genisoimage and chdman (Debian/Ubuntu: genisoimage, mame-tools).

Run from the repository root: python3 tools/Fuzz/MakeSeeds.py [corpus_root]   (default: tests/fuzz)
"""

import bz2
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

SECTOR_SIZE = 2048

SYSTEM_CNF = b"BOOT2 = cdrom0:\\SLUS_123.45;1\r\nVER = 1.00\r\nVMODE = NTSC\r\n"


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as output:
        output.write(data)


def make_iso(work_dir):
    """A tiny ISO9660 image with SYSTEM.CNF, an executable and DATA/FILE.BIN."""
    root = os.path.join(work_dir, "iso")
    os.makedirs(os.path.join(root, "DATA"))
    write(os.path.join(root, "SYSTEM.CNF"), SYSTEM_CNF)
    write(os.path.join(root, "SLUS_123.45"), b"\x7fELF" + bytes(60))
    # Deterministic, mildly compressible contents.
    write(os.path.join(root, "DATA", "FILE.BIN"), bytes((i * 7) & 0xFF for i in range(3000)))
    # Fixed timestamps, so the image is the same on every run.
    for directory, _, files in os.walk(root):
        for name in files:
            os.utime(os.path.join(directory, name), (946684800, 946684800))
        os.utime(directory, (946684800, 946684800))
    iso_path = os.path.join(work_dir, "image.iso")
    subprocess.run(
        ["genisoimage", "-quiet", "-iso-level", "1", "-V", "SEEDDISC",
         "-sysid", "PLAYSTATION", "-o", iso_path, root],
        check=True,
        env=dict(os.environ, SOURCE_DATE_EPOCH="0"),
    )
    with open(iso_path, "rb") as iso_file:
        data = bytearray(iso_file.read())
    # genisoimage stamps the primary volume descriptor (sector 16) with the current
    # time: overwrite its creation, modification, expiration and effective dates.
    pvd = 16 * SECTOR_SIZE
    for offset in (813, 830, 847, 864):
        data[pvd + offset:pvd + offset + 17] = b"2000010100000000\0"
    data = bytes(data)
    # genisoimage pads the image; drop the trailing all-zero sectors.
    sectors = len(data) // SECTOR_SIZE
    while sectors > 0 and not data[(sectors - 1) * SECTOR_SIZE:sectors * SECTOR_SIZE].strip(b"\0"):
        sectors -= 1
    return data[:sectors * SECTOR_SIZE]


def make_cso(iso, frame_size=SECTOR_SIZE):
    """CISO v1: header, frame index (high bit = stored uncompressed), raw-deflate frames."""
    frame_count = (len(iso) + frame_size - 1) // frame_size
    header = b"CISO" + struct.pack("<IQIBB2x", 0x18, len(iso), frame_size, 1, 0)
    index_size = (frame_count + 1) * 4
    position = len(header) + index_size
    index = []
    frames = []
    for i in range(frame_count):
        frame = iso[i * frame_size:(i + 1) * frame_size].ljust(frame_size, b"\0")
        compressor = zlib.compressobj(9, zlib.DEFLATED, -15)
        compressed = compressor.compress(frame) + compressor.flush()
        if len(compressed) < len(frame):
            index.append(position)
            frames.append(compressed)
        else:
            index.append(position | 0x80000000)
            frames.append(frame)
        position += len(frames[-1])
    index.append(position)
    return header + struct.pack("<%dI" % len(index), *index) + b"".join(frames)


def make_isz(iso, block_size=4 * SECTOR_SIZE):
    """ISZ with an obfuscated 3-byte block table using zero, data, zlib and bzip2 blocks."""
    ADI_ZERO, ADI_DATA, ADI_ZLIB, ADI_BZ2 = 0, 1, 2, 3
    block_count = (len(iso) + block_size - 1) // block_size
    header_size = 48
    table_offset = header_size
    data_offset = table_offset + block_count * 3
    table = bytearray()
    blocks = []
    for i in range(block_count):
        block = iso[i * block_size:(i + 1) * block_size].ljust(block_size, b"\0")
        if not block.strip(b"\0"):
            storage, payload, size = ADI_ZERO, b"", block_size
        elif i % 3 == 0:
            storage, payload = ADI_BZ2, bz2.compress(block)
            size = len(payload)
        elif i % 3 == 1:
            storage, payload = ADI_ZLIB, zlib.compress(block)
            size = len(payload)
        else:
            storage, payload, size = ADI_DATA, block, block_size
        value = size | (storage << 22)
        table += struct.pack("<I", value)[:3]
        blocks.append(payload)
    key = b"IsZ!"
    table = bytes(b ^ (~key[i & 3] & 0xFF) for i, b in enumerate(table))
    header = b"IsZ!" + struct.pack(
        "<BbIHIbqIIBbIIIb",
        header_size, 1, 0x12345678,
        SECTOR_SIZE, len(iso) // SECTOR_SIZE,
        0,              # hasPassword
        len(iso),       # segmentSize
        block_count, block_size, 3,
        1,              # segmentNumber
        table_offset, 0, data_offset,
        0,
    )
    assert len(header) == header_size
    return header + table + b"".join(blocks)


def make_chd(iso, work_dir):
    """CHD made by chdman: one DVD image and one CD (MODE1/2048) image."""
    iso_path = os.path.join(work_dir, "chd_source.iso")
    write(iso_path, iso)
    results = {}
    dvd_path = os.path.join(work_dir, "dvd.chd")
    subprocess.run(["chdman", "createdvd", "-f", "-i", iso_path, "-o", dvd_path, "-c", "zlib"],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    with open(dvd_path, "rb") as chd_file:
        results["seed-dvd.chd"] = chd_file.read()
    cue_path = os.path.join(work_dir, "cd.cue")
    write(cue_path, b'FILE "chd_source.iso" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n')
    cd_path = os.path.join(work_dir, "cd.chd")
    subprocess.run(["chdman", "createcd", "-f", "-i", cue_path, "-o", cd_path, "-c", "cdzl"],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    with open(cd_path, "rb") as chd_file:
        results["seed-cd.chd"] = chd_file.read()
    return results


def make_mds(dual_layer):
    """MDS header for a DVD, followed by the disc structures the parser reads."""
    disc_structures_offset = 88
    header = bytearray(88)
    header[0:16] = b"MEDIA DESCRIPTOR"
    header[16:18] = b"\x01\x05"
    struct.pack_into("<H", header, 18, 0x10)  # DVD
    struct.pack_into("<H", header, 20, 1)     # sessions
    struct.pack_into("<I", header, 64, disc_structures_offset)
    copyright_info = bytes(4)
    manufacturing_info = bytes(2048)
    physical = bytearray(2048)
    physical[0] = 0x01
    physical[2] = 0x21 if dual_layer else 0x01  # numberOfLayers bits (1 = two layers)
    physical[4:8] = struct.pack(">I", 0x030000)
    physical[8:12] = struct.pack(">I", 0x1FFFFF)
    return bytes(header) + copyright_info + manufacturing_info + bytes(physical)


# Small IOP modules (.irx files are ELF) from the ps2autotests corpus.
ELF_SEEDS = [
    os.path.join("tests", "ps2autotests", "tests", "cpu", "iop", "hilodelay.irx"),
    os.path.join("tests", "ps2autotests", "tests", "kernel", "iop", "interrupt", "release.irx"),
]

CUE_SHEETS = {
    "seed-single.cue": b'FILE "game.bin" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n',
    "seed-multi.cue": (
        b'FILE "game (Track 1).bin" BINARY\n'
        b'  TRACK 01 MODE2/2352\n'
        b'    INDEX 01 00:00:00\n'
        b'FILE "game (Track 2).bin" BINARY\n'
        b'  TRACK 02 AUDIO\n'
        b'    INDEX 00 00:00:00\n'
        b'    INDEX 01 00:02:00\n'
    ),
}


def main():
    corpus_root = sys.argv[1] if len(sys.argv) > 1 else os.path.join("tests", "fuzz")
    work_dir = tempfile.mkdtemp()
    try:
        iso = make_iso(work_dir)
        write(os.path.join(corpus_root, "opticalmedia", "seed.iso"), iso)
        write(os.path.join(corpus_root, "cso", "seed.cso"), make_cso(iso))
        write(os.path.join(corpus_root, "isz", "seed.isz"), make_isz(iso))
        for name, data in make_chd(iso, work_dir).items():
            write(os.path.join(corpus_root, "chd", name), data)
        write(os.path.join(corpus_root, "mds", "seed-single-layer.mds"), make_mds(False))
        write(os.path.join(corpus_root, "mds", "seed-dual-layer.mds"), make_mds(True))
        for name, data in CUE_SHEETS.items():
            write(os.path.join(corpus_root, "cuesheet", name), data)
        for source in ELF_SEEDS:
            with open(source, "rb") as elf_file:
                write(os.path.join(corpus_root, "elf", "seed-" + os.path.basename(source)), elf_file.read())
    finally:
        shutil.rmtree(work_dir)
    print("Seeds written under %s." % corpus_root)


if __name__ == "__main__":
    main()
