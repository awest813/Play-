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

# A save, as in every seed of fuzz_save. SeedCheck.cpp has the same.
SAVE_NAME = b"BASEED-00001SAVE"


def make_save_files():
    title = "シード　セーブ".encode("shift_jis")
    icon = b"PS2D" + struct.pack("<HH", 0, 8) + bytes(184)
    icon += title.ljust(0x44, b"\0")
    icon += b"icon.icn".ljust(0x40, b"\0") * 3
    return [
        (b"icon.sys", icon.ljust(964, b"\0")),
        (b"icon.icn", bytes((i * 5) & 0xFF for i in range(100))),
        # Exactly one cluster: nothing has to be added after it.
        (b"DATA.BIN", bytes((i * 7) & 0xFF for i in range(1024))),
    ]


def make_card_entry(mode, length, cluster, name):
    """A directory entry of a memory card."""
    date = struct.pack("<BBBBBBH", 0, 1, 2, 3, 4, 5, 2006)
    entry = struct.pack("<HHI8sII8sI28x", mode, 0, length, date, cluster, 0, date, 0)
    return (entry + name).ljust(0x200, b"\0")


def pad(data, size, filler=b"\0"):
    return data + filler * (-len(data) % size)


def make_psu():
    files = make_save_files()
    data = make_card_entry(0x8427, len(files) + 2, 0, SAVE_NAME)
    data += make_card_entry(0x8427, 0, 0, b".")
    data += make_card_entry(0x8427, 0, 0, b"..")
    for name, contents in files:
        data += make_card_entry(0x8497, len(contents), 0, name) + pad(contents, 0x400)
    return data


def make_sps():
    files = make_save_files()

    def descriptor(name, length, attributes):
        return struct.pack("<H64sI8xI", 0x62, name, length, attributes).ljust(0x62, b"\0")

    entries = descriptor(SAVE_NAME, len(files) + 2, 0x2184)
    for name, contents in files:
        entries += descriptor(name, len(contents), 0x1184) + contents
    data = struct.pack("<I", 0x0D) + b"SharkPortSave" + bytes(4)
    for text in (b"Seed", b"2006-05-04", b""):
        data += struct.pack("<I", len(text)) + text
    return data + struct.pack("<I", len(entries)) + entries + bytes(4)


def compress_lzari(data):
    """Haruhiko Okumura's LZARI, without its matches: only the arithmetic coder."""
    char_count = 256 - 2 + 60
    q1, q2, q3 = 1 << 15, 2 << 15, 3 << 15
    char_to_sym = [i + 1 for i in range(char_count)]
    sym_to_char = [0] + list(range(char_count))
    frequencies = [0] + [1] * char_count
    totals = [char_count - i for i in range(char_count + 1)]
    low, high, shifts = 0, 4 << 15, 0
    bits = []

    def put(bit):
        nonlocal shifts
        bits.extend([bit] + [1 - bit] * shifts)
        shifts = 0

    for char in data:
        symbol = char_to_sym[char]
        span = high - low
        high = low + span * totals[symbol - 1] // totals[0]
        low += span * totals[symbol] // totals[0]
        while True:
            if high <= q2:
                put(0)
            elif low >= q2:
                put(1)
                low -= q2
                high -= q2
            elif low >= q1 and high <= q3:
                shifts += 1
                low -= q1
                high -= q1
            else:
                break
            low *= 2
            high *= 2
        if totals[0] >= q1 - 1:
            total = 0
            for i in range(char_count, 0, -1):
                totals[i] = total
                frequencies[i] = (frequencies[i] + 1) >> 1
                total += frequencies[i]
            totals[0] = total
        first = symbol
        while frequencies[first] == frequencies[first - 1]:
            first -= 1
        if first < symbol:
            a, b = sym_to_char[first], sym_to_char[symbol]
            sym_to_char[first], sym_to_char[symbol] = b, a
            char_to_sym[a], char_to_sym[b] = symbol, first
        frequencies[first] += 1
        for i in range(first):
            totals[i] += 1
    shifts += 1
    put(0 if low < q1 else 1)
    bits += [0] * (7 + -(len(bits) + 7) % 8)
    return bytes(sum(bit << (7 - i) for i, bit in enumerate(bits[at:at + 8])) for at in range(0, len(bits), 8))


