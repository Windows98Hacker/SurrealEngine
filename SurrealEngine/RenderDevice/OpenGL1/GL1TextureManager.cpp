
#include "Precomp.h"
#include "GL1TextureManager.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include <algorithm>
#include <cstring>
#ifdef USE_SSE1
#include <xmmintrin.h>
#endif

GL1TextureManager::GL1TextureManager(const GL1Functions& gl) : gl(gl)
{
	vramBudgetBytes = gl.Caps.IsSavageGPU ? (12u * 1024u * 1024u) : (32u * 1024u * 1024u);
}

GL1TextureManager::~GL1TextureManager()
{
	ClearCache();
	if (nullCreated && nullTexture.TextureID != 0)
	{
		glDeleteTextures(1, &nullTexture.TextureID);
		nullTexture.TextureID = 0;
		nullCreated = false;
	}
}

void GL1TextureManager::BeginFrame(uint64_t frameIndex)
{
	currentFrame = frameIndex;
}

int GL1TextureManager::NextPowerOfTwo(int v)
{
	if (v <= 1)
		return 1;
	int p = 1;
	while (p < v && p < (1 << 15))
		p <<= 1;
	return p;
}

static inline uint32_t PackRGBA8(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
	return static_cast<uint32_t>(r) |
		(static_cast<uint32_t>(g) << 8) |
		(static_cast<uint32_t>(b) << 16) |
		(static_cast<uint32_t>(a) << 24);
}

void GL1TextureManager::DecompressBC1Block(const uint8_t* src, uint32_t* dst, int dstStridePixels)
{
	uint16_t c0 = static_cast<uint16_t>(src[0]) | (static_cast<uint16_t>(src[1]) << 8);
	uint16_t c1 = static_cast<uint16_t>(src[2]) | (static_cast<uint16_t>(src[3]) << 8);

	uint8_t r0 = static_cast<uint8_t>(((c0 >> 11) & 0x1f) * 255 / 31);
	uint8_t g0 = static_cast<uint8_t>(((c0 >> 5) & 0x3f) * 255 / 63);
	uint8_t b0 = static_cast<uint8_t>((c0 & 0x1f) * 255 / 31);

	uint8_t r1 = static_cast<uint8_t>(((c1 >> 11) & 0x1f) * 255 / 31);
	uint8_t g1 = static_cast<uint8_t>(((c1 >> 5) & 0x3f) * 255 / 63);
	uint8_t b1 = static_cast<uint8_t>((c1 & 0x1f) * 255 / 31);

	uint32_t colors[4];
	colors[0] = PackRGBA8(r0, g0, b0, 255);
	colors[1] = PackRGBA8(r1, g1, b1, 255);

	if (c0 > c1)
	{
		colors[2] = PackRGBA8(
			static_cast<uint8_t>((2 * r0 + r1) / 3),
			static_cast<uint8_t>((2 * g0 + g1) / 3),
			static_cast<uint8_t>((2 * b0 + b1) / 3),
			255);
		colors[3] = PackRGBA8(
			static_cast<uint8_t>((r0 + 2 * r1) / 3),
			static_cast<uint8_t>((g0 + 2 * g1) / 3),
			static_cast<uint8_t>((b0 + 2 * b1) / 3),
			255);
	}
	else
	{
		colors[2] = PackRGBA8(
			static_cast<uint8_t>((r0 + r1) / 2),
			static_cast<uint8_t>((g0 + g1) / 2),
			static_cast<uint8_t>((b0 + b1) / 2),
			255);
		colors[3] = 0; // Transparent black (1-bit alpha)
	}

	uint32_t indices = static_cast<uint32_t>(src[4]) |
		(static_cast<uint32_t>(src[5]) << 8) |
		(static_cast<uint32_t>(src[6]) << 16) |
		(static_cast<uint32_t>(src[7]) << 24);

	for (int y = 0; y < 4; y++)
	{
		uint32_t* row = dst + y * dstStridePixels;
		for (int x = 0; x < 4; x++)
		{
			row[x] = colors[indices & 3];
			indices >>= 2;
		}
	}
}

