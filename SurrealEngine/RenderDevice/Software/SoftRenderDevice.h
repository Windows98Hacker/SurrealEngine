#pragma once

#include "RenderDevice/RenderDevice.h"
#include "SoftTextureCache.h"
#include "SoftRasterizer.h"
#include <vector>

class SoftRenderDevice : public RenderDevice
{
public:
	explicit SoftRenderDevice(Widget* viewport);
	~SoftRenderDevice() override;

	void Flush(bool AllowPrecache) override;
	void Lock(vec4 FlashScale, vec4 FlashFog, vec4 ScreenClear, uint8_t* HitData, int* HitSize) override;
	void Unlock(bool Blit) override;
	void DrawComplexSurface(SurfaceInfo& Surface, SurfaceFacet& Facet) override;
	void DrawGouraudPolygon(TextureInfo& Info, const GouraudVertex* Pts, int NumPts, uint32_t PolyFlags) override;
	void DrawStencilPolygon(StencilPolygonType type, const vec3* Pts, int NumPts) override;
	void DrawTile(TextureInfo& Info, float X, float Y, float XL, float YL, float U, float V, float UL, float VL, float Z, vec4 Color, vec4 Fog, uint32_t PolyFlags) override;
	void Draw3DLine(vec4 Color, uint32_t LineFlags, vec3 P1, vec3 P2) override;
	void Draw2DLine(vec4 Color, uint32_t LineFlags, vec3 P1, vec3 P2) override;
	void Draw2DPoint(vec4 Color, uint32_t LineFlags, float X1, float Y1, float X2, float Y2, float Z) override;
	void SetStencilRef(int reference) override;
	void ClearZ() override;
	void PushHit(const uint8_t* Data, int Count) override;
	void PopHit(int Count, bool bForce) override;
	void ReadPixels(TextureColor* Pixels) override;
	void EndFlash() override;
	void SetSceneNode(SceneNode* Frame) override;
	void PrecacheTexture(TextureInfo& Info, uint32_t PolyFlags) override;
	bool SupportsTextureFormat(TextureFormat Format) override;
	bool SupportsFogmaps() const override { return false; }
	void UpdateTextureRect(TextureInfo& Info, int U, int V, int UL, int VL) override;

	// Helper for headless tests without a Widget
	void ResizeHeadless(int width, int height);

private:
	SoftTextureCache textures;
	SoftRasterizer rasterizer;

	SceneNode* CurrentFrame = nullptr;
	mat4 ObjectToClip = mat4::identity();

	vec4 FlashScale = vec4(0.5f, 0.5f, 0.5f, 0.0f);
	vec4 FlashFog = vec4(0.0f);

	int HeadlessWidth = 640;
	int HeadlessHeight = 480;
	uint64_t FrameIndex = 0;
	bool IsLocked = false;

	std::vector<SoftVertex> vertexScratch;
};
