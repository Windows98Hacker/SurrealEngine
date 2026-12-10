
#include "Precomp.h"
#include "SoftRasterizer.h"
#include "Utils/AlignedAlloc.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef USE_SSE1
#include <xmmintrin.h>
#endif

static inline int FastFloatToInt(float v)
{
#ifdef USE_SSE1
	return _mm_cvtt_ss2si(_mm_set_ss(v));
#else
	return static_cast<int>(v);
#endif
}

static inline int FastCeilHalf(float v)
{
	float x = v - 0.5f;
	int i = FastFloatToInt(x);
	return (static_cast<float>(i) < x) ? (i + 1) : i;
}

static inline float FastRecip(float v)
{
#ifdef USE_SSE1
	__m128 x = _mm_set_ss(v);
	__m128 r = _mm_rcp_ss(x);
	__m128 two = _mm_set_ss(2.0f);
	r = _mm_mul_ss(r, _mm_sub_ss(two, _mm_mul_ss(x, r)));
	return _mm_cvtss_f32(r);
#else
	return 1.0f / v;
#endif
}

static constexpr float kInvRunTable[17] = {
	1.0f,
	1.0f / 1.0f, 1.0f / 2.0f, 1.0f / 3.0f, 1.0f / 4.0f,
	1.0f / 5.0f, 1.0f / 6.0f, 1.0f / 7.0f, 1.0f / 8.0f,
	1.0f / 9.0f, 1.0f / 10.0f, 1.0f / 11.0f, 1.0f / 12.0f,
	1.0f / 13.0f, 1.0f / 14.0f, 1.0f / 15.0f, 1.0f / 16.0f
};

SoftRasterizer::SoftRasterizer() = default;

SoftRasterizer::~SoftRasterizer()
{
	FreeBuffers();
}

void SoftRasterizer::FreeBuffers()
{
	if (ColorBuffer)
	{
		AlignedFree(ColorBuffer);
		ColorBuffer = nullptr;
	}
	if (DepthBuffer)
	{
		AlignedFree(DepthBuffer);
		DepthBuffer = nullptr;
	}
	if (StencilBuffer)
	{
		AlignedFree(StencilBuffer);
		StencilBuffer = nullptr;
	}
	Width = 0;
	Height = 0;
}

void SoftRasterizer::Resize(int width, int height)
{
	width = std::max(1, width);
	height = std::max(1, height);
	if (width == Width && height == Height && ColorBuffer && DepthBuffer && StencilBuffer)
		return;

	FreeBuffers();
	Width = width;
	Height = height;
	size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
	// Pad to multiple of 4 elements for SSE1 16-byte aligned clears
	size_t paddedCount = (count + 3) & ~size_t(3);

	ColorBuffer = static_cast<uint32_t*>(AlignedAlloc(16, paddedCount * sizeof(uint32_t)));
	DepthBuffer = static_cast<float*>(AlignedAlloc(16, paddedCount * sizeof(float)));
	StencilBuffer = static_cast<uint8_t*>(AlignedAlloc(16, paddedCount * sizeof(uint8_t)));

	SetViewport(0, 0, width, height);
	Clear(0xff000000u, 1.0f, 0, true, true, true);
}

void SoftRasterizer::SetViewport(int x, int y, int w, int h)
{
	ViewX0 = std::clamp(x, 0, Width);
	ViewY0 = std::clamp(y, 0, Height);
	ViewX1 = std::clamp(x + w, ViewX0, Width);
	ViewY1 = std::clamp(y + h, ViewY0, Height);
}

void SoftRasterizer::Clear(uint32_t clearColor, float clearDepth, uint8_t clearStencil, bool clearColorBuf, bool clearDepthBuf, bool clearStencilBuf)
{
	size_t count = static_cast<size_t>(Width) * static_cast<size_t>(Height);
	if (count == 0)
		return;

#ifdef USE_SSE1
	if (clearColorBuf && ColorBuffer)
	{
		float fval;
		std::memcpy(&fval, &clearColor, sizeof(fval));
		__m128 fill = _mm_set1_ps(fval);
		float* ptr = reinterpret_cast<float*>(ColorBuffer);
		for (size_t i = 0; i < count; i += 4)
			_mm_store_ps(ptr + i, fill);
	}
	if (clearDepthBuf && DepthBuffer)
	{
		__m128 fill = _mm_set1_ps(clearDepth);
		for (size_t i = 0; i < count; i += 4)
			_mm_store_ps(DepthBuffer + i, fill);
	}
#else
	if (clearColorBuf && ColorBuffer)
		std::fill_n(ColorBuffer, count, clearColor);
	if (clearDepthBuf && DepthBuffer)
		std::fill_n(DepthBuffer, count, clearDepth);
#endif

	if (clearStencilBuf && StencilBuffer)
		std::memset(StencilBuffer, clearStencil, count);
}

vec4 SoftRasterizer::TransformClip(const mat4& m, const vec3& p)
{
#ifdef USE_SSE1
	__m128 c0 = _mm_loadu_ps(&m.matrix[0]);
	__m128 c1 = _mm_loadu_ps(&m.matrix[4]);
	__m128 c2 = _mm_loadu_ps(&m.matrix[8]);
	__m128 c3 = _mm_loadu_ps(&m.matrix[12]);

	__m128 vx = _mm_set1_ps(p.x);
	__m128 vy = _mm_set1_ps(p.y);
	__m128 vz = _mm_set1_ps(p.z);

	__m128 res = _mm_add_ps(
		_mm_add_ps(_mm_mul_ps(c0, vx), _mm_mul_ps(c1, vy)),
		_mm_add_ps(_mm_mul_ps(c2, vz), c3));

	vec4 out;
	_mm_storeu_ps(&out.x, res);
	return out;
#else
	return m * vec4(p, 1.0f);
#endif
}