void GL1TextureManager::DecompressBC1Image(const uint8_t* src, int width, int height, std::vector<TextureColor>& dst)
{
	dst.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
	int bxCount = (width + 3) / 4;
	int byCount = (height + 3) / 4;
	uint32_t blockPixels[16];

	for (int by = 0; by < byCount; by++)
	{
		for (int bx = 0; bx < bxCount; bx++)
		{
			DecompressBC1Block(src + (static_cast<size_t>(by) * bxCount + bx) * 8, blockPixels, 4);
			int copyW = std::min(4, width - bx * 4);
			int copyH = std::min(4, height - by * 4);
			for (int y = 0; y < copyH; y++)
			{
				uint32_t* outRow = reinterpret_cast<uint32_t*>(dst.data()) + (by * 4 + y) * width + bx * 4;
				std::memcpy(outRow, blockPixels + y * 4, static_cast<size_t>(copyW) * sizeof(uint32_t));
			}
		}
	}
}

void GL1TextureManager::ExpandP8ToRGBA8(const uint8_t* src, int width, int height, int srcPitch, const TextureColor* palette, bool masked, TextureColor* dst)
{
	if (!palette)
	{
		std::memset(dst, 0xff, static_cast<size_t>(width) * static_cast<size_t>(height) * sizeof(TextureColor));
		return;
	}

	if (masked)
	{
		const TextureColor transparent(0, 0, 0, 0);
		for (int y = 0; y < height; y++)
		{
			const uint8_t* row = src + y * srcPitch;
			for (int x = 0; x < width; x++)
			{
				uint8_t idx = row[x];
				if (idx == 0)
				{
					*dst++ = transparent;
				}
				else
				{
					TextureColor c = palette[idx];
					c.A = 255;
					*dst++ = c;
				}
			}
		}
	}
	else
	{
		for (int y = 0; y < height; y++)
		{
			const uint8_t* row = src + y * srcPitch;
			for (int x = 0; x < width; x++)
			{
				TextureColor c = palette[row[x]];
				c.A = 255;
				*dst++ = c;
			}
		}
	}
}

void GL1TextureManager::ConvertBGRA8LMToRGBA8(const TextureColor* src, int width, int height, int srcPitch, TextureColor* dst)
{
	for (int y = 0; y < height; y++)
	{
		const TextureColor* row = src + y * srcPitch;
		for (int x = 0; x < width; x++)
		{
			TextureColor s = row[x];
			dst->R = static_cast<uint8_t>(std::min<int>(s.B << 1, 255));
			dst->G = static_cast<uint8_t>(std::min<int>(s.G << 1, 255));
			dst->B = static_cast<uint8_t>(std::min<int>(s.R << 1, 255));
			dst->A = static_cast<uint8_t>(std::min<int>(s.A << 1, 255));
			dst++;
		}
	}
}

void GL1TextureManager::Downsample2xBoxRGBA8(const TextureColor* src, int srcW, int srcH, TextureColor* dst)
{
	int dstW = std::max(1, srcW >> 1);
	int dstH = std::max(1, srcH >> 1);
	for (int y = 0; y < dstH; y++)
	{
		int sy0 = std::min(y * 2, srcH - 1);
		int sy1 = std::min(y * 2 + 1, srcH - 1);
		for (int x = 0; x < dstW; x++)
		{
			int sx0 = std::min(x * 2, srcW - 1);
			int sx1 = std::min(x * 2 + 1, srcW - 1);
			const TextureColor& c00 = src[sy0 * srcW + sx0];
			const TextureColor& c10 = src[sy0 * srcW + sx1];
			const TextureColor& c01 = src[sy1 * srcW + sx0];
			const TextureColor& c11 = src[sy1 * srcW + sx1];
			TextureColor out;
			out.R = static_cast<uint8_t>((c00.R + c10.R + c01.R + c11.R) >> 2);
			out.G = static_cast<uint8_t>((c00.G + c10.G + c01.G + c11.G) >> 2);
			out.B = static_cast<uint8_t>((c00.B + c10.B + c01.B + c11.B) >> 2);
			out.A = static_cast<uint8_t>((c00.A + c10.A + c01.A + c11.A) >> 2);
			dst[y * dstW + x] = out;
		}
	}
}

