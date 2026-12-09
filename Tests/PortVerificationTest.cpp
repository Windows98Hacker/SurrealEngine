
#include "Precomp.h"
#include "RenderDevice/Software/SoftRenderDevice.h"
#include "RenderDevice/OpenGL1/GL1TextureManager.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef SURREAL_EXPECT_P3_NO_SSE2
static_assert(sizeof(void*) == 4, "Pentium III-M target must be 32-bit x86");
#ifdef USE_SSE2
#error "USE_SSE2 must NOT be defined on Pentium III-M (SSE1-only) build!"
#endif
#ifndef USE_SSE1
#error "USE_SSE1 should be defined when /arch:SSE or -msse is active!"
#endif
#endif

static int gFailures = 0;

static void Check(bool cond, const char* msg)
{
	if (!cond)
	{
		std::fprintf(stderr, "[FAIL] %s\n", msg);
		gFailures++;
	}
	else
	{
		std::printf("[PASS] %s\n", msg);
	}
}

static void TestGL1TextureHelpers()
{
	Check(GL1TextureManager::NextPowerOfTwo(1) == 1, "NextPowerOfTwo(1) == 1");
	Check(GL1TextureManager::NextPowerOfTwo(13) == 16, "NextPowerOfTwo(13) == 16");
	Check(GL1TextureManager::NextPowerOfTwo(256) == 256, "NextPowerOfTwo(256) == 256");

	// Test P8 masked & unmasked expansion to RGBA8
	TextureColor palette[256] = {};
	palette[0] = TextureColor(10, 20, 30, 255);
	palette[1] = TextureColor(200, 100, 50, 255);
	uint8_t p8Pixels[4] = { 0, 1, 0, 1 };
	TextureColor outRGBA[4] = {};

	GL1TextureManager::ExpandP8ToRGBA8(p8Pixels, 2, 2, 2, palette, true, outRGBA);
	Check(outRGBA[0].A == 0 && outRGBA[1].R == 200 && outRGBA[1].G == 100 && outRGBA[1].B == 50 && outRGBA[1].A == 255,
		"ExpandP8ToRGBA8 masked preserves transparent index 0 and opaque index 1");

	GL1TextureManager::ExpandP8ToRGBA8(p8Pixels, 2, 2, 2, palette, false, outRGBA);
	Check(outRGBA[0].R == 10 && outRGBA[0].G == 20 && outRGBA[0].B == 30 && outRGBA[0].A == 255,
		"ExpandP8ToRGBA8 unmasked uses palette[0] with alpha 255");

	// Test BGRA8_LM -> RGBA8 2x conversion
	TextureColor lmSrc(64, 32, 16, 127); // Raw bytes: B=64, G=32, R=16, A=127
	TextureColor lmDst;
	GL1TextureManager::ConvertBGRA8LMToRGBA8(&lmSrc, 1, 1, 1, &lmDst);
	Check(lmDst.R == 32 && lmDst.G == 64 && lmDst.B == 128 && lmDst.A == 254,
		"ConvertBGRA8LMToRGBA8 swaps B<->R and doubles values");

	// Test BC1 4-color opaque block (c0 = 0xF800 pure red, c1 = 0x001F pure blue, indices: 0,1,2,3...)
	uint8_t bc1Opaque[8] = { 0x00, 0xF8, 0x1F, 0x00, 0xE4, 0xE4, 0xE4, 0xE4 };
	uint32_t bc1Out[16] = {};
	GL1TextureManager::DecompressBC1Block(bc1Opaque, bc1Out, 4);
	const TextureColor* bc1Colors = reinterpret_cast<const TextureColor*>(bc1Out);
	Check(bc1Colors[0].R == 255 && bc1Colors[0].G == 0 && bc1Colors[0].B == 0 && bc1Colors[0].A == 255,
		"DecompressBC1Block opaque color 0 is pure red");
	Check(bc1Colors[1].R == 0 && bc1Colors[1].G == 0 && bc1Colors[1].B == 255 && bc1Colors[1].A == 255,
		"DecompressBC1Block opaque color 1 is pure blue");
	Check(bc1Colors[2].R > 150 && bc1Colors[2].B > 70 && bc1Colors[2].A == 255,
		"DecompressBC1Block opaque color 2 is 2/3 c0 + 1/3 c1");

	// Test BC1 1-bit alpha block (c0 <= c1: c0=0x0000, c1=0xFFFF, index 3 = transparent)
	uint8_t bc1Alpha[8] = { 0x00, 0x00, 0xFF, 0xFF, 0xE4, 0xE4, 0xE4, 0xE4 };
	GL1TextureManager::DecompressBC1Block(bc1Alpha, bc1Out, 4);
	Check(bc1Colors[3].A == 0, "DecompressBC1Block 1-bit alpha mode index 3 has alpha 0");

	// Test 2x box downsample
	TextureColor boxIn[4] = {
		TextureColor(100, 0, 0, 255), TextureColor(200, 0, 0, 255),
		TextureColor(100, 0, 0, 255), TextureColor(200, 0, 0, 255)
	};
	TextureColor boxOut;
	GL1TextureManager::Downsample2xBoxRGBA8(boxIn, 2, 2, &boxOut);
	Check(boxOut.R == 150 && boxOut.A == 255, "Downsample2xBoxRGBA8 averages 2x2 block");
}