static inline SoftClipVertex LerpClipVertex(const SoftClipVertex& a, const SoftClipVertex& b, float t)
{
	SoftClipVertex out;
	out.ClipPos.x = a.ClipPos.x + (b.ClipPos.x - a.ClipPos.x) * t;
	out.ClipPos.y = a.ClipPos.y + (b.ClipPos.y - a.ClipPos.y) * t;
	out.ClipPos.z = a.ClipPos.z + (b.ClipPos.z - a.ClipPos.z) * t;
	out.ClipPos.w = a.ClipPos.w + (b.ClipPos.w - a.ClipPos.w) * t;
	out.U0 = a.U0 + (b.U0 - a.U0) * t;
	out.V0 = a.V0 + (b.V0 - a.V0) * t;
	out.U1 = a.U1 + (b.U1 - a.U1) * t;
	out.V1 = a.V1 + (b.V1 - a.V1) * t;
	out.R = a.R + (b.R - a.R) * t;
	out.G = a.G + (b.G - a.G) * t;
	out.B = a.B + (b.B - a.B) * t;
	out.FogR = a.FogR + (b.FogR - a.FogR) * t;
	out.FogG = a.FogG + (b.FogG - a.FogG) * t;
	out.FogB = a.FogB + (b.FogB - a.FogB) * t;
	out.FogA = a.FogA + (b.FogA - a.FogA) * t;
	return out;
}

static float ClipPlaneDistance(const vec4& p, int plane)
{
	switch (plane)
	{
	case 0: return p.z;             // near: z >= 0 (clipzrange::zero_positive_w)
	case 1: return p.w - p.z;       // far: z <= w
	case 2: return p.w + p.x;       // left: x >= -w
	case 3: return p.w - p.x;       // right: x <= w
	case 4: return p.w + p.y;       // bottom: y >= -w
	case 5: return p.w - p.y;       // top: y <= w
	default: return 1.0f;
	}
}

int SoftRasterizer::ClipPolygonToFrustum(const SoftClipVertex* inVerts, int inCount, SoftClipVertex* outVerts)
{
	SoftClipVertex bufA[32];
	SoftClipVertex bufB[32];
	if (inCount < 3 || inCount > 24)
		return 0;

	std::memcpy(bufA, inVerts, static_cast<size_t>(inCount) * sizeof(SoftClipVertex));
	int count = inCount;

	// Quick reject if all vertices are outside any single plane
	for (int plane = 0; plane < 6; plane++)
	{
		bool anyInside = false;
		bool allInside = true;
		for (int i = 0; i < count; i++)
		{
			float d = ClipPlaneDistance(bufA[i].ClipPos, plane);
			if (d >= 0.0f) anyInside = true;
			else allInside = false;
		}
		if (!anyInside)
			return 0;
		if (allInside)
			continue;

		int nextCount = 0;
		for (int i = 0; i < count; i++)
		{
			const SoftClipVertex& cur = bufA[i];
			const SoftClipVertex& prev = bufA[(i + count - 1) % count];
			float dCur = ClipPlaneDistance(cur.ClipPos, plane);
			float dPrev = ClipPlaneDistance(prev.ClipPos, plane);
			bool curIn = dCur >= 0.0f;
			bool prevIn = dPrev >= 0.0f;

			if (curIn != prevIn)
			{
				float denom = dPrev - dCur;
				float t = (std::abs(denom) > 1e-7f) ? (dPrev / denom) : 0.0f;
				t = std::clamp(t, 0.0f, 1.0f);
				if (nextCount < 31)
					bufB[nextCount++] = LerpClipVertex(prev, cur, t);
			}
			if (curIn && nextCount < 31)
			{
				bufB[nextCount++] = cur;
			}
		}

		count = nextCount;
		if (count < 3)
			return 0;
		std::memcpy(bufA, bufB, static_cast<size_t>(count) * sizeof(SoftClipVertex));
	}

	std::memcpy(outVerts, bufA, static_cast<size_t>(count) * sizeof(SoftClipVertex));
	return count;
}

static inline uint32_t SampleTexture(const SoftMipLevel& mip, int uInt, int vInt)
{
	int x = mip.IsPOT ? (uInt & mip.UMask) : (((uInt % mip.Width) + mip.Width) % mip.Width);
	int y = mip.IsPOT ? (vInt & mip.VMask) : (((vInt % mip.Height) + mip.Height) % mip.Height);
	return mip.Pixels[static_cast<size_t>(y) * mip.Width + x];
}

static inline uint32_t BlendPixels(uint32_t src, uint32_t dst, uint32_t polyFlags)
{
	if (polyFlags & PF_Translucent)
	{
		uint32_t sb = src & 0xff, sg = (src >> 8) & 0xff, sr = (src >> 16) & 0xff;
		uint32_t db = dst & 0xff, dg = (dst >> 8) & 0xff, dr = (dst >> 16) & 0xff;
		uint32_t ob = std::min<uint32_t>(sb + ((db * (255 - sb)) >> 8), 255);
		uint32_t og = std::min<uint32_t>(sg + ((dg * (255 - sg)) >> 8), 255);
		uint32_t or_ = std::min<uint32_t>(sr + ((dr * (255 - sr)) >> 8), 255);
		return 0xff000000u | (or_ << 16) | (og << 8) | ob;
	}
	if (polyFlags & PF_Modulated)
	{
		uint32_t sb = src & 0xff, sg = (src >> 8) & 0xff, sr = (src >> 16) & 0xff;
		uint32_t db = dst & 0xff, dg = (dst >> 8) & 0xff, dr = (dst >> 16) & 0xff;
		uint32_t ob = std::min<uint32_t>((sb * db) >> 7, 255);
		uint32_t og = std::min<uint32_t>((sg * dg) >> 7, 255);
		uint32_t or_ = std::min<uint32_t>((sr * dr) >> 7, 255);
		return 0xff000000u | (or_ << 16) | (og << 8) | ob;
	}
	if (polyFlags & PF_Highlighted)
	{
		uint32_t sa = (src >> 24) & 0xff;
		uint32_t invA = 255 - sa;
		uint32_t sb = src & 0xff, sg = (src >> 8) & 0xff, sr = (src >> 16) & 0xff;
		uint32_t db = dst & 0xff, dg = (dst >> 8) & 0xff, dr = (dst >> 16) & 0xff;
		uint32_t ob = std::min<uint32_t>(sb + ((db * invA) >> 8), 255);
		uint32_t og = std::min<uint32_t>(sg + ((dg * invA) >> 8), 255);
		uint32_t or_ = std::min<uint32_t>(sr + ((dr * invA) >> 8), 255);
		return 0xff000000u | (or_ << 16) | (og << 8) | ob;
	}
	return src | 0xff000000u;
}

