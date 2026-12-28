#!/usr/bin/env python3
"""Draws the app's icon, the triangle of docs/images/logo.png, in every size and
format that the platforms need, and the pictures that contain it.

Needs Pillow. Run it from anywhere: it writes over the files in the repository.
"""
import io
import os
import struct
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# As in the logo, from the middle of the triangle's bounding box
OUTER = [(0, -104.5), (109, 104.5), (-109, 104.5)]
INNER = [(0, -24), (48.5, 67), (-48.5, 67)]
LOGO_WIDTH = 218

BACKGROUND = ((58, 64, 71), (22, 25, 29))
BORDER = (92, 99, 107)
TRIANGLE = ((244, 246, 248), (176, 183, 190))

OVERSAMPLING = 4


def path(name):
	return os.path.join(ROOT, name)


def gradient(size, colors):
	column = Image.new("RGB", (1, size[1]))
	for y in range(size[1]):
		t = y / max(size[1] - 1, 1)
		column.putpixel((0, y), tuple(round(a + (b - a) * t) for a, b in zip(*colors)))
	return column.resize(size)


def triangle(size, part=None):
	"""The triangle's points for an icon of that size. Bigger in small icons."""
	width = size * (part or (0.68 if size <= 32 else 0.6))
	scale = width / LOGO_WIDTH
	# A triangle looks centered when it's a little higher
	middle = (size / 2, size * 0.475)
	return [[(middle[0] + x * scale, middle[1] + y * scale) for x, y in points] for points in (OUTER, INNER)]


def icon(size, rounded=True, margin=0.0, part=None):
	"""margin: transparent space on each side, as a part of the size
	part: the triangle's width, as a part of the size"""
	full = size * OVERSAMPLING
	inside = size - 2 * round(size * margin)
	large = inside * OVERSAMPLING

	picture = gradient((large, large), BACKGROUND).convert("RGBA")
	if rounded:
		radius = large * 0.2
		border = max(large * 0.012, OVERSAMPLING * 0.75)
		frame = Image.new("RGBA", (large, large), BORDER + (255,))
		mask = Image.new("L", (large, large), 0)
		ImageDraw.Draw(mask).rounded_rectangle(
			(border, border, large - 1 - border, large - 1 - border), radius - border, fill=255)
		frame.paste(picture, (0, 0), mask)
		mask = Image.new("L", (large, large), 0)
		ImageDraw.Draw(mask).rounded_rectangle((0, 0, large - 1, large - 1), radius, fill=255)
		frame.putalpha(mask)
		picture = frame

	outer, inner = triangle(inside, part)
	mask = Image.new("L", (large, large), 0)
	draw = ImageDraw.Draw(mask)
	draw.polygon([(x * OVERSAMPLING, y * OVERSAMPLING) for x, y in outer], fill=255)
	draw.polygon([(x * OVERSAMPLING, y * OVERSAMPLING) for x, y in inner], fill=0)
	alpha = picture.getchannel("A")
	picture.paste(gradient((large, large), TRIANGLE), (0, 0), mask)
	picture.putalpha(alpha)

	result = Image.new("RGBA", (full, full), BORDER + (0,))
	offset = (full - large) // 2
	result.paste(picture, (offset, offset))
	return result.resize((size, size), Image.Resampling.BOX)


def save_png(image, name):
	image.save(path(name), optimize=True)


def save_svg(name):
	size = 1024
	outer, inner = triangle(size)
	border = size * 0.012
	shape = " ".join("M" + " L".join("%.1f %.1f" % point for point in points) + " Z" for points in (outer, inner))
	color = lambda value: "#%02x%02x%02x" % value
	with open(path(name), "w", newline="\n") as output:
		output.write(f"""<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 {size} {size}">
	<defs>
		<linearGradient id="background" x1="0" y1="0" x2="0" y2="1">
			<stop offset="0" stop-color="{color(BACKGROUND[0])}" />
			<stop offset="1" stop-color="{color(BACKGROUND[1])}" />
		</linearGradient>
		<linearGradient id="triangle" gradientUnits="userSpaceOnUse" x1="0" y1="0" x2="0" y2="{size}">
			<stop offset="0" stop-color="{color(TRIANGLE[0])}" />
			<stop offset="1" stop-color="{color(TRIANGLE[1])}" />
		</linearGradient>
	</defs>
	<rect x="{border / 2:.2f}" y="{border / 2:.2f}" width="{size - border:.2f}" height="{size - border:.2f}" rx="{size * 0.2 - border / 2:.2f}" fill="url(#background)" stroke="{color(BORDER)}" stroke-width="{border:.2f}" />
	<path d="{shape}" fill="url(#triangle)" fill-rule="evenodd" />
</svg>
""")