def make_max():
    contents = b""
    for name, data in make_save_files():
        if contents:
            contents += bytes(-(len(contents) + 8) % 16)
        contents += struct.pack("<I32s", len(data), name) + data
    compressed = struct.pack("<I", len(contents)) + compress_lzari(contents)
    return struct.pack("<12sI32s32sII", b"Ps2PowerSave", 0, SAVE_NAME, b"Seed",
                       len(compressed), len(make_save_files())) + compressed


def make_memory_card(has_spare):
    """A very small card with the save, and one that was deleted from it."""
    cluster_count, first_free = 32, 16
    end = 0xFFFFFFFF
    table = []
    clusters = []

    def add(data):
        first = len(clusters)
        data = pad(data, 0x400)
        for at in range(0, len(data), 0x400):
            clusters.append(data[at:at + 0x400])
            table.append(0x80000000 | len(clusters))
        table[-1] = end
        return first

    root_size = 4
    add(bytes(root_size * 0x200))
    files = make_save_files()
    save = add(bytes((len(files) + 2) * 0x200))
    entries = make_card_entry(0x8427, 0, 0, b".") + make_card_entry(0x8427, 0, 0, b"..")
    for name, contents in files:
        entries += make_card_entry(0x8497, len(contents), add(contents), name)
    for i, at in enumerate(range(0, len(entries), 0x400)):
        clusters[save + i] = pad(entries[at:at + 0x400], 0x400)
    root = make_card_entry(0x8427, root_size, 0, b".") + make_card_entry(0x8427, 0, 0, b"..")
    root += make_card_entry(0x8427, len(files) + 2, save, SAVE_NAME)
    root += make_card_entry(0x0427, 3, 0x1234, b"DELETED")
    clusters[0], clusters[1] = root[:0x400], root[0x400:]

    header = b"Sony PS2 Memory Card Format 1.2.0.0".ljust(40, b"\0")
    header += struct.pack("<HHHHIIIIII8x", 0x200, 2, 16, 0xFF00, cluster_count, first_free, first_free, 0, 0, 0)
    header += struct.pack("<32I", 8, *([0] * 31)) + b"\xFF" * 128 + bytes([2, 0x2B if has_spare else 0x2A, 0, 0])
    card = {
        0: header.ljust(0x400, b"\xFF"),
        8: pad(struct.pack("<I", 9), 0x400, b"\xFF"),
        9: pad(struct.pack("<%dI" % len(table), *table), 0x400, b"\xFF"),
    }
    card.update((first_free + i, data) for i, data in enumerate(clusters))
    data = b"".join(card.get(i, b"\xFF" * 0x400) for i in range(cluster_count))
    if has_spare:
        # Error correction, which Play doesn't look at, and four zeros
        data = b"".join(data[at:at + 0x200] + bytes([0x55] * 12 + [0] * 4) for at in range(0, len(data), 0x200))
    return data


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
        for name, data in (("seed.psu", make_psu()), ("seed.sps", make_sps()), ("seed.max", make_max()),
                           ("seed.ps2", make_memory_card(False)), ("seed-spare.ps2", make_memory_card(True))):
            write(os.path.join(corpus_root, "save", name), data)
        for source in ELF_SEEDS:
            with open(source, "rb") as elf_file:
                write(os.path.join(corpus_root, "elf", "seed-" + os.path.basename(source)), elf_file.read())
    finally:
        shutil.rmtree(work_dir)
    print("Seeds written under %s." % corpus_root)


if __name__ == "__main__":
    main()
