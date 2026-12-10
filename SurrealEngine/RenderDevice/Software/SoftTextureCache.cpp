
#include "Precomp.h"
#include "SoftTextureCache.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include <algorithm>
#include <cstring>
#ifdef USE_SSE1
#include <xmmintrin.h>
#endif

SoftTextureCache::SoftTextureCache()
{
	nullTexture.Width = 1;
	nullTexture.Height = 1;
	nullTexture.Mips.resize(1);
	nullTexture.Mips[0].Width = 1;
	nullTexture.Mips[0].Height = 1;
	nullTexture.Mips[0].UMask = 0;
	nullTexture.Mips[0].VMask = 0;
	nullTexture.Mips[0].IsPOT = true;
	nullTexture.Mips[0].Pixels = { 0xffffffffu };
	nullTexture.MemoryBytes = 4;
}

SoftTextureCache::~SoftTextureCache()
{
	ClearCache();
}

void SoftTextureCache::BeginFrame(uint64_t frameIndex)
{
	currentFrame = frameIndex;
}

static inline uint32_t PackBGRA8(uint8_t b, uint8_t g, uint8_t r, uint8_t a)
{
	return static_cast<uint32_t>(b) |
		(static_cast<uint32_t>(g) << 8) |
		(static_cast<uint32_t>(r) << 16) |
		(static_cast<uint32_t>(a) << 24);
}

void SoftTextureCache::DecompressBC1BlockBGRA(const uint8_t* src, uint32_t* dst, int dstStridePixels)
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
	colors[0] = PackBGRA8(b0, g0, r0, 255);
	colors[1] = PackBGRA8(b1, g1, r1, 255);

	if (c0 > c1)
	{
		colors[2] = PackBGRA8(
			static_cast<uint8_t>((2 * b0 + b1) / 3),
			static_cast<uint8_t>((2 * g0 + g1) / 3),
			static_cast<uint8_t>((2 * r0 + r1) / 3),
			255);
		colors[3] = PackBGRA8(
			static_cast<uint8_t>((b0 + 2 * b1) / 3),
			static_cast<uint8_t>((g0 + 2 * g1) / 3),
			static_cast<uint8_t>((r0 + 2 * r1) / 3),
			255);
	}
	else
	{
		colors[2] = PackBGRA8(
			static_cast<uint8_t>((b0 + b1) / 2),
			static_cast<uint8_t>((g0 + g1) / 2),
			static_cast<uint8_t>((r0 + r1) / 2),
			255);
		colors[3] = 0;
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

bool SoftTextureCache::SupportsTextureFormat(TextureFormat format) const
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

SoftCachedTexture* SoftTextureCache::GetNullTexture()
{
	return &nullTexture;
}

void SoftTextureCache::TouchEntry(std::list<CacheEntry>::iterator it)
{
	it->Tex.LastUsedFrame = currentFrame;
	if (it != lruList.begin())
		lruList.splice(lruList.begin(), lruList, it);
}

void SoftTextureCache::EnforceMemoryBudget(size_t incomingBytes)
{
	while (currentMemoryBytes + incomingBytes > memoryBudgetBytes && !lruList.empty())
	{
		auto lastIt = std::prev(lruList.end());
		if (lastIt->Tex.LastUsedFrame == currentFrame && lruList.size() <= 4)
			break;

		currentMemoryBytes -= std::min(currentMemoryBytes, lastIt->Tex.MemoryBytes);
		cacheMap.erase(lastIt->Key);
		lruList.pop_back();
	}
}

SoftCachedTexture* SoftTextureCache::GetTexture(TextureInfo* info, bool masked)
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

		BuildTexture(entry.Tex, *info, masked);

		lruList.push_front(std::move(entry));
		cacheMap[key] = lruList.begin();
		it = cacheMap.find(key);
	}
	else
	{
		TouchEntry(it->second);
		if (info->bRealtimeChanged)
		{
			info->bRealtimeChanged = false;
			BuildTexture(it->second->Tex, *info, masked);
		}
	}

	SoftCachedTexture& tex = it->second->Tex;
	tex.UScale = info->UScale;
	tex.VScale = info->VScale;
	tex.PanX = info->Pan.x;
	tex.PanY = info->Pan.y;
	tex.UMult = (info->UScale != 0.0f && info->USize > 0) ? (1.0f / (info->UScale * info->USize)) : 1.0f;
	tex.VMult = (info->VScale != 0.0f && info->VSize > 0) ? (1.0f / (info->VScale * info->VSize)) : 1.0f;
	return &tex;
}

