"""Fails unless a BMP image (24 or 32 bits a pixel) shows gs_scenes.elf: many
colors, and the big green rectangle in the middle of its picture. The app's own
windows have many colors too.

Usage: check_picture.py <image.bmp>
"""
import struct
import sys

MIN_COLORS = 1000
MIN_GREEN = 0.02 # Of the pixels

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
greenCount = 0
for y in range(abs(height)):
	row = offset + y * stride
	for x in range(width):
		pixel = row + x * bytesPerPixel
		color = data[pixel:pixel + 3]
		colors.add(color)
		# Leaves room for the screen's color profile
		if color[0] < 120 and color[1] > 220 and color[2] < 140:
			greenCount += 1
green = greenCount / (width * abs(height))
print("%dx%d, %d colors, %.1f%% green" % (width, abs(height), len(colors), green * 100))
if len(colors) < MIN_COLORS:
	sys.exit("The picture is blank")
if green < MIN_GREEN:
	sys.exit("This isn't the program's picture")
