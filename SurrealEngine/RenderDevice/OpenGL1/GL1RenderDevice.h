#pragma once

#include "RenderDevice/RenderDevice.h"
#include "GL1Loader.h"
#include "GL1TextureManager.h"
#include <vector>

class GL1RenderDevice : public RenderDevice
{
public:
	GL1RenderDevice(Widget* viewport);
	~GL1RenderDevice() override;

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

private:
	struct GL1Vertex
	{
		float x, y, z;
		float u0, v0;
		float u1, v1;
		uint8_t r, g, b, a;
	};

	void ApplyPolyFlags(uint32_t polyFlags, bool isTile);
	void BindTextureUnit(int unit, GL1CachedTexture* tex, bool noSmooth, bool clamp);
	void DisableTextureUnit(int unit);
	void ResetTexEnv();
	void SetupMultitextureLightmap();

	GL1Functions gl;
	std::unique_ptr<GL1TextureManager> textures;

	SceneNode* CurrentFrame = nullptr;
	float Aspect = 1.0f;
	float RProjZ = 1.0f;
	float RFX2 = 1.0f;
	float RFY2 = 1.0f;
	mat4 CurrentProjection = mat4::identity();

	vec4 FlashScale = vec4(0.5f, 0.5f, 0.5f, 0.0f);
	vec4 FlashFog = vec4(0.0f);

	int CurrentSizeX = 0;
	int CurrentSizeY = 0;
	int StencilRef = 0;
	bool IsLocked = false;
	uint64_t FrameIndex = 0;

	GLuint BoundTex[2] = { 0, 0 };
	bool UnitEnabled[2] = { false, false };
	int ActiveUnit = 0;

	std::vector<GL1Vertex> vertexScratch;
};