void SoftRasterizer::DrawPolygon3D(
	const SoftVertex* verts,
	int numVerts,
	const mat4& objectToClip,
	const SoftCachedTexture* diffuse,
	const SoftCachedTexture* lightmap,
	const SoftCachedTexture* fogmap,
	uint32_t polyFlags,
	bool lightmapOneX,
	bool gouraudLit,
	bool actorBrighter)
{
	(void)fogmap;
	if (numVerts < 3 || !ColorBuffer || !DepthBuffer)
		return;

	SoftClipVertex inClip[24];
	int count = std::min(numVerts, 24);
	for (int i = 0; i < count; i++)
	{
		inClip[i].ClipPos = TransformClip(objectToClip, verts[i].Pos);
		inClip[i].U0 = verts[i].U0;
		inClip[i].V0 = verts[i].V0;
		inClip[i].U1 = verts[i].U1;
		inClip[i].V1 = verts[i].V1;
		inClip[i].R = verts[i].R;
		inClip[i].G = verts[i].G;
		inClip[i].B = verts[i].B;
		inClip[i].FogR = verts[i].FogR;
		inClip[i].FogG = verts[i].FogG;
		inClip[i].FogB = verts[i].FogB;
		inClip[i].FogA = verts[i].FogA;
	}

	SoftClipVertex clipped[32];
	int clippedCount = ClipPolygonToFrustum(inClip, count, clipped);
	if (clippedCount < 3)
		return;

	float halfW = static_cast<float>(ViewX1 - ViewX0) * 0.5f;
	float halfH = static_cast<float>(ViewY1 - ViewY0) * 0.5f;
	float centerX = static_cast<float>(ViewX0) + halfW;
	float centerY = static_cast<float>(ViewY0) + halfH;

	SoftScreenVertex screen[32];
	for (int i = 0; i < clippedCount; i++)
	{
		const SoftClipVertex& c = clipped[i];
		float w = std::max(c.ClipPos.w, 0.0001f);
		float invW = 1.0f / w;
		SoftScreenVertex& s = screen[i];
		s.X = centerX + c.ClipPos.x * invW * halfW;
		s.Y = centerY + c.ClipPos.y * invW * halfH;
		s.Z = std::clamp(c.ClipPos.z * invW, 0.0f, 1.0f);
		s.InvW = invW;
		s.U0 = c.U0 * invW;
		s.V0 = c.V0 * invW;
		s.U1 = c.U1 * invW;
		s.V1 = c.V1 * invW;
		s.R = c.R;
		s.G = c.G;
		s.B = c.B;
		s.FogR = c.FogR;
		s.FogG = c.FogG;
		s.FogB = c.FogB;
		s.FogA = c.FogA;
	}

	for (int i = 1; i + 1 < clippedCount; i++)
	{
		RasterizeTriangle(screen[0], screen[i], screen[i + 1], diffuse, lightmap, polyFlags, lightmapOneX, gouraudLit, actorBrighter);
	}
}