void SoftTextureCache::UpdateTextureRect(TextureInfo* info, int x, int y, int w, int h)
{
	if (!info || info->NumMips < 1 || info->Mips[0].Data.empty())
		return;

	CacheKey key{ info->CacheID, false };
	auto it = cacheMap.find(key);
	if (it == cacheMap.end())
		return;

	SoftCachedTexture& tex = it->second->Tex;
	if (tex.Mips.empty() || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > tex.Mips[0].Width || y + h > tex.Mips[0].Height)
		return;

	const UnrealMipmap& srcMip = info->Mips[0];
	SoftMipLevel& dstMip = tex.Mips[0];

	if (info->Format == TextureFormat::P8 && info->Palette)
	{
		for (int row = 0; row < h; row++)
		{
			const uint8_t* srcRow = srcMip.Data.data() + (y + row) * srcMip.Width + x;
			uint32_t* dstRow = dstMip.Pixels.data() + (y + row) * dstMip.Width + x;
			for (int col = 0; col < w; col++)
			{
				TextureColor c = info->Palette[srcRow[col]];
				dstRow[col] = PackBGRA8(c.B, c.G, c.R, 255);
			}
		}
	}
	else if (info->Format == TextureFormat::BGRA8_LM)
	{
		for (int row = 0; row < h; row++)
		{
			const TextureColor* srcRow = reinterpret_cast<const TextureColor*>(srcMip.Data.data()) + (y + row) * srcMip.Width + x;
			uint32_t* dstRow = dstMip.Pixels.data() + (y + row) * dstMip.Width + x;
			for (int col = 0; col < w; col++)
			{
				// Note: BGRA8_LM stores bytes in B,G,R,A order (which map to TextureColor R,G,B,A fields directly in raw byte order)
				const TextureColor& s = srcRow[col];
				uint8_t b = static_cast<uint8_t>(std::min<int>(s.R << 1, 255));
				uint8_t g = static_cast<uint8_t>(std::min<int>(s.G << 1, 255));
				uint8_t r = static_cast<uint8_t>(std::min<int>(s.B << 1, 255));
				uint8_t a = static_cast<uint8_t>(std::min<int>(s.A << 1, 255));
				dstRow[col] = PackBGRA8(b, g, r, a);
			}
		}
	}
	else if (info->Format == TextureFormat::BGRA8)
	{
		for (int row = 0; row < h; row++)
		{
			const uint32_t* srcRow = reinterpret_cast<const uint32_t*>(srcMip.Data.data()) + (y + row) * srcMip.Width + x;
			uint32_t* dstRow = dstMip.Pixels.data() + (y + row) * dstMip.Width + x;
			std::memcpy(dstRow, srcRow, static_cast<size_t>(w) * 4);
		}
	}
	else
	{
		BuildTexture(tex, *info, false);
	}

	info->bRealtimeChanged = false;
}

