# Renderers

Play has two renderers (GS handlers). The Qt frontend's setting is `video.gshandler`.

- **Vulkan**, the default on desktop and Android, and on Apple platforms
  through MoltenVK. It draws GS memory as the console does, pixel by pixel
  in its shaders, so blending, masks, depth and alpha tests follow the GS's
  rules. Asynchronous readback and the pipeline cache are Vulkan only.
- **OpenGL** (OpenGL 3.2, or OpenGL ES 3.0 and WebGL 2), for the web build
  and devices without Vulkan. It draws with the GPU's fixed-function
  blending, depth test and colour mask, which can't do everything the GS
  does. The gaps are listed below.

Both use the same presentation: the viewport (`GsViewport`) and the
post-processing shader (`GsPostProcess`).

## In libretro

The core has both renderers. By default it uses the one the frontend prefers;
the `play_renderer` option can force one. If the frontend can't, the core uses
the other. On Apple platforms it has only OpenGL.

With Vulkan, the core draws with the frontend's device. The frontend lets the
core create it (the context negotiation interface), so it has the features the
faster draw path needs; on a device the frontend made itself, the core uses
the basic path. The frontend samples each picture from the core's image,
without a copy. `CGSH_Vulkan::HOST_DEVICE` is what a host passes to share a
device. When the context goes away, the core keeps a copy of GS memory and
puts it on the next device.

`LibretroTest` (`tools/LibretroTest`) is a small Vulkan frontend that checks
the options, the pictures, save states, a lost context and loading another
game.

## How the renderers are compared

GS memory can't be compared between them: OpenGL keeps what it draws in its
own frame buffers and doesn't write it back. The displayed picture can.

The `RendererConformance` test (`tools/Benchmark/CheckRendererConformance.py`)
draws `tests/bench/gs_scenes.elf` with both renderers and compares the
displayed pictures. Every pixel must match within 3 a channel, except in the
areas the known gaps below cover. Those areas are named in the test, and it
reports how many pixels differ in each. The scenes cover these features:

- Gouraud shading, depth test and blending;
- points and lines;
- nearest and bilinear texturing, modulate and decal, and repeat;
- 8 bit textures through a CLUT;
- the alpha test with each fail method;
- fog, the frame buffer mask, scissoring, destination alpha and FBA;
- mipmaps;
- textures read from the frame buffer;
- local copies and 24 bit views of a 32 bit buffer.

Two programs check pixels against what the GS would store, by reading them
back to EE memory. They exit at the first wrong one, and
`playbench --console` shows which it was:

- `tests/bench/gs_edges.elf`, on both renderers: bilinear filtering at the
  edges of a clamped texture (32 bit, and 8 bit through a CLUT), in each
  mipmap level and with each way to wrap; dithering; and reading back
  `PSMCT16` and `PSMCT16S` frame buffers, and buffers next to one another; and
  textures drawn at their own size, which must come out unchanged. The
  web version's end-to-end test runs it too: the screen is green if it passes.
- `tests/bench/gs_exact.elf`, on both renderers: the texture function's product
  and blending to the last bit. OpenGL only gets blending right where shaders
  can read the frame buffer.

## Known gaps in OpenGL

| Feature | What OpenGL does | Why |
|---|---|---|
| Blending with `COLCLAMP` off | Clamps the result to 0–255 instead of wrapping it, except on devices that let shaders read the frame buffer. | Fixed-function blending always clamps. |
| `FBMSK` bits within a channel | Masks the whole channel if any of its bits is masked. | `glColorMask` works per channel. Masking bits needs the destination in the shader, which GLES and WebGL don't have. |
| Dithering (`DTHE`, `DIMX`) of blended draws | Ignores it. Draws without blending are dithered. | It comes after blending, which the GPU does, except on devices that let shaders read the frame buffer. OpenGL's frame buffers have 8 bits a channel, so little is lost. |
| Alpha, on OpenGL ES and WebGL | Stores it doubled, up to 255. Destination alpha tests, readback and textures read from a frame buffer see that value. | Blending needs alpha doubled, and OpenGL ES has only one output for both. 0 and 255 are right. |
| Rounding of blended draws | A colour can be off by one, except on devices that let shaders read the frame buffer. In 16 bit frame buffers, the error can grow with each draw. | The GS drops the fraction, the GPU rounds. OpenGL's frame buffers also keep 8 bits a channel where the GS keeps 5. |
| Lines | Draws an extra pixel where a line steps across rows. | The GPU's line rule (diamond exit) differs from the GS's. |

In both renderers, filters that mix two mipmap levels (`TEX1` `MMIN` 3 and 5)
read only one: the lower of the two, which is the larger picture.

### Not compared: no single right answer

A sprite textured from the frame buffer it draws to, where it overlaps its
own source, gives no one answer on the console. What it reads depends on the
GS texture cache. Vulkan reads the frame buffer as it was before the sprite.
OpenGL reads it while drawing it, so the sprite repeats. On the web it reads a
copy, as Vulkan does.

## OpenGL's memory

- **Frame and depth buffers** are only as tall as what was drawn, displayed or
  sampled in them. They grow when needed, and keep their contents. Once a second,
  if they take more than 768 MB (256 MB on GLES and the web), the ones unused for
  the longest are written back to GS memory and freed. They lose their higher
  resolution then, not their picture.
- **Textures** may take 256 MB, and go away after 600 frames without use.
- A change of resolution writes frame buffers back first, so what's on the
  screen stays.

## On the web

WebGL refuses two things that OpenGL allows, and draws nothing: copying within
one frame buffer, and drawing with a texture of the frame buffer that's being
drawn to. The renderer goes through a copy there. The browser test checks both
with `gs_scenes.elf`.

WebGL also has no texture swizzles, so the alpha of a frame buffer can't be used
as an 8 bit texture (`PSMT8H`, which *Yakuza* does).

## OpenGL fixes found by the comparison

- **Local copies and the scissor.** The scissor area cut off copies within GS
  memory. It only applies to drawing.
- **Half-pixel offset.** The GS samples coverage and attributes at a pixel's
  integer position, and OpenGL at its centre. Vulkan shifted its geometry by
  half a pixel to match, OpenGL didn't. So every textured primitive sampled
  half a pixel off, and triangle edges differed. OpenGL now applies the same
  shift in its projection.
- **Alpha test fail method.** The shader key's fail method sits above bit 31.
  The comparison that decided whether the shader changed looked only at the
  low 32 bits. A primitive whose only change was the fail method kept the
  previous shader.
- **Local copies.** A copy between two frame buffers the renderer knew copied
  the whole buffer to the top-left corner, ignoring `TRXPOS` and `TRXREG`. A
  copy within one buffer changed nothing. Only the given rectangle is copied
  now, through a temporary texture when source and destination overlap.
