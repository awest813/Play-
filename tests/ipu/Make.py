#!/usr/bin/env python3
"""Writes the IPU test streams in tests/ipu with ffmpeg.

testsrc_128x96.m1v is an MPEG-1 elementary stream of intra-only pictures made
from ffmpeg's free 'testsrc2' pattern; testsrc_128x96.yuv is ffmpeg's own
decode of it (planar 4:2:0), which the unit tests use as reference output.
Both files are committed, so the tests need no ffmpeg.
"""
import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
NAME = "testsrc_128x96"

def run(args):
	subprocess.run(["ffmpeg", "-loglevel", "error", "-y"] + args, check=True)

def main():
	stream = os.path.join(HERE, NAME + ".m1v")
	run(["-f", "lavfi", "-i", "testsrc2=size=128x96:rate=30", "-frames:v", "2",
	     "-c:v", "mpeg1video", "-g", "1", "-bf", "0", "-q:v", "3",
	     "-bitexact", "-f", "mpeg1video", stream])
	run(["-i", stream, "-f", "rawvideo", "-pix_fmt", "yuv420p", os.path.join(HERE, NAME + ".yuv")])

if __name__ == "__main__":
	main()