static void CopyBGRA8ToRGBA8(const TextureColor* src, int width, int height, int srcPitch, TextureColor* dst)
{
	for (int y = 0; y < height; y++)
	{
		const TextureColor* row = src + y * srcPitch;
		for (int x = 0; x < width; x++)
		{
			TextureColor s = row[x];
			*dst++ = TextureColor(s.B, s.G, s.R, s.A);
		}
	}
}

bool GL1TextureManager::SupportsTextureFormat(TextureFormat format) const
{
	switch (format)
	{
	case TextureFormat::P8:
	case TextureFormat::BGRA8_LM:
	case TextureFormat::R5G6B5:
	case TextureFormat::BC1:
	case TextureFormat::RGB8:
	case TextureFormat::BGRA8:
	case TextureFormat::RGBA32_F:
		return true;
	default:
		return false;
	}
}

GL1CachedTexture* GL1TextureManager::GetNullTexture()
{
	if (!nullCreated)
	{
		glGenTextures(1, &nullTexture.TextureID);
		glBindTexture(GL_TEXTURE_2D, nullTexture.TextureID);
		uint32_t white = 0xffffffffu;
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		nullTexture.Width = 1;
		nullTexture.Height = 1;
		nullTexture.OrigWidth = 1;
		nullTexture.OrigHeight = 1;
		nullTexture.UScaleFactor = 1.0f;
		nullTexture.VScaleFactor = 1.0f;
		nullCreated = true;
	}
	return &nullTexture;
}

void GL1TextureManager::TouchEntry(std::list<CacheEntry>::iterator it)
{
	it->Tex.LastUsedFrame = currentFrame;
	if (it != lruList.begin())
		lruList.splice(lruList.begin(), lruList, it);
}

void GL1TextureManager::EnforceVRAMBudget(size_t incomingBytes)
{
	while (currentVRAMBytes + incomingBytes > vramBudgetBytes && !lruList.empty())
	{
		auto lastIt = std::prev(lruList.end());
		if (lastIt->Tex.LastUsedFrame == currentFrame && lruList.size() <= 4)
			break;

		if (lastIt->Tex.TextureID != 0)
			glDeleteTextures(1, &lastIt->Tex.TextureID);

		currentVRAMBytes -= std::min(currentVRAMBytes, lastIt->Tex.VRAMBytes);
		cacheMap.erase(lastIt->Key);
		lruList.pop_back();
	}
}

GL1CachedTexture* GL1TextureManager::GetTexture(TextureInfo* info, bool masked)
{
	if (!info)
		return GetNullTexture();

	if (info->Texture && (info->Texture->PolyFlags() & PF_Masked))
		masked = true;
	if (info->Format != TextureFormat::P8)
		masked = false;

	CacheKey key{ info->CacheID, masked };
	auto it = cacheMap.find(key);
	if (it == cacheMap.end())
	{
		CacheEntry entry;
		entry.Key = key;
		entry.Tex.Masked = masked;
		entry.Tex.LastUsedFrame = currentFrame;
		glGenTextures(1, &entry.Tex.TextureID);

		UploadTexture(entry.Tex, *info, masked);
		textureBoundExternally = true;

		lruList.push_front(entry);
		cacheMap[key] = lruList.begin();
		it = cacheMap.find(key);
	}
	else
	{
		TouchEntry(it->second);
		if (info->bRealtimeChanged)
		{
			info->bRealtimeChanged = false;
			if (!TrySubImageUpdate(it->second->Tex, *info, masked))
				UploadTexture(it->second->Tex, *info, masked);
			textureBoundExternally = true;
		}
	}

	GL1CachedTexture& tex = it->second->Tex;
	tex.UScale = info->UScale;
	tex.VScale = info->VScale;
	tex.PanX = info->Pan.x;
	tex.PanY = info->Pan.y;
	tex.UMult = (info->UScale != 0.0f && info->USize > 0) ? (tex.UScaleFactor / (info->UScale * info->USize)) : 1.0f;
	tex.VMult = (info->VScale != 0.0f && info->VSize > 0) ? (tex.VScaleFactor / (info->VScale * info->VSize)) : 1.0f;
	return &tex;
}

