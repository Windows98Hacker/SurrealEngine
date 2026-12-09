#pragma once

#include "RenderDevice/RenderDevice.h"
#include <list>
#include <unordered_map>
#include <vector>

struct SoftMipLevel
{
	int Width = 1;
	int Height = 1;
	int UMask = 0;
	int VMask = 0;
	bool IsPOT = true;
	std::vector<uint32_t> Pixels; // 0xAARRGGBB (little-endian BGRA8)
};

struct SoftCachedTexture
{
	std::vector<SoftMipLevel> Mips;
	int Width = 1;
	int Height = 1;
	float UScale = 1.0f;
	float VScale = 1.0f;
	float PanX = 0.0f;
	float PanY = 0.0f;
	float UMult = 1.0f;
	float VMult = 1.0f;
	bool Masked = false;
	size_t MemoryBytes = 0;
	uint64_t LastUsedFrame = 0;
};

class SoftTextureCache
{
public:
	SoftTextureCache();
	~SoftTextureCache();

	void BeginFrame(uint64_t frameIndex);
	SoftCachedTexture* GetTexture(TextureInfo* info, bool masked);
	SoftCachedTexture* GetNullTexture();
	void UpdateTextureRect(TextureInfo* info, int x, int y, int w, int h);
	void ClearCache();

	bool SupportsTextureFormat(TextureFormat format) const;

	static bool IsPowerOfTwo(int v) { return v > 0 && (v & (v - 1)) == 0; }
	static void DecompressBC1BlockBGRA(const uint8_t* src, uint32_t* dst, int dstStridePixels);

private:
	struct CacheKey
	{
		uint64_t CacheID = 0;
		bool Masked = false;
		bool operator==(const CacheKey& other) const { return CacheID == other.CacheID && Masked == other.Masked; }
	};

	struct CacheKeyHash
	{
		size_t operator()(const CacheKey& k) const
		{
			return std::hash<uint64_t>()(k.CacheID) ^ (k.Masked ? 0x9e3779b9u : 0u);
		}
	};

	struct CacheEntry
	{
		CacheKey Key;
		SoftCachedTexture Tex;
	};

	void BuildTexture(SoftCachedTexture& tex, const TextureInfo& info, bool masked);
	void EnforceMemoryBudget(size_t incomingBytes);
	void TouchEntry(std::list<CacheEntry>::iterator it);

	SoftCachedTexture nullTexture;
	std::list<CacheEntry> lruList;
	std::unordered_map<CacheKey, std::list<CacheEntry>::iterator, CacheKeyHash> cacheMap;

	size_t currentMemoryBytes = 0;
	size_t memoryBudgetBytes = 48 * 1024 * 1024;
	uint64_t currentFrame = 0;
};