void SoftRasterizer::RasterizeTriangle(
	const SoftScreenVertex& v0In,
	const SoftScreenVertex& v1In,
	const SoftScreenVertex& v2In,
	const SoftCachedTexture* diffuse,
	const SoftCachedTexture* lightmap,
	uint32_t polyFlags,
	bool lightmapOneX,
	bool gouraudLit,
	bool actorBrighter)
{
	const SoftScreenVertex* a = &v0In;
	const SoftScreenVertex* b = &v1In;
	const SoftScreenVertex* c = &v2In;

	float area2 = (b->X - a->X) * (c->Y - a->Y) - (c->X - a->X) * (b->Y - a->Y);
	if (std::abs(area2) < 0.001f)
		return;
	if (area2 < 0.0f)
	{
		std::swap(b, c);
		area2 = -area2;
	}

	const SoftScreenVertex* vTop = a;
	const SoftScreenVertex* vMid = b;
	const SoftScreenVertex* vBot = c;
	if (vMid->Y < vTop->Y) std::swap(vTop, vMid);
	if (vBot->Y < vTop->Y) std::swap(vTop, vBot);
	if (vBot->Y < vMid->Y) std::swap(vMid, vBot);

	float dyLong = vBot->Y - vTop->Y;
	if (dyLong <= 1e-6f)
		return;

	int triMinY = std::max(ViewY0, FastCeilHalf(vTop->Y));
	int triMaxY = std::min(ViewY1 - 1, FastCeilHalf(vBot->Y) - 1);
	if (triMinY > triMaxY)
		return;

	float minXf = std::min({ a->X, b->X, c->X });
	float maxXf = std::max({ a->X, b->X, c->X });
	if (maxXf <= static_cast<float>(ViewX0) || minXf >= static_cast<float>(ViewX1))
		return;

	float invArea = FastRecip(area2);

	// Choose mipmap level based on texel area vs screen area
	int mipIndex = 0;
	if (diffuse && diffuse->Mips.size() > 1)
	{
		float w0 = FastRecip(std::max(a->InvW, 1e-6f));
		float w1 = FastRecip(std::max(b->InvW, 1e-6f));
		float w2 = FastRecip(std::max(c->InvW, 1e-6f));
		float u0 = a->U0 * w0 * diffuse->Width, v0 = a->V0 * w0 * diffuse->Height;
		float u1 = b->U0 * w1 * diffuse->Width, v1 = b->V0 * w1 * diffuse->Height;
		float u2 = c->U0 * w2 * diffuse->Width, v2 = c->V0 * w2 * diffuse->Height;
		float texArea = std::abs((u1 - u0) * (v2 - v0) - (u2 - u0) * (v1 - v0));
		float ratio = texArea * invArea;
		while (mipIndex + 1 < static_cast<int>(diffuse->Mips.size()) && ratio > 4.0f)
		{
			ratio *= 0.25f;
			mipIndex++;
		}
	}

	static const SoftMipLevel fallbackMip;
	const SoftMipLevel& diffMip = (diffuse && !diffuse->Mips.empty()) ? diffuse->Mips[mipIndex] : fallbackMip;
	const SoftMipLevel* lmMip = (lightmap && !lightmap->Mips.empty()) ? &lightmap->Mips[0] : nullptr;

	// Attribute gradients across screen space
	auto gradX = [&](float va, float vb, float vc)
	{
		return ((vb - va) * (c->Y - a->Y) - (vc - va) * (b->Y - a->Y)) * invArea;
	};
	auto gradY = [&](float va, float vb, float vc)
	{
		return ((vc - va) * (b->X - a->X) - (vb - va) * (c->X - a->X)) * invArea;
	};

	float dzdx = gradX(a->Z, b->Z, c->Z), dzdy = gradY(a->Z, b->Z, c->Z);
	float dwdx = gradX(a->InvW, b->InvW, c->InvW), dwdy = gradY(a->InvW, b->InvW, c->InvW);
	float dudx = gradX(a->U0, b->U0, c->U0), dudy = gradY(a->U0, b->U0, c->U0);
	float dvdx = gradX(a->V0, b->V0, c->V0), dvdy = gradY(a->V0, b->V0, c->V0);

	float dludx = 0.0f, dludy = 0.0f, dlvdx = 0.0f, dlvdy = 0.0f;
	if (lmMip)
	{
		dludx = gradX(a->U1, b->U1, c->U1); dludy = gradY(a->U1, b->U1, c->U1);
		dlvdx = gradX(a->V1, b->V1, c->V1); dlvdy = gradY(a->V1, b->V1, c->V1);
	}

	float drdx = 0.0f, drdy = 0.0f, dgdx = 0.0f, dgdy = 0.0f, dbdx = 0.0f, dbdy = 0.0f;
	if (gouraudLit)
	{
		drdx = gradX(a->R, b->R, c->R); drdy = gradY(a->R, b->R, c->R);
		dgdx = gradX(a->G, b->G, c->G); dgdy = gradY(a->G, b->G, c->G);
		dbdx = gradX(a->B, b->B, c->B); dbdy = gradY(a->B, b->B, c->B);
	}

	bool writeColor = !(polyFlags & PF_Invisible);
	bool writeDepth = !!(polyFlags & PF_Occlude);
	bool alphaTest = !!(polyFlags & PF_Masked);
	bool needsBlend = !!(polyFlags & (PF_Translucent | PF_Modulated | PF_Highlighted));
	int actorScale256 = actorBrighter ? 384 : 256;
	float gouraudFixedScale = static_cast<float>(actorScale256 * 256);
	int32_t drFixed = gouraudLit ? FastFloatToInt(drdx * gouraudFixedScale) : 0;
	int32_t dgFixed = gouraudLit ? FastFloatToInt(dgdx * gouraudFixedScale) : 0;
	int32_t dbFixed = gouraudLit ? FastFloatToInt(dbdx * gouraudFixedScale) : 0;

	float diffScaleU = static_cast<float>(diffMip.Width);
	float diffScaleV = static_cast<float>(diffMip.Height);
	float lmScaleU = lmMip ? static_cast<float>(lmMip->Width) : 1.0f;
	float lmScaleV = lmMip ? static_cast<float>(lmMip->Height) : 1.0f;

	const uint32_t* diffPixels = diffMip.Pixels.data();
	const int diffWidth = diffMip.Width;
	const int diffUMask = diffMip.UMask;
	const int diffVMask = diffMip.VMask;
	const uint32_t* lmPixels = lmMip ? lmMip->Pixels.data() : nullptr;
	const int lmWidth = lmMip ? lmMip->Width : 1;
	const int lmUMask = lmMip ? lmMip->UMask : 0;
	const int lmVMask = lmMip ? lmMip->VMask : 0;
	const int lmShift = lightmapOneX ? 8 : 7;

	const bool fastOpaquePOT = !alphaTest && !needsBlend && writeColor && writeDepth && diffMip.IsPOT;
	const bool fastLM = fastOpaquePOT && lmMip && lmMip->IsPOT;
	const bool fastGouraud = fastOpaquePOT && !lmMip && gouraudLit;
	const bool fastUnlit = fastOpaquePOT && !lmMip && !gouraudLit;

	auto rasterizeHalf = [&](int yStart, int yEnd, float xLStart, float yLRef, float dxLdy, float xRStart, float yRRef, float dxRdy)
	{
		int y0 = std::max(triMinY, yStart);
		int y1 = std::min(triMaxY, yEnd);
		if (y0 > y1)
			return;

		float fy0 = static_cast<float>(y0) + 0.5f;
		float xL = xLStart + (fy0 - yLRef) * dxLdy;
		float xR = xRStart + (fy0 - yRRef) * dxRdy;

		float dy0 = fy0 - a->Y;
		float rowZBase = a->Z + dzdy * dy0;
		float rowWBase = a->InvW + dwdy * dy0;
		float rowUBase = a->U0 + dudy * dy0;
		float rowVBase = a->V0 + dvdy * dy0;
		float rowLUBase = lmMip ? (a->U1 + dludy * dy0) : 0.0f;
		float rowLVBase = lmMip ? (a->V1 + dlvdy * dy0) : 0.0f;
		float rowRBase = gouraudLit ? (a->R + drdy * dy0) : 1.0f;
		float rowGBase = gouraudLit ? (a->G + dgdy * dy0) : 1.0f;
		float rowBBase = gouraudLit ? (a->B + dbdy * dy0) : 1.0f;

		for (int y = y0; y <= y1; y++)
		{
			if (xR > static_cast<float>(ViewX0) && xL < static_cast<float>(ViewX1) && xL < xR)
			{
				int spanStart = std::max(ViewX0, FastCeilHalf(xL));
				int spanEnd = std::min(ViewX1 - 1, FastCeilHalf(xR) - 1);
				if (spanStart <= spanEnd)
				{
					float dx = (static_cast<float>(spanStart) + 0.5f) - a->X;
					float z = rowZBase + dzdx * dx;
					float invW = rowWBase + dwdx * dx;
					float uow = rowUBase + dudx * dx;
					float vow = rowVBase + dvdx * dx;
					float luow = rowLUBase + dludx * dx;
					float lvow = rowLVBase + dlvdx * dx;
					int32_t rFixed = gouraudLit ? FastFloatToInt((rowRBase + drdx * dx) * gouraudFixedScale) : 0;
					int32_t gFixed = gouraudLit ? FastFloatToInt((rowGBase + dgdx * dx) * gouraudFixedScale) : 0;
					int32_t bFixed = gouraudLit ? FastFloatToInt((rowBBase + dbdx * dx) * gouraudFixedScale) : 0;

					uint32_t* colorRow = ColorBuffer + static_cast<size_t>(y) * Width;
					float* depthRow = DepthBuffer + static_cast<size_t>(y) * Width;
					uint8_t* stencilRow = StencilBuffer + static_cast<size_t>(y) * Width;

					int x = spanStart;
					while (x <= spanEnd)
					{
						int runLen = std::min(16, spanEnd - x + 1);
						float invRun = kInvRunTable[runLen];
						float w0 = FastRecip(std::max(invW, 1e-6f));
						float uStart = uow * w0 * diffScaleU;
						float vStart = vow * w0 * diffScaleV;
						float luStart = luow * w0 * lmScaleU;
						float lvStart = lvow * w0 * lmScaleV;

						float invWEnd = invW + dwdx * runLen;
						float w1 = FastRecip(std::max(invWEnd, 1e-6f));
						float uEnd = (uow + dudx * runLen) * w1 * diffScaleU;
						float vEnd = (vow + dvdx * runLen) * w1 * diffScaleV;
						float luEnd = (luow + dludx * runLen) * w1 * lmScaleU;
						float lvEnd = (lvow + dlvdx * runLen) * w1 * lmScaleV;

						int32_t uFixed = FastFloatToInt(uStart * 65536.0f);
						int32_t vFixed = FastFloatToInt(vStart * 65536.0f);
						int32_t duFixed = FastFloatToInt((uEnd - uStart) * invRun * 65536.0f);
						int32_t dvFixed = FastFloatToInt((vEnd - vStart) * invRun * 65536.0f);

						int32_t luFixed = FastFloatToInt(luStart * 65536.0f);
						int32_t lvFixed = FastFloatToInt(lvStart * 65536.0f);
						int32_t dluFixed = FastFloatToInt((luEnd - luStart) * invRun * 65536.0f);
						int32_t dlvFixed = FastFloatToInt((lvEnd - lvStart) * invRun * 65536.0f);

						if (fastLM)
						{
							for (int k = 0; k < runLen; k++, x++)
							{
								if (stencilRow[x] == StencilRef && z <= depthRow[x])
								{
									uint32_t outColor = diffPixels[((vFixed >> 16) & diffVMask) * diffWidth + ((uFixed >> 16) & diffUMask)];
									uint32_t lm = lmPixels[((lvFixed >> 16) & lmVMask) * lmWidth + ((luFixed >> 16) & lmUMask)];
									uint32_t ob = ((outColor & 0xff) * (lm & 0xff)) >> lmShift;
									uint32_t og = (((outColor >> 8) & 0xff) * ((lm >> 8) & 0xff)) >> lmShift;
									uint32_t or_ = (((outColor >> 16) & 0xff) * ((lm >> 16) & 0xff)) >> lmShift;
									if (ob > 255) ob = 255;
									if (og > 255) og = 255;
									if (or_ > 255) or_ = 255;
									colorRow[x] = 0xff000000u | (or_ << 16) | (og << 8) | ob;
									depthRow[x] = z;
								}
								z += dzdx;
								uFixed += duFixed;
								vFixed += dvFixed;
								luFixed += dluFixed;
								lvFixed += dlvFixed;
							}
						}
						else if (fastGouraud)
						{
							for (int k = 0; k < runLen; k++, x++)
							{
								if (stencilRow[x] == StencilRef && z <= depthRow[x])
								{
									uint32_t outColor = diffPixels[((vFixed >> 16) & diffVMask) * diffWidth + ((uFixed >> 16) & diffUMask)];
									int ir = rFixed >> 8; if (ir < 0) ir = 0; else if (ir > 512) ir = 512;
									int ig = gFixed >> 8; if (ig < 0) ig = 0; else if (ig > 512) ig = 512;
									int ib = bFixed >> 8; if (ib < 0) ib = 0; else if (ib > 512) ib = 512;
									uint32_t ob = ((outColor & 0xff) * static_cast<uint32_t>(ib)) >> 8;
									uint32_t og = (((outColor >> 8) & 0xff) * static_cast<uint32_t>(ig)) >> 8;
									uint32_t or_ = (((outColor >> 16) & 0xff) * static_cast<uint32_t>(ir)) >> 8;
									if (ob > 255) ob = 255;
									if (og > 255) og = 255;
									if (or_ > 255) or_ = 255;
									colorRow[x] = 0xff000000u | (or_ << 16) | (og << 8) | ob;
									depthRow[x] = z;
								}
								z += dzdx;
								uFixed += duFixed;
								vFixed += dvFixed;
								rFixed += drFixed;
								gFixed += dgFixed;
								bFixed += dbFixed;
							}
						}
						else if (fastUnlit)
						{
							for (int k = 0; k < runLen; k++, x++)
							{
								if (stencilRow[x] == StencilRef && z <= depthRow[x])
								{
									uint32_t outColor = diffPixels[((vFixed >> 16) & diffVMask) * diffWidth + ((uFixed >> 16) & diffUMask)];
									colorRow[x] = outColor | 0xff000000u;
									depthRow[x] = z;
								}
								z += dzdx;
								uFixed += duFixed;
								vFixed += dvFixed;
							}
						}
						else
						{
							for (int k = 0; k < runLen; k++, x++)
							{
								if (stencilRow[x] == StencilRef && z <= depthRow[x])
								{
									uint32_t texel = SampleTexture(diffMip, uFixed >> 16, vFixed >> 16);
									if (!alphaTest || ((texel >> 24) >= 128))
									{
										uint32_t outColor = texel;
										if (lmMip)
										{
											uint32_t lm = SampleTexture(*lmMip, luFixed >> 16, lvFixed >> 16);
											uint32_t tb = outColor & 0xff;
											uint32_t tg = (outColor >> 8) & 0xff;
											uint32_t tr = (outColor >> 16) & 0xff;
											uint32_t lb = lm & 0xff;
											uint32_t lg = (lm >> 8) & 0xff;
											uint32_t lr = (lm >> 16) & 0xff;
											uint32_t ob = std::min<uint32_t>((tb * lb) >> lmShift, 255);
											uint32_t og = std::min<uint32_t>((tg * lg) >> lmShift, 255);
											uint32_t or_ = std::min<uint32_t>((tr * lr) >> lmShift, 255);
											outColor = (outColor & 0xff000000u) | (or_ << 16) | (og << 8) | ob;
										}
										else if (gouraudLit)
										{
											int ir = std::clamp(rFixed >> 8, 0, 512);
											int ig = std::clamp(gFixed >> 8, 0, 512);
											int ib = std::clamp(bFixed >> 8, 0, 512);
											uint32_t ob = std::min<uint32_t>(((outColor & 0xff) * static_cast<uint32_t>(ib)) >> 8, 255);
											uint32_t og = std::min<uint32_t>((((outColor >> 8) & 0xff) * static_cast<uint32_t>(ig)) >> 8, 255);
											uint32_t or_ = std::min<uint32_t>((((outColor >> 16) & 0xff) * static_cast<uint32_t>(ir)) >> 8, 255);
											outColor = (outColor & 0xff000000u) | (or_ << 16) | (og << 8) | ob;
										}

										if (writeColor)
										{
											colorRow[x] = needsBlend ? BlendPixels(outColor, colorRow[x], polyFlags) : (outColor | 0xff000000u);
										}
										if (writeDepth)
										{
											depthRow[x] = z;
										}
									}
								}

								z += dzdx;
								uFixed += duFixed;
								vFixed += dvFixed;
								luFixed += dluFixed;
								lvFixed += dlvFixed;
								rFixed += drFixed;
								gFixed += dgFixed;
								bFixed += dbFixed;
							}
						}

						invW = invWEnd;
						uow += dudx * runLen;
						vow += dvdx * runLen;
						luow += dludx * runLen;
						lvow += dlvdx * runLen;
					}
				}
			}

			xL += dxLdy;
			xR += dxRdy;
			rowZBase += dzdy;
			rowWBase += dwdy;
			rowUBase += dudy;
			rowVBase += dvdy;
			rowLUBase += dludy;
			rowLVBase += dlvdy;
			rowRBase += drdy;
			rowGBase += dgdy;
			rowBBase += dbdy;
		}
	};

	float dxLongDy = (vBot->X - vTop->X) * FastRecip(dyLong);
	float dyTop = vMid->Y - vTop->Y;
	float dyBot = vBot->Y - vMid->Y;
	float xLongAtMid = vTop->X + dyTop * dxLongDy;
	int yMid = FastCeilHalf(vMid->Y);

	if (vMid->X < xLongAtMid)
	{
		// vMid is on the left, vTop->vBot is on the right
		if (dyTop > 1e-6f)
		{
			float dxTopDy = (vMid->X - vTop->X) * FastRecip(dyTop);
			rasterizeHalf(triMinY, yMid - 1, vTop->X, vTop->Y, dxTopDy, vTop->X, vTop->Y, dxLongDy);
		}
		if (dyBot > 1e-6f)
		{
			float dxBotDy = (vBot->X - vMid->X) * FastRecip(dyBot);
			rasterizeHalf(yMid, triMaxY, vMid->X, vMid->Y, dxBotDy, vTop->X, vTop->Y, dxLongDy);
		}
	}
	else
	{
		// vTop->vBot is on the left, vMid is on the right
		if (dyTop > 1e-6f)
		{
			float dxTopDy = (vMid->X - vTop->X) * FastRecip(dyTop);
			rasterizeHalf(triMinY, yMid - 1, vTop->X, vTop->Y, dxLongDy, vTop->X, vTop->Y, dxTopDy);
		}
		if (dyBot > 1e-6f)
		{
			float dxBotDy = (vBot->X - vMid->X) * FastRecip(dyBot);
			rasterizeHalf(yMid, triMaxY, vTop->X, vTop->Y, dxLongDy, vMid->X, vMid->Y, dxBotDy);
		}
	}
}