void GL1TextureManager::UpdateTextureRect(TextureInfo* info, int x, int y, int w, int h)
{
	if (!info || info->NumMips < 1 || info->Mips[0].Data.empty())
		return;

	CacheKey key{ info->CacheID, false };
	auto it = cacheMap.find(key);
	if (it == cacheMap.end())
		return;

	GL1CachedTexture& tex = it->second->Tex;
	if (tex.TextureID == 0 || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > tex.OrigWidth || y + h > tex.OrigHeight)
		return;

	if (tex.OrigWidth != info->USize || tex.OrigHeight != info->VSize)
	{
		UploadTexture(tex, *info, false);
		info->bRealtimeChanged = false;
		return;
	}

	const UnrealMipmap& mip0 = info->Mips[0];
	size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
	uploadScratch.resize(pixelCount);

	if (info->Format == TextureFormat::P8)
	{
		ExpandP8ToRGBA8(mip0.Data.data() + x + y * mip0.Width, w, h, mip0.Width, info->Palette, false, uploadScratch.data());
	}
	else if (info->Format == TextureFormat::BGRA8_LM)
	{
		const TextureColor* src = reinterpret_cast<const TextureColor*>(mip0.Data.data()) + x + y * mip0.Width;
		ConvertBGRA8LMToRGBA8(src, w, h, mip0.Width, uploadScratch.data());
	}
	else if (info->Format == TextureFormat::BGRA8)
	{
		const TextureColor* src = reinterpret_cast<const TextureColor*>(mip0.Data.data()) + x + y * mip0.Width;
		CopyBGRA8ToRGBA8(src, w, h, mip0.Width, uploadScratch.data());
	}
	else
	{
		UploadTexture(tex, *info, false);
		info->bRealtimeChanged = false;
		return;
	}

	glBindTexture(GL_TEXTURE_2D, tex.TextureID);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, uploadScratch.data());
	textureBoundExternally = true;
	info->bRealtimeChanged = false;
}