void SoftTextureCache::BuildTexture(SoftCachedTexture& tex, const TextureInfo& info, bool masked)
{
	if (tex.MemoryBytes > 0)
	{
		currentMemoryBytes -= std::min(currentMemoryBytes, tex.MemoryBytes);
		tex.MemoryBytes = 0;
	}
	tex.Mips.clear();

	if (info.NumMips <= 0 || !info.Mips || info.USize <= 0 || info.VSize <= 0 || info.Mips[0].Data.empty())
	{
		tex.Width = 1;
		tex.Height = 1;
		tex.Mips.push_back(nullTexture.Mips[0]);
		tex.MemoryBytes = 4;
		currentMemoryBytes += 4;
		return;
	}

	tex.Width = std::max(1, info.USize);
	tex.Height = std::max(1, info.VSize);

	size_t totalBytes = 0;
	for (int m = 0; m < info.NumMips; m++)
	{
		const UnrealMipmap& srcMip = info.Mips[m];
		if (srcMip.Width <= 0 || srcMip.Height <= 0 || srcMip.Data.empty())
			break;

		SoftMipLevel level;
		level.Width = srcMip.Width;
		level.Height = srcMip.Height;
		level.IsPOT = IsPowerOfTwo(level.Width) && IsPowerOfTwo(level.Height);
		level.UMask = level.IsPOT ? (level.Width - 1) : 0;
		level.VMask = level.IsPOT ? (level.Height - 1) : 0;

		size_t count = static_cast<size_t>(level.Width) * static_cast<size_t>(level.Height);
		level.Pixels.resize(count);

		switch (info.Format)
		{
		case TextureFormat::P8:
			if (!info.Palette)
			{
				std::fill(level.Pixels.begin(), level.Pixels.end(), 0xffffffffu);
			}
			else if (masked)
			{
				for (size_t i = 0; i < count; i++)
				{
					uint8_t idx = srcMip.Data[i];
					if (idx == 0)
					{
						level.Pixels[i] = 0;
					}
					else
					{
						TextureColor c = info.Palette[idx];
						level.Pixels[i] = PackBGRA8(c.B, c.G, c.R, 255);
					}
				}
			}
			else
			{
				for (size_t i = 0; i < count; i++)
				{
					TextureColor c = info.Palette[srcMip.Data[i]];
					level.Pixels[i] = PackBGRA8(c.B, c.G, c.R, 255);
				}
			}
			break;

		case TextureFormat::BGRA8_LM:
		{
			const uint8_t* src = srcMip.Data.data();
			for (size_t i = 0; i < count; i++)
			{
				uint8_t b = static_cast<uint8_t>(std::min<int>(src[i * 4 + 0] << 1, 255));
				uint8_t g = static_cast<uint8_t>(std::min<int>(src[i * 4 + 1] << 1, 255));
				uint8_t r = static_cast<uint8_t>(std::min<int>(src[i * 4 + 2] << 1, 255));
				uint8_t a = static_cast<uint8_t>(std::min<int>(src[i * 4 + 3] << 1, 255));
				level.Pixels[i] = PackBGRA8(b, g, r, a);
			}
			break;
		}

		case TextureFormat::BGRA8:
			std::memcpy(level.Pixels.data(), srcMip.Data.data(), std::min(srcMip.Data.size(), count * 4));
			break;

		case TextureFormat::RGB8:
		{
			const uint8_t* src = srcMip.Data.data();
			for (size_t i = 0; i < count; i++)
				level.Pixels[i] = PackBGRA8(src[i * 3 + 2], src[i * 3 + 1], src[i * 3 + 0], 255);
			break;
		}

		case TextureFormat::R5G6B5:
		{
			const uint16_t* src = reinterpret_cast<const uint16_t*>(srcMip.Data.data());
			for (size_t i = 0; i < count; i++)
			{
				uint16_t p = src[i];
				uint8_t r = static_cast<uint8_t>(((p >> 11) & 0x1f) * 255 / 31);
				uint8_t g = static_cast<uint8_t>(((p >> 5) & 0x3f) * 255 / 63);
				uint8_t b = static_cast<uint8_t>((p & 0x1f) * 255 / 31);
				level.Pixels[i] = PackBGRA8(b, g, r, 255);
			}
			break;
		}

		case TextureFormat::RGBA32_F:
		{
			const float* src = reinterpret_cast<const float*>(srcMip.Data.data());
#ifdef USE_SSE1
			__m128 scale255 = _mm_set1_ps(255.0f);
			__m128 zero = _mm_setzero_ps();
			for (size_t i = 0; i < count; i++)
			{
				__m128 v = _mm_mul_ps(_mm_loadu_ps(src + i * 4), scale255);
				v = _mm_min_ps(_mm_max_ps(v, zero), scale255);
				uint32_t r = static_cast<uint32_t>(_mm_cvtt_ss2si(v));
				uint32_t g = static_cast<uint32_t>(_mm_cvtt_ss2si(_mm_shuffle_ps(v, v, _MM_SHUFFLE(1, 1, 1, 1))));
				uint32_t b = static_cast<uint32_t>(_mm_cvtt_ss2si(_mm_shuffle_ps(v, v, _MM_SHUFFLE(2, 2, 2, 2))));
				uint32_t a = static_cast<uint32_t>(_mm_cvtt_ss2si(_mm_shuffle_ps(v, v, _MM_SHUFFLE(3, 3, 3, 3))));
				level.Pixels[i] = b | (g << 8) | (r << 16) | (a << 24);
			}
#else
			for (size_t i = 0; i < count; i++)
			{
				uint8_t r = static_cast<uint8_t>(std::clamp(src[i * 4 + 0] * 255.0f, 0.0f, 255.0f));
				uint8_t g = static_cast<uint8_t>(std::clamp(src[i * 4 + 1] * 255.0f, 0.0f, 255.0f));
				uint8_t b = static_cast<uint8_t>(std::clamp(src[i * 4 + 2] * 255.0f, 0.0f, 255.0f));
				uint8_t a = static_cast<uint8_t>(std::clamp(src[i * 4 + 3] * 255.0f, 0.0f, 255.0f));
				level.Pixels[i] = PackBGRA8(b, g, r, a);
			}
#endif
			break;
		}

		case TextureFormat::BC1:
		{
			int bxCount = (level.Width + 3) / 4;
			int byCount = (level.Height + 3) / 4;
			uint32_t blockPixels[16];
			for (int by = 0; by < byCount; by++)
			{
				for (int bx = 0; bx < bxCount; bx++)
				{
					size_t blockOffset = (static_cast<size_t>(by) * bxCount + bx) * 8;
					if (blockOffset + 8 > srcMip.Data.size())
						break;
					DecompressBC1BlockBGRA(srcMip.Data.data() + blockOffset, blockPixels, 4);
					int copyW = std::min(4, level.Width - bx * 4);
					int copyH = std::min(4, level.Height - by * 4);
					for (int y = 0; y < copyH; y++)
					{
						uint32_t* outRow = level.Pixels.data() + (by * 4 + y) * level.Width + bx * 4;
						std::memcpy(outRow, blockPixels + y * 4, static_cast<size_t>(copyW) * 4);
					}
				}
			}
			break;
		}

		default:
			std::fill(level.Pixels.begin(), level.Pixels.end(), 0xffffffffu);
			break;
		}

		totalBytes += count * 4;
		tex.Mips.push_back(std::move(level));
	}

	EnforceMemoryBudget(totalBytes);
	tex.MemoryBytes = totalBytes;
	currentMemoryBytes += totalBytes;
}

void SoftTextureCache::ClearCache()
{
	lruList.clear();
	cacheMap.clear();
	currentMemoryBytes = 0;
}