void SoftRasterizer::DrawStencilPolygon3D(const vec3* pts, int numPts, const mat4& objectToClip, StencilPolygonType type)
{
	if (numPts < 3 || !DepthBuffer || !StencilBuffer)
		return;

	SoftClipVertex inClip[24];
	int count = std::min(numPts, 24);
	for (int i = 0; i < count; i++)
	{
		inClip[i] = {};
		inClip[i].ClipPos = (type == StencilPolygonType::DepthClear)
			? vec4(pts[i].x, pts[i].y, 1.0f, 1.0f)
			: TransformClip(objectToClip, pts[i]);
	}

	SoftClipVertex clipped[32];
	int clippedCount = ClipPolygonToFrustum(inClip, count, clipped);
	if (clippedCount < 3)
		return;

	float halfW = static_cast<float>(ViewX1 - ViewX0) * 0.5f;
	float halfH = static_cast<float>(ViewY1 - ViewY0) * 0.5f;
	float centerX = static_cast<float>(ViewX0) + halfW;
	float centerY = static_cast<float>(ViewY0) + halfH;

	SoftScreenVertex screen[32];
	for (int i = 0; i < clippedCount; i++)
	{
		float w = std::max(clipped[i].ClipPos.w, 0.0001f);
		float invW = 1.0f / w;
		screen[i] = {};
		screen[i].X = centerX + clipped[i].ClipPos.x * invW * halfW;
		screen[i].Y = centerY + clipped[i].ClipPos.y * invW * halfH;
		screen[i].Z = (type == StencilPolygonType::DepthClear) ? 1.0f : std::clamp(clipped[i].ClipPos.z * invW, 0.0f, 1.0f);
		screen[i].InvW = invW;
	}

	for (int i = 1; i + 1 < clippedCount; i++)
		RasterizeStencilTriangle(screen[0], screen[i], screen[i + 1], type);
}