void GL1TextureManager::DecodeMipToRGBA8(const TextureInfo& info, const UnrealMipmap& mip, bool masked, std::vector<TextureColor>& out)
{
	int srcW = std::max(1, mip.Width);
	int srcH = std::max(1, mip.Height);
	size_t count = static_cast<size_t>(srcW) * static_cast<size_t>(srcH);
	out.resize(count);

	switch (info.Format)
	{
	case TextureFormat::P8:
		ExpandP8ToRGBA8(mip.Data.data(), srcW, srcH, srcW, info.Palette, masked, out.data());
		break;
	case TextureFormat::BGRA8_LM:
		ConvertBGRA8LMToRGBA8(reinterpret_cast<const TextureColor*>(mip.Data.data()), srcW, srcH, srcW, out.data());
		break;
	case TextureFormat::BGRA8:
		CopyBGRA8ToRGBA8(reinterpret_cast<const TextureColor*>(mip.Data.data()), srcW, srcH, srcW, out.data());
		break;
	case TextureFormat::RGB8:
	{
		const uint8_t* src = mip.Data.data();
		for (size_t i = 0; i < count; i++)
			out[i] = TextureColor(src[i * 3 + 0], src[i * 3 + 1], src[i * 3 + 2], 255);
		break;
	}
	case TextureFormat::R5G6B5:
	{
		const uint16_t* src = reinterpret_cast<const uint16_t*>(mip.Data.data());
		for (size_t i = 0; i < count; i++)
		{
			uint16_t p = src[i];
			out[i] = TextureColor(
				static_cast<uint8_t>(((p >> 11) & 0x1f) * 255 / 31),
				static_cast<uint8_t>(((p >> 5) & 0x3f) * 255 / 63),
				static_cast<uint8_t>((p & 0x1f) * 255 / 31),
				255);
		}
		break;
	}
	case TextureFormat::RGBA32_F:
	{
		const float* src = reinterpret_cast<const float*>(mip.Data.data());
#ifdef USE_SSE1
		__m128 scale255 = _mm_set1_ps(255.0f);
		__m128 zero = _mm_setzero_ps();
		for (size_t i = 0; i < count; i++)
		{
			__m128 v = _mm_mul_ps(_mm_loadu_ps(src + i * 4), scale255);
			v = _mm_min_ps(_mm_max_ps(v, zero), scale255);
			uint8_t r = static_cast<uint8_t>(_mm_cvtt_ss2si(v));
			uint8_t g = static_cast<uint8_t>(_mm_cvtt_ss2si(_mm_shuffle_ps(v, v, _MM_SHUFFLE(1, 1, 1, 1))));
			uint8_t b = static_cast<uint8_t>(_mm_cvtt_ss2si(_mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 2, 2, 2))));
			uint8_t a = static_cast<uint8_t>(_mm_cvtt_ss2si(_mm_shuffle_ps(v, v, _MM_SHUFFLE(3, 3, 3, 3))));
			out[i] = TextureColor(r, g, b, a);
		}
#else
		for (size_t i = 0; i < count; i++)
		{
			out[i] = TextureColor(
				static_cast<uint8_t>(std::clamp(src[i * 4 + 0] * 255.0f, 0.0f, 255.0f)),
				static_cast<uint8_t>(std::clamp(src[i * 4 + 1] * 255.0f, 0.0f, 255.0f)),
				static_cast<uint8_t>(std::clamp(src[i * 4 + 2] * 255.0f, 0.0f, 255.0f)),
				static_cast<uint8_t>(std::clamp(src[i * 4 + 3] * 255.0f, 0.0f, 255.0f)));
		}
#endif
		break;
	}
	case TextureFormat::BC1:
		DecompressBC1Image(mip.Data.data(), srcW, srcH, out);
		break;
	default:
		std::memset(out.data(), 0xff, count * 4);
		break;
	}
}

bool GL1TextureManager::TrySubImageUpdate(GL1CachedTexture& tex, const TextureInfo& info, bool masked)
{
	if (tex.TextureID == 0 || tex.IsNPOT || tex.HasMipmaps || info.NumMips < 1 || !info.Mips || info.Mips[0].Data.empty())
		return false;

	const UnrealMipmap& mip0 = info.Mips[0];
	if (mip0.Width != tex.OrigWidth || mip0.Height != tex.OrigHeight)
		return false;

	if (info.Format != TextureFormat::P8 &&
		info.Format != TextureFormat::BGRA8_LM &&
		info.Format != TextureFormat::BGRA8 &&
		info.Format != TextureFormat::RGBA32_F)
		return false;

	DecodeMipToRGBA8(info, mip0, masked, uploadScratch);
	glBindTexture(GL_TEXTURE_2D, tex.TextureID);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, tex.OrigWidth, tex.OrigHeight, GL_RGBA, GL_UNSIGNED_BYTE, uploadScratch.data());
	return true;
}

