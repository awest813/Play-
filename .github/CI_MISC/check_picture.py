"""Fails if a BMP image (24 or 32 bits a pixel) is blank or nearly so.

Usage: check_picture.py <image.bmp>
"""
import struct
import sys

MIN_COLORS = 1000

with open(sys.argv[1], "rb") as f:
	data = f.read()
if data[0:2] != b"BM":
	sys.exit("Not a BMP file")
offset = struct.unpack_from("<I", data, 10)[0]
width, height = struct.unpack_from("<ii", data, 18)
bytesPerPixel = struct.unpack_from("<H", data, 28)[0] // 8
if bytesPerPixel not in (3, 4):
	sys.exit("Unexpected pixel format")
stride = (width * bytesPerPixel + 3) & ~3
colors = set()
for y in range(abs(height)):
	row = offset + y * stride
	for x in range(width):
		pixel = row + x * bytesPerPixel
		colors.add(data[pixel:pixel + 3])
print("%dx%d, %d colors" % (width, abs(height), len(colors)))
if len(colors) < MIN_COLORS:
	sys.exit("The picture is blank")