void SoftRasterizer::RasterizeStencilTriangle(const SoftScreenVertex& v0In, const SoftScreenVertex& v1In, const SoftScreenVertex& v2In, StencilPolygonType type)
{
	const SoftScreenVertex* a = &v0In;
	const SoftScreenVertex* b = &v1In;
	const SoftScreenVertex* c = &v2In;
	float area2 = (b->X - a->X) * (c->Y - a->Y) - (c->X - a->X) * (b->Y - a->Y);
	if (std::abs(area2) < 0.001f)
		return;
	if (area2 < 0.0f)
	{
		std::swap(b, c);
		area2 = -area2;
	}

	int minX = std::max(ViewX0, static_cast<int>(std::floor(std::min({ a->X, b->X, c->X }))));
	int maxX = std::min(ViewX1 - 1, static_cast<int>(std::ceil(std::max({ a->X, b->X, c->X }))));
	int minY = std::max(ViewY0, static_cast<int>(std::floor(std::min({ a->Y, b->Y, c->Y }))));
	int maxY = std::min(ViewY1 - 1, static_cast<int>(std::ceil(std::max({ a->Y, b->Y, c->Y }))));
	if (minX > maxX || minY > maxY)
		return;

	float invArea = 1.0f / area2;
	float dzdx = ((b->Z - a->Z) * (c->Y - a->Y) - (c->Z - a->Z) * (b->Y - a->Y)) * invArea;
	float dzdy = ((c->Z - a->Z) * (b->X - a->X) - (b->Z - a->Z) * (c->X - a->X)) * invArea;

	float e0dx = b->Y - c->Y, e0dy = c->X - b->X;
	float e1dx = c->Y - a->Y, e1dy = a->X - c->X;
	float e2dx = a->Y - b->Y, e2dy = b->X - a->X;

	float startX = static_cast<float>(minX) + 0.5f;
	float startY = static_cast<float>(minY) + 0.5f;
	float rowE0 = (b->X - startX) * (c->Y - startY) - (b->Y - startY) * (c->X - startX);
	float rowE1 = (c->X - startX) * (a->Y - startY) - (c->Y - startY) * (a->X - startX);
	float rowE2 = (a->X - startX) * (b->Y - startY) - (a->Y - startY) * (b->X - startX);
	float rowZ = a->Z + dzdx * (startX - a->X) + dzdy * (startY - a->Y);

	for (int y = minY; y <= maxY; y++)
	{
		float e0 = rowE0, e1 = rowE1, e2 = rowE2, z = rowZ;
		float* depthRow = DepthBuffer + static_cast<size_t>(y) * Width;
		uint8_t* stencilRow = StencilBuffer + static_cast<size_t>(y) * Width;

		for (int x = minX; x <= maxX; x++)
		{
			if (e0 >= -1e-4f && e1 >= -1e-4f && e2 >= -1e-4f && stencilRow[x] == StencilRef)
			{
				if (type == StencilPolygonType::Increment)
				{
					if (z <= depthRow[x] && stencilRow[x] < 255)
						stencilRow[x]++;
				}
				else if (type == StencilPolygonType::Decrement)
				{
					depthRow[x] = z;
					if (stencilRow[x] > 0)
						stencilRow[x]--;
				}
				else
				{
					depthRow[x] = 1.0f;
				}
			}
			e0 += e0dx; e1 += e1dx; e2 += e2dx; z += dzdx;
		}
		rowE0 += e0dy; rowE1 += e1dy; rowE2 += e2dy; rowZ += dzdy;
	}
}