void GL1TextureManager::UploadTexture(GL1CachedTexture& tex, const TextureInfo& info, bool masked)
{
	if (tex.VRAMBytes > 0)
	{
		currentVRAMBytes -= std::min(currentVRAMBytes, tex.VRAMBytes);
		tex.VRAMBytes = 0;
	}

	if (info.NumMips <= 0 || !info.Mips || info.USize <= 0 || info.VSize <= 0 || info.Mips[0].Data.empty())
	{
		uint32_t white = 0xffffffffu;
		glBindTexture(GL_TEXTURE_2D, tex.TextureID);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
		tex.Width = 1;
		tex.Height = 1;
		tex.OrigWidth = 1;
		tex.OrigHeight = 1;
		tex.UScaleFactor = 1.0f;
		tex.VScaleFactor = 1.0f;
		tex.IsNPOT = false;
		tex.HasMipmaps = false;
		tex.VRAMBytes = 4;
		currentVRAMBytes += 4;
		return;
	}

	int baseMip = 0;
	int maxDim = gl.Caps.MaxTextureSize;
	while (baseMip + 1 < info.NumMips &&
		(info.Mips[baseMip].Width > maxDim || info.Mips[baseMip].Height > maxDim) &&
		!info.Mips[baseMip + 1].Data.empty())
	{
		baseMip++;
	}

	const UnrealMipmap& mip = info.Mips[baseMip];
	int srcW = std::max(1, mip.Width);
	int srcH = std::max(1, mip.Height);

	int potW = NextPowerOfTwo(srcW);
	int potH = NextPowerOfTwo(srcH);
	bool npot = (potW != srcW) || (potH != srcH);

	if (info.Format == TextureFormat::BC1 && gl.Caps.HasS3TC && !npot && srcW <= maxDim && srcH <= maxDim && srcW >= 4 && srcH >= 4)
	{
		size_t vram = 0;
		int levels = 0;
		for (int m = baseMip; m < info.NumMips; m++)
		{
			const UnrealMipmap& mm = info.Mips[m];
			if (mm.Width < 4 || mm.Height < 4 || mm.Data.empty())
				break;
			vram += mm.Data.size();
			levels++;
		}
		if (levels > 0)
		{
			EnforceVRAMBudget(vram);
			glBindTexture(GL_TEXTURE_2D, tex.TextureID);
			for (int m = 0; m < levels; m++)
			{
				const UnrealMipmap& mm = info.Mips[baseMip + m];
				gl.CompressedTexImage2DARB(GL_TEXTURE_2D, m, GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, mm.Width, mm.Height, 0, static_cast<GLsizei>(mm.Data.size()), mm.Data.data());
			}
			tex.Width = srcW;
			tex.Height = srcH;
			tex.OrigWidth = srcW;
			tex.OrigHeight = srcH;
			tex.UScaleFactor = 1.0f;
			tex.VScaleFactor = 1.0f;
			tex.IsNPOT = false;
			tex.HasMipmaps = (levels > 1);
			tex.VRAMBytes = vram;
			currentVRAMBytes += vram;
			return;
		}
	}

	std::vector<TextureColor> decoded;
	DecodeMipToRGBA8(info, mip, masked, decoded);

	int curW = srcW;
	int curH = srcH;
	while (curW > maxDim || curH > maxDim)
	{
		int nextW = std::max(1, curW >> 1);
		int nextH = std::max(1, curH >> 1);
		std::vector<TextureColor> nextBuf(static_cast<size_t>(nextW) * static_cast<size_t>(nextH));
		Downsample2xBoxRGBA8(decoded.data(), curW, curH, nextBuf.data());
		decoded.swap(nextBuf);
		curW = nextW;
		curH = nextH;
	}

	potW = std::min(NextPowerOfTwo(curW), maxDim);
	potH = std::min(NextPowerOfTwo(curH), maxDim);
	npot = (potW != curW) || (potH != curH);

	if (npot)
	{
		potScratch.assign(static_cast<size_t>(potW) * static_cast<size_t>(potH), TextureColor(0, 0, 0, 0));
		for (int y = 0; y < curH; y++)
		{
			std::memcpy(potScratch.data() + y * potW, decoded.data() + y * curW, static_cast<size_t>(curW) * 4);
			if (curW < potW)
			{
				TextureColor edge = decoded[y * curW + (curW - 1)];
				for (int x = curW; x < potW; x++)
					potScratch[y * potW + x] = edge;
			}
		}
		for (int y = curH; y < potH; y++)
		{
			std::memcpy(potScratch.data() + y * potW, potScratch.data() + (curH - 1) * potW, static_cast<size_t>(potW) * 4);
		}
		decoded.swap(potScratch);
	}

	GLint internalFmt = GL_RGBA8;
	size_t bytesPerPixel = 4;
	if (gl.Caps.Use16BitTextures)
	{
		internalFmt = masked ? GL_RGB5_A1 : (info.Format == TextureFormat::BGRA8 ? GL_RGBA4 : GL_RGB5);
		bytesPerPixel = 2;
	}
	else if (info.Format == TextureFormat::P8 && !masked)
	{
		internalFmt = GL_RGB8;
	}

	size_t vram = static_cast<size_t>(potW) * static_cast<size_t>(potH) * bytesPerPixel;
	EnforceVRAMBudget(vram);

	glBindTexture(GL_TEXTURE_2D, tex.TextureID);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(GL_TEXTURE_2D, 0, internalFmt, potW, potH, 0, GL_RGBA, GL_UNSIGNED_BYTE, decoded.data());

	tex.HasMipmaps = false;
	if (!npot && curW == srcW && curH == srcH && info.NumMips > baseMip + 1 && !info.bRealtimeChanged &&
		(info.Format == TextureFormat::P8 || info.Format == TextureFormat::BGRA8 || info.Format == TextureFormat::BC1))
	{
		int level = 1;
		for (int m = baseMip + 1; m < info.NumMips; m++)
		{
			const UnrealMipmap& mm = info.Mips[m];
			if (mm.Width <= 0 || mm.Height <= 0 || mm.Data.empty())
				break;
			size_t mCount = static_cast<size_t>(mm.Width) * static_cast<size_t>(mm.Height);
			uploadScratch.resize(mCount);
			if (info.Format == TextureFormat::P8)
				ExpandP8ToRGBA8(mm.Data.data(), mm.Width, mm.Height, mm.Width, info.Palette, masked, uploadScratch.data());
			else if (info.Format == TextureFormat::BGRA8)
				CopyBGRA8ToRGBA8(reinterpret_cast<const TextureColor*>(mm.Data.data()), mm.Width, mm.Height, mm.Width, uploadScratch.data());
			else if (info.Format == TextureFormat::BC1)
				DecompressBC1Image(mm.Data.data(), mm.Width, mm.Height, uploadScratch);

			glTexImage2D(GL_TEXTURE_2D, level, internalFmt, mm.Width, mm.Height, 0, GL_RGBA, GL_UNSIGNED_BYTE, uploadScratch.data());
			vram += mCount * bytesPerPixel;
			level++;
		}
		tex.HasMipmaps = (level > 1);
	}

	tex.Width = potW;
	tex.Height = potH;
	tex.OrigWidth = curW;
	tex.OrigHeight = curH;
	tex.UScaleFactor = npot ? (static_cast<float>(curW) / static_cast<float>(potW)) : 1.0f;
	tex.VScaleFactor = npot ? (static_cast<float>(curH) / static_cast<float>(potH)) : 1.0f;
	tex.IsNPOT = npot;
	tex.AppliedMinFilter = 0;
	tex.AppliedMagFilter = 0;
	tex.AppliedWrap = 0;
	tex.VRAMBytes = vram;
	currentVRAMBytes += vram;
}

void GL1TextureManager::ClearCache()
{
	for (auto& entry : lruList)
	{
		if (entry.Tex.TextureID != 0)
			glDeleteTextures(1, &entry.Tex.TextureID);
	}
	lruList.clear();
	cacheMap.clear();
	currentVRAMBytes = 0;
}
