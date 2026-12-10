#pragma once

#include "GL1Loader.h"
#include "RenderDevice/RenderDevice.h"
#include <list>
#include <unordered_map>
#include <vector>

struct GL1CachedTexture
{
	GLuint TextureID = 0;
	int Width = 1;
	int Height = 1;
	int OrigWidth = 1;
	int OrigHeight = 1;
	float UScale = 1.0f;
	float VScale = 1.0f;
	float PanX = 0.0f;
	float PanY = 0.0f;
	float UMult = 1.0f;
	float VMult = 1.0f;
	float UScaleFactor = 1.0f;
	float VScaleFactor = 1.0f;
	bool IsNPOT = false;
	bool HasMipmaps = false;
	bool Masked = false;
	GLint AppliedMinFilter = 0;
	GLint AppliedMagFilter = 0;
	GLint AppliedWrap = 0;
	size_t VRAMBytes = 0;
	uint64_t LastUsedFrame = 0;
};

class GL1TextureManager
{
public:
	explicit GL1TextureManager(const GL1Functions& gl);
	~GL1TextureManager();

	void BeginFrame(uint64_t frameIndex);
	GL1CachedTexture* GetTexture(TextureInfo* info, bool masked);
	GL1CachedTexture* GetNullTexture();
	void UpdateTextureRect(TextureInfo* info, int x, int y, int w, int h);
	void ClearCache();

	bool SupportsTextureFormat(TextureFormat format) const;
	size_t GetCurrentVRAMUsage() const { return currentVRAMBytes; }
	size_t GetVRAMBudget() const { return vramBudgetBytes; }
	bool ConsumeTextureBoundFlag() { bool f = textureBoundExternally; textureBoundExternally = false; return f; }

	// Pure CPU texture conversion helpers (also unit-tested directly)
	static int NextPowerOfTwo(int v);
	static void DecompressBC1Block(const uint8_t* src, uint32_t* dst, int dstStridePixels);
	static void DecompressBC1Image(const uint8_t* src, int width, int height, std::vector<TextureColor>& dst);
	static void ExpandP8ToRGBA8(const uint8_t* src, int width, int height, int srcPitch, const TextureColor* palette, bool masked, TextureColor* dst);
	static void ConvertBGRA8LMToRGBA8(const TextureColor* src, int width, int height, int srcPitch, TextureColor* dst);
	static void Downsample2xBoxRGBA8(const TextureColor* src, int srcW, int srcH, TextureColor* dst);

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
		GL1CachedTexture Tex;
	};

	void UploadTexture(GL1CachedTexture& tex, const TextureInfo& info, bool masked);
	bool TrySubImageUpdate(GL1CachedTexture& tex, const TextureInfo& info, bool masked);
	void DecodeMipToRGBA8(const TextureInfo& info, const UnrealMipmap& mip, bool masked, std::vector<TextureColor>& out);
	void EnforceVRAMBudget(size_t incomingBytes);
	void TouchEntry(std::list<CacheEntry>::iterator it);

	const GL1Functions& gl;
	GL1CachedTexture nullTexture;
	bool nullCreated = false;

	std::list<CacheEntry> lruList;
	std::unordered_map<CacheKey, std::list<CacheEntry>::iterator, CacheKeyHash> cacheMap;

	std::vector<TextureColor> uploadScratch;
	std::vector<TextureColor> potScratch;

	size_t currentVRAMBytes = 0;
	size_t vramBudgetBytes = 32 * 1024 * 1024;
	uint64_t currentFrame = 0;
	bool textureBoundExternally = false;
};