void SoftRasterizer::DrawTile2D(
	const SoftCachedTexture* tex,
	float x, float y, float xl, float yl,
	float u, float v, float ul, float vl,
	float z, vec4 color, uint32_t polyFlags)
{
	if (!ColorBuffer || !DepthBuffer || !tex || tex->Mips.empty() || xl <= 0.0f || yl <= 0.0f)
		return;

	int x0 = std::max(ViewX0, static_cast<int>(std::floor(x)));
	int y0 = std::max(ViewY0, static_cast<int>(std::floor(y)));
	int x1 = std::min(ViewX1, static_cast<int>(std::ceil(x + xl)));
	int y1 = std::min(ViewY1, static_cast<int>(std::ceil(y + yl)));
	if (x0 >= x1 || y0 >= y1)
		return;

	const SoftMipLevel& mip = tex->Mips[0];
	float du = ul / xl;
	float dv = vl / yl;

	int cr = std::clamp(static_cast<int>(color.x * 255.0f), 0, 255);
	int cg = std::clamp(static_cast<int>(color.y * 255.0f), 0, 255);
	int cb = std::clamp(static_cast<int>(color.z * 255.0f), 0, 255);
	int ca = std::clamp(static_cast<int>(color.w * 255.0f), 0, 255);
	bool isSubpixel = (polyFlags == PF_SubpixelFont);
	bool modulated = !!(polyFlags & PF_Modulated);
	bool alphaTest = !!(polyFlags & PF_Masked);
	bool writeDepth = !!(polyFlags & PF_Occlude);
	bool needsBlend = !!(polyFlags & (PF_Translucent | PF_Modulated | PF_Highlighted)) || isSubpixel;
	float depthZ = std::clamp(z > 0.0f ? (1.0f - 1.0f / std::max(z, 1.0f)) : 0.0f, 0.0f, 1.0f);

	for (int py = y0; py < y1; py++)
	{
		float fv = v + (static_cast<float>(py) + 0.5f - y) * dv;
		int iv = static_cast<int>(std::floor(fv));
		int sy = mip.IsPOT ? (iv & mip.VMask) : (((iv % mip.Height) + mip.Height) % mip.Height);
		const uint32_t* texRow = mip.Pixels.data() + static_cast<size_t>(sy) * mip.Width;
		uint32_t* dstRow = ColorBuffer + static_cast<size_t>(py) * Width;
		float* zRow = DepthBuffer + static_cast<size_t>(py) * Width;

		int32_t uFixed = static_cast<int32_t>((u + (static_cast<float>(x0) + 0.5f - x) * du) * 65536.0f);
		int32_t duFixed = static_cast<int32_t>(du * 65536.0f);

		for (int px = x0; px < x1; px++)
		{
			int iu = uFixed >> 16;
			int sx = mip.IsPOT ? (iu & mip.UMask) : (((iu % mip.Width) + mip.Width) % mip.Width);
			uFixed += duFixed;

			uint32_t texel = texRow[sx];
			uint32_t ta = (texel >> 24) & 0xff;
			if (alphaTest && ta < 128)
				continue;

			if (isSubpixel)
			{
				uint32_t alpha = (ta * ca) / 255;
				if (alpha == 0)
					continue;
				uint32_t dst = dstRow[px];
				uint32_t invA = 255 - alpha;
				uint32_t ob = ((cb * alpha) + ((dst & 0xff) * invA)) >> 8;
				uint32_t og = ((cg * alpha) + (((dst >> 8) & 0xff) * invA)) >> 8;
				uint32_t or_ = ((cr * alpha) + (((dst >> 16) & 0xff) * invA)) >> 8;
				dstRow[px] = 0xff000000u | (or_ << 16) | (og << 8) | ob;
			}
			else
			{
				uint32_t tinted = texel;
				if (!modulated && (cr != 255 || cg != 255 || cb != 255))
				{
					uint32_t ob = ((texel & 0xff) * cb) >> 8;
					uint32_t og = (((texel >> 8) & 0xff) * cg) >> 8;
					uint32_t or_ = (((texel >> 16) & 0xff) * cr) >> 8;
					tinted = (ta << 24) | (or_ << 16) | (og << 8) | ob;
				}
				dstRow[px] = needsBlend ? BlendPixels(tinted, dstRow[px], polyFlags) : (tinted | 0xff000000u);
				if (writeDepth && depthZ < zRow[px])
					zRow[px] = depthZ;
			}
		}
	}
}