static void TestSoftRenderDevice()
{
	const int W = 128;
	const int H = 96;
	SoftRenderDevice dev(nullptr);
	dev.ResizeHeadless(W, H);
	dev.LightMode = 0; // Normal 2x lightmap mode

	Check(dev.SupportsTextureFormat(TextureFormat::P8), "SoftRenderDevice supports P8");
	Check(dev.SupportsTextureFormat(TextureFormat::BC1), "SoftRenderDevice supports BC1");
	Check(dev.SupportsTextureFormat(TextureFormat::BGRA8_LM), "SoftRenderDevice supports BGRA8_LM");

	SceneNode frame = {};
	frame.XB = 0;
	frame.YB = 0;
	frame.X = W;
	frame.Y = H;
	frame.FX = static_cast<float>(W);
	frame.FY = static_cast<float>(H);
	frame.FX2 = frame.FX * 0.5f;
	frame.FY2 = frame.FY * 0.5f;
	frame.FovAngle = 90.0f;
	frame.ObjectToWorld = mat4::identity();
	frame.WorldToView = mat4::identity();

	// 1. Test Lock + Clear + SetSceneNode + DrawComplexSurface (P8 + neutral BGRA8_LM)
	dev.Lock(vec4(0.5f, 0.5f, 0.5f, 0.0f), vec4(0.0f), vec4(0.0f, 0.0f, 0.0f, 1.0f), nullptr, nullptr);
	dev.SetSceneNode(&frame);

	TextureColor diffPal[256] = {};
	diffPal[1] = TextureColor(100, 150, 200, 255);
	diffPal[2] = TextureColor(0, 255, 0, 255);
	UnrealMipmap diffMip;
	diffMip.Width = 4;
	diffMip.Height = 4;
	diffMip.Data.resize(16, 1);
	TextureInfo diffInfo;
	diffInfo.CacheID = 1001;
	diffInfo.Format = TextureFormat::P8;
	diffInfo.USize = 4;
	diffInfo.VSize = 4;
	diffInfo.NumMips = 1;
	diffInfo.Mips = &diffMip;
	diffInfo.Palette = diffPal;

	UnrealMipmap lmMip;
	lmMip.Width = 2;
	lmMip.Height = 2;
	lmMip.Data.resize(16);
	for (int i = 0; i < 4; i++)
	{
		// Neutral lightmap: raw byte 64 << 1 = 128 -> * 2.0 (~1.0x)
		lmMip.Data[i * 4 + 0] = 64;
		lmMip.Data[i * 4 + 1] = 64;
		lmMip.Data[i * 4 + 2] = 64;
		lmMip.Data[i * 4 + 3] = 127;
	}
	TextureInfo lmInfo;
	lmInfo.CacheID = 1002;
	lmInfo.Format = TextureFormat::BGRA8_LM;
	lmInfo.USize = 2;
	lmInfo.VSize = 2;
	lmInfo.NumMips = 1;
	lmInfo.Mips = &lmMip;

	vec3 quadVerts[4] = {
		vec3(-5.0f, -5.0f, 5.0f),
		vec3( 5.0f, -5.0f, 5.0f),
		vec3( 5.0f,  5.0f, 5.0f),
		vec3(-5.0f,  5.0f, 5.0f)
	};
	SurfaceInfo surf = {};
	surf.PolyFlags = PF_Occlude;
	surf.Texture = &diffInfo;
	surf.LightMap = &lmInfo;
	SurfaceFacet facet = {};
	facet.MapCoords.Origin = vec3(0.0f);
	facet.MapCoords.XAxis = vec3(1.0f, 0.0f, 0.0f);
	facet.MapCoords.YAxis = vec3(0.0f, 1.0f, 0.0f);
	facet.Vertices = quadVerts;
	facet.VertexCount = 4;
	dev.DrawComplexSurface(surf, facet);

	// 2. Test Z-occlusion: draw a nearer green Gouraud triangle (z=3) and a farther red Gouraud triangle (z=8)
	UnrealMipmap whiteMip;
	whiteMip.Width = 2;
	whiteMip.Height = 2;
	whiteMip.Data.resize(16, 0xff);
	TextureInfo whiteInfo;
	whiteInfo.CacheID = 1003;
	whiteInfo.Format = TextureFormat::BGRA8;
	whiteInfo.USize = 2;
	whiteInfo.VSize = 2;
	whiteInfo.NumMips = 1;
	whiteInfo.Mips = &whiteMip;

	GouraudVertex nearTri[3] = {
		{ vec3(-2.0f, -2.0f, 3.0f), vec3(0.0f, 1.0f, 0.0f), vec2(0.0f, 0.0f), vec4(0.0f) },
		{ vec3( 2.0f, -2.0f, 3.0f), vec3(0.0f, 1.0f, 0.0f), vec2(1.0f, 0.0f), vec4(0.0f) },
		{ vec3( 0.0f,  2.0f, 3.0f), vec3(0.0f, 1.0f, 0.0f), vec2(0.5f, 1.0f), vec4(0.0f) }
	};
	GouraudVertex farTri[3] = {
		{ vec3(-3.0f, -3.0f, 8.0f), vec3(1.0f, 0.0f, 0.0f), vec2(0.0f, 0.0f), vec4(0.0f) },
		{ vec3( 3.0f, -3.0f, 8.0f), vec3(1.0f, 0.0f, 0.0f), vec2(1.0f, 0.0f), vec4(0.0f) },
		{ vec3( 0.0f,  3.0f, 8.0f), vec3(1.0f, 0.0f, 0.0f), vec2(0.5f, 1.0f), vec4(0.0f) }
	};
	dev.DrawGouraudPolygon(whiteInfo, nearTri, 3, PF_Occlude);
	dev.DrawGouraudPolygon(whiteInfo, farTri, 3, PF_Occlude);

	// 3. Test 2D masked tile in top-left corner (index 0 transparent, index 2 green)
	UnrealMipmap maskedMip;
	maskedMip.Width = 2;
	maskedMip.Height = 2;
	maskedMip.Data = { 0, 2, 2, 0 };
	TextureInfo maskedInfo;
	maskedInfo.CacheID = 1004;
	maskedInfo.Format = TextureFormat::P8;
	maskedInfo.USize = 2;
	maskedInfo.VSize = 2;
	maskedInfo.NumMips = 1;
	maskedInfo.Mips = &maskedMip;
	maskedInfo.Palette = diffPal;
	dev.DrawTile(maskedInfo, 0.0f, 0.0f, 16.0f, 16.0f, 0.0f, 0.0f, 2.0f, 2.0f, 1.0f, vec4(1.0f), vec4(0.0f), PF_Masked);

	// 4. Test 2D line at y=90
	dev.Draw2DLine(vec4(1.0f, 1.0f, 0.0f, 1.0f), LINE_None, vec3(10.0f, 90.0f, 1.0f), vec3(40.0f, 90.0f, 1.0f));

	std::vector<TextureColor> fb(static_cast<size_t>(W) * static_cast<size_t>(H));
	dev.ReadPixels(fb.data());

	// Center pixel (64, 48) is covered by nearTri (green) and should NOT be overwritten by farTri (red)
	const TextureColor& centerPx = fb[48 * W + 64];
	Check(centerPx.G > 200 && centerPx.R < 30 && centerPx.B < 30,
		"SoftRenderDevice Z-buffer occludes far red triangle behind near green triangle");

	// Pixel (20, 48) is outside nearTri, covered by complex surface (100, 150, 200)
	const TextureColor& wallPx = fb[48 * W + 20];
	Check(std::abs(int(wallPx.R) - 100) <= 5 && std::abs(int(wallPx.G) - 150) <= 5 && std::abs(int(wallPx.B) - 200) <= 5,
		"SoftRenderDevice DrawComplexSurface renders P8 + neutral 2x lightmap accurately");

	// Top-left masked tile: (2, 2) is texel (0,0)=masked -> keeps complex surface color, (12, 2) is texel (1,0)=green
	const TextureColor& tileTransPx = fb[2 * W + 2];
	const TextureColor& tileOpaquePx = fb[2 * W + 12];
	Check(tileTransPx.B > 150 && tileOpaquePx.G > 200 && tileOpaquePx.R < 20,
		"SoftRenderDevice DrawTile PF_Masked skips index 0 and draws opaque pixels");

	// 2D line at (25, 90) should be yellow
	const TextureColor& linePx = fb[90 * W + 25];
	Check(linePx.R > 240 && linePx.G > 240 && linePx.B < 20,
		"SoftRenderDevice Draw2DLine draws yellow horizontal line");

	// 5. Test EndFlash
	dev.EndFlash();
	dev.Unlock(false);

	// Test Stencil portal increment
	dev.Lock(vec4(0.5f, 0.5f, 0.5f, 0.0f), vec4(0.0f), vec4(0.0f, 0.0f, 0.0f, 1.0f), nullptr, nullptr);
	dev.SetSceneNode(&frame);
	vec3 portalVerts[4] = {
		vec3(-1.0f, -1.0f, 4.0f),
		vec3( 1.0f, -1.0f, 4.0f),
		vec3( 1.0f,  1.0f, 4.0f),
		vec3(-1.0f,  1.0f, 4.0f)
	};
	dev.DrawStencilPolygon(StencilPolygonType::Increment, portalVerts, 4);
	dev.SetStencilRef(1);
	dev.DrawGouraudPolygon(whiteInfo, nearTri, 3, PF_Occlude);
	dev.ReadPixels(fb.data());
	dev.Unlock(false);

	const TextureColor& insidePortal = fb[48 * W + 64];
	const TextureColor& outsidePortal = fb[20 * W + 64];
	Check(insidePortal.G > 200 && outsidePortal.G < 20,
		"SoftRenderDevice stencil portal restricts rendering to incremented portal region");
}

int main()
{
	std::printf("Running SurrealEngine NetBSD/Pentium3/SuperSavage port verification tests...\n");
	TestGL1TextureHelpers();
	TestSoftRenderDevice();
	if (gFailures == 0)
	{
		std::printf("ALL PORT VERIFICATION TESTS PASSED.\n");
		return 0;
	}
	std::fprintf(stderr, "%d TEST(S) FAILED.\n", gFailures);
	return 1;
}