def save_ico(name, sizes):
	"""Bitmaps for the small sizes, which some programs need, and PNG for 256"""
	entries = []
	for size in sizes:
		image = icon(size)
		data = io.BytesIO()
		if size >= 256:
			image.save(data, "PNG", optimize=True)
			data = data.getvalue()
		else:
			pixels = image.transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes("raw", "BGRA")
			# Height includes a 1-bit mask, which isn't used with alpha
			mask = bytes(((size + 31) // 32) * 4 * size)
			data = struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, len(pixels) + len(mask), 0, 0, 0, 0)
			data += pixels + mask
		entries.append((size, data))
	offset = 6 + 16 * len(entries)
	with open(path(name), "wb") as output:
		output.write(struct.pack("<HHH", 0, 1, len(entries)))
		for size, data in entries:
			output.write(struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(data), offset))
			offset += len(data)
		for _, data in entries:
			output.write(data)


def save_icns(name):
	# macOS icons have a margin, and their shadow is drawn in it
	margin = 100 / 1024
	types = [("ic11", 32), ("ic12", 64), ("ic07", 128), ("ic13", 256), ("ic08", 256), ("ic14", 512), ("ic09", 512), ("ic10", 1024)]
	chunks = b""
	for kind, size in types:
		data = io.BytesIO()
		icon(size, margin=margin).save(data, "PNG", optimize=True)
		chunks += kind.encode() + struct.pack(">I", len(data.getvalue()) + 8) + data.getvalue()
	with open(path(name), "wb") as output:
		output.write(b"icns" + struct.pack(">I", len(chunks) + 8) + chunks)


def logo(width, color=None):
	image = Image.open(path("docs/images/logo.png")).convert("RGBA")
	image = image.crop(image.getbbox())
	image = image.resize((width, round(image.height * width / image.width)), Image.Resampling.LANCZOS)
	if color:
		tinted = Image.new("RGBA", image.size, color + (0,))
		tinted.putalpha(image.getchannel("A"))
		return tinted
	return image


def save_banner(name, size, rounded):
	image = gradient(size, BACKGROUND).convert("RGBA")
	text = logo(round(size[0] * 0.72), (225, 229, 233))
	image.alpha_composite(text, ((size[0] - text.width) // 2, (size[1] - text.height) // 2))
	if rounded:
		large = tuple(side * OVERSAMPLING for side in size)
		mask = Image.new("L", large, 0)
		ImageDraw.Draw(mask).rounded_rectangle((0, 0, large[0] - 1, large[1] - 1), 20 * OVERSAMPLING, fill=255)
		image.putalpha(mask.resize(size, Image.Resampling.BOX))
	save_png(image, name)


def save_boxart(name):
	"""Shown for games without a cover"""
	image = Image.new("RGBA", (245, 368), (128, 128, 128, 255))
	picture = icon(186)
	image.alpha_composite(picture, ((image.width - picture.width) // 2, (image.height - picture.height) // 2))
	save_png(image, name)


def main():
	save_svg("icons/icon.svg")
	save_png(icon(1024), "icons/icon_base.png")
	save_png(icon(512), "icons/icon_base_512x512.png")

	save_png(icon(192), "Source/ui_qt/Qt_ui/assets/app_icon.png")
	save_ico("Source/ui_qt/win32/Resources/play.ico", [16, 24, 32, 48, 64, 256])
	save_icns("Source/ui_qt/macos/AppIcon.icns")
	# iOS rounds the corners itself, and doesn't take transparency
	save_png(icon(120, rounded=False).convert("RGB"), "Source/ui_ios/Resources/icon@2x.png")
	save_ico("js/play_browser/public/favicon.ico", [16, 32, 48])
	save_png(icon(192), "js/play_browser/public/icon-192.png")
	save_png(icon(512), "js/play_browser/public/icon-512.png")
	# Android cuts this one into any shape, and keeps the middle circle (80%)
	save_png(icon(512, rounded=False, part=0.48).convert("RGB"), "js/play_browser/public/icon-maskable-512.png")
	# As on iOS
	save_png(icon(180, rounded=False).convert("RGB"), "js/play_browser/public/icon-180.png")

	for density, size in (("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192)):
		save_png(icon(size), f"build_android/src/main/res/drawable-{density}/ic_launcher.png")
	save_banner("build_android/src/main/res/drawable/ic_banner.png", (320, 180), rounded=False)
	save_banner("build_android/src/main/res/drawable/ic_logo.png", (320, 180), rounded=True)

	for directory in ("Source/ui_qt/Qt_ui/assets", "Source/ui_ios/Resources", "build_android/src/main/res/drawable"):
		save_boxart(directory + "/boxart.png")


if __name__ == "__main__":
	main()