void SoftRasterizer::DrawLine2D(float x1, float y1, float z1, float x2, float y2, float z2, uint32_t colorBGRA, bool depthTest)
{
	(void)z1;
	(void)z2;
	(void)depthTest;
	if (!ColorBuffer)
		return;

	int ix0 = static_cast<int>(std::round(x1));
	int iy0 = static_cast<int>(std::round(y1));
	int ix1 = static_cast<int>(std::round(x2));
	int iy1 = static_cast<int>(std::round(y2));

	int dx = std::abs(ix1 - ix0);
	int sx = (ix0 < ix1) ? 1 : -1;
	int dy = -std::abs(iy1 - iy0);
	int sy = (iy0 < iy1) ? 1 : -1;
	int err = dx + dy;

	while (true)
	{
		if (ix0 >= ViewX0 && ix0 < ViewX1 && iy0 >= ViewY0 && iy0 < ViewY1)
			ColorBuffer[static_cast<size_t>(iy0) * Width + ix0] = colorBGRA | 0xff000000u;

		if (ix0 == ix1 && iy0 == iy1)
			break;
		int e2 = 2 * err;
		if (e2 >= dy) { err += dy; ix0 += sx; }
		if (e2 <= dx) { err += dx; iy0 += sy; }
	}
}

void SoftRasterizer::DrawLine3D(const vec3& p1, const vec3& p2, const mat4& objectToClip, uint32_t colorBGRA, bool depthTest)
{
	vec4 c1 = TransformClip(objectToClip, p1);
	vec4 c2 = TransformClip(objectToClip, p2);
	if (c1.z < 0.0f && c2.z < 0.0f)
		return;
	if (c1.z < 0.0f)
	{
		float t = c1.z / (c1.z - c2.z);
		c1 = c1 + (c2 - c1) * t;
	}
	else if (c2.z < 0.0f)
	{
		float t = c2.z / (c2.z - c1.z);
		c2 = c2 + (c1 - c2) * t;
	}

	float halfW = static_cast<float>(ViewX1 - ViewX0) * 0.5f;
	float halfH = static_cast<float>(ViewY1 - ViewY0) * 0.5f;
	float centerX = static_cast<float>(ViewX0) + halfW;
	float centerY = static_cast<float>(ViewY0) + halfH;

	float iw1 = 1.0f / std::max(c1.w, 0.0001f);
	float iw2 = 1.0f / std::max(c2.w, 0.0001f);

	DrawLine2D(
		centerX + c1.x * iw1 * halfW, centerY + c1.y * iw1 * halfH, c1.z * iw1,
		centerX + c2.x * iw2 * halfW, centerY + c2.y * iw2 * halfH, c2.z * iw2,
		colorBGRA, depthTest);
}

void SoftRasterizer::DrawRect2D(float x1, float y1, float x2, float y2, float z, uint32_t colorBGRA, bool depthTest)
{
	(void)z;
	(void)depthTest;
	if (!ColorBuffer)
		return;

	int ix0 = std::max(ViewX0, static_cast<int>(std::floor(x1)));
	int iy0 = std::max(ViewY0, static_cast<int>(std::floor(y1)));
	int ix1 = std::min(ViewX1, static_cast<int>(std::ceil(x2)) + 1);
	int iy1 = std::min(ViewY1, static_cast<int>(std::ceil(y2)) + 1);
	uint32_t col = colorBGRA | 0xff000000u;

	for (int y = iy0; y < iy1; y++)
	{
		uint32_t* row = ColorBuffer + static_cast<size_t>(y) * Width;
		for (int x = ix0; x < ix1; x++)
			row[x] = col;
	}
}

void SoftRasterizer::ApplyEndFlash(vec4 flashScale, vec4 flashFog)
{
	if (!ColorBuffer || (flashScale == vec4(0.5f, 0.5f, 0.5f, 0.0f) && flashFog == vec4(0.0f)))
		return;

	float alpha = 1.0f - std::min(flashScale.x * 2.0f, 1.0f);
	int invA = std::clamp(static_cast<int>((1.0f - alpha) * 256.0f), 0, 256);
	int fogR = std::clamp(static_cast<int>(flashFog.x * 255.0f), 0, 255);
	int fogG = std::clamp(static_cast<int>(flashFog.y * 255.0f), 0, 255);
	int fogB = std::clamp(static_cast<int>(flashFog.z * 255.0f), 0, 255);

	size_t count = static_cast<size_t>(Width) * static_cast<size_t>(Height);
	for (size_t i = 0; i < count; i++)
	{
		uint32_t p = ColorBuffer[i];
		uint32_t b = std::min<uint32_t>(fogB + (((p & 0xff) * invA) >> 8), 255);
		uint32_t g = std::min<uint32_t>(fogG + ((((p >> 8) & 0xff) * invA) >> 8), 255);
		uint32_t r = std::min<uint32_t>(fogR + ((((p >> 16) & 0xff) * invA) >> 8), 255);
		ColorBuffer[i] = 0xff000000u | (r << 16) | (g << 8) | b;
	}
}
