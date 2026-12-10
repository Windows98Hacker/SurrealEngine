# Building SurrealEngine for IBM ThinkPad T23 (NetBSD 11.1, Pentium III-M, S3 SuperSavage IX/C)

This fork adds native support for **NetBSD 11.1 (i386)**, the **Intel Pentium III-M** CPU (SSE1-only, **no SSE2**), and the **S3 SuperSavage IX/C** (16 MB VRAM) graphics chip.

## What This Port Adds

1. **Pentium III-M (i386, SSE1-only) Build Target (`SURREAL_TARGET_PENTIUM3`)**
   - Automatically enabled on NetBSD i386 (`-march=pentium3 -msse -mno-sse2 -mno-sse3 -mstackrealign`).
   - Fixes `SurrealEngine/Precomp.h` so `USE_SSE2` is never enabled without SSE2, while keeping `USE_SSE1` enabled.
   - Disables `SurrealGPU` / Vulkan (`-DSURREAL_ENABLE_VULKAN=OFF`) by default so `glslang` / Vulkan SDK are not required on 32-bit vintage hardware.
   - Disables precompiled headers (`-DSURREAL_ENABLE_PCH=OFF`) by default on NetBSD to avoid GCC `.gch` segfaults under NetBSD PaX ASLR.

2. **Two ThinkPad T23 Renderers**
   - **Fixed-Function OpenGL 1.2/1.3 GLX (`OpenGL1` / `--renderer=opengl1`)** — Designed for S3 SuperSavage hardware / Mesa Amber (`savage_dri`):
     - GLX 1.2+ compatibility context with 16-bit/24-bit visual fallback (`X11DisplayWindow`).
     - 2-TMU single-pass lightmapping via `GL_ARB_multitexture` + `GL_ARB_texture_env_combine` (with automatic 2-pass fallback).
     - Native S3TC/DXT1 (`BC1`) upload when `GL_EXT_texture_compression_s3tc` is present, with CPU DXT1 decompression fallback.
     - 16-bit internal texture formats (`GL_RGB5` / `GL_RGB5_A1` / `GL_RGBA4`) and a 12 MB LRU VRAM budget to stay safely within 16 MB SuperSavage VRAM.
     - Automatic power-of-two texture padding and `GL_MAX_TEXTURE_SIZE` downsampling.
   - **Pentium III SSE1 CPU Software Renderer (`Software` / `--renderer=software`)** — Recommended for stock NetBSD 11.1 (which uses `xf86-video-savage` 2D or `wsfb` without DRI1):
     - Strictly SSE1 (`<xmmintrin.h>`) + scalar — zero SSE2 instructions.
     - Perspective-correct 16-pixel span rasterizer with mipmap selection, diffuse + 2x lightmap modulation, Gouraud shading, alpha-masking, translucency, and software stencil portals.
     - Presents directly to X11 (both **16-bit RGB565** and **24/32-bit TrueColor** visuals) or SDL2.
     - Automatic fallback: if `OpenGL1` context creation fails at launch, SurrealEngine automatically falls back to the CPU Software renderer.

3. **Native NetBSD `/dev/audio` Backend (`NetBSDAudioPlayer`)**
   - Streams 16-bit signed little-endian stereo PCM directly to `/dev/audio` via `<sys/audioio.h>`, requiring no ALSA or OpenAL packages.
   - Uses `sysctl(KERN_PROC_PATHNAME)` for executable path lookup (no `/proc` mount required).
   - Makes D-Bus, Wayland, EGL, GLib/GSettings, Fontconfig, and OpenAL optional in `SurrealWidgets` and `SurrealEngine`, with built-in NetBSD `/usr/X11R7/lib/X11/fonts/TTF` fallbacks.

## Prerequisites on NetBSD 11.1

Install the base X11 sets (`xbase`, `xcomp`, `xfont`, `xserver`) during NetBSD installation, then install CMake and pkgconf (plus optional SDL2 / OpenAL):

```sh
pkgin update
pkgin install cmake pkgconf
# Optional:
# pkgin install SDL2 openal-soft
```

## Building

Run the helper script from the repository root:

```sh
sh ./scripts/build-netbsd-t23.sh
```

Or configure and build manually:

```sh
mkdir -p build-netbsd
cd build-netbsd
cmake -DCMAKE_BUILD_TYPE=Release \
      -DSURREAL_TARGET_PENTIUM3=ON \
      -DSURREAL_ENABLE_VULKAN=OFF \
      ..
make -j2
```

To skip building the editor/debugger tools and save RAM/time on the T23, add `-DSURREAL_BUILD_TOOLS=OFF`.

## ThinkPad T23 Xorg Configuration (`/etc/X11/xorg.conf`)

For 2D acceleration on the S3 SuperSavage IX/C in NetBSD 11.1 (with 16-bit color depth to conserve VRAM and `SWCursor` to avoid hardware cursor glitches with ThinkPad panel scaling):

```text
Section "Device"
    Identifier "SuperSavage"
    Driver     "savage"
    Option     "SWCursor" "true"
EndSection

Section "Screen"
    Identifier   "Screen0"
    Device       "SuperSavage"
    DefaultDepth 16
    SubSection "Display"
        Depth 16
        Modes "1024x768" "800x600" "640x480"
    EndSubSection
EndSection
```

If `savage` fails to initialize on your display mode, change `Driver "savage"` to `Driver "wsfb"`.

## Running

```sh
# Use CPU Software renderer (recommended default on NetBSD 11.1; automatically uses 2x pixel doubling above 640x480 + MIT-SHM):
./SurrealEngine --renderer=software /path/to/UnrealTournament

# Override internal render scale (1 = full native resolution, 2 = 2x pixel-doubled):
./SurrealEngine --renderer=software --scale=1 /path/to/UnrealTournament

# Use OpenGL 1.2/1.3 GLX renderer (automatically falls back to Software if Mesa softpipe/llvmpipe is detected without DRI):
./SurrealEngine --renderer=opengl1 /path/to/UnrealTournament

# Force Mesa software GLX for debugging:
SURREAL_FORCE_GL1=1 ./SurrealEngine --renderer=opengl1 /path/to/UnrealTournament
```
