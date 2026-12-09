#pragma once

#include "Math/vec.h"
#include "Math/mat.h"
#include "SoftTextureCache.h"
#include <cstdint>
#include <vector>

struct SoftVertex
{
	vec3 Pos;       // Object-space position (or pre-projected for 2D)
	float U0, V0;   // Diffuse UVs
	float U1, V1;   // Lightmap UVs
	float R, G, B;  // Vertex light color [0..1+]
	float FogR, FogG, FogB, FogA;
};

struct SoftClipVertex
{
	vec4 ClipPos;
	float U0, V0;
	float U1, V1;
	float R, G, B;
	float FogR, FogG, FogB, FogA;
};

struct SoftScreenVertex
{
	float X, Y;
	float Z;    // NDC Z in [0, 1]
	float InvW; // 1 / W
	float U0, V0;
	float U1, V1;
	float R, G, B;
	float FogR, FogG, FogB, FogA;
};

class SoftRasterizer
{
public:
	SoftRasterizer();
	~SoftRasterizer();

	void Resize(int width, int height);
	int GetWidth() const { return Width; }
	int GetHeight() const { return Height; }

	const uint32_t* GetColorBuffer() const { return ColorBuffer; }
	uint32_t* GetColorBuffer() { return ColorBuffer; }

	void Clear(uint32_t clearColor, float clearDepth, uint8_t clearStencil, bool clearColorBuf, bool clearDepthBuf, bool clearStencilBuf);
	void SetViewport(int x, int y, int w, int h);
	void SetStencilRef(int ref) { StencilRef = static_cast<uint8_t>(ref & 0xff); }

	void DrawPolygon3D(
		const SoftVertex* verts,
		int numVerts,
		const mat4& objectToClip,
		const SoftCachedTexture* diffuse,
		const SoftCachedTexture* lightmap,
		const SoftCachedTexture* fogmap,
		uint32_t polyFlags,
		bool lightmapOneX,
		bool gouraudLit,
		bool actorBrighter);

	void DrawStencilPolygon3D(
		const vec3* pts,
		int numPts,
		const mat4& objectToClip,
		StencilPolygonType type);

	void DrawTile2D(
		const SoftCachedTexture* tex,
		float x, float y, float xl, float yl,
		float u, float v, float ul, float vl,
		float z, vec4 color, uint32_t polyFlags);

	void DrawLine3D(const vec3& p1, const vec3& p2, const mat4& objectToClip, uint32_t colorBGRA, bool depthTest);
	void DrawLine2D(float x1, float y1, float z1, float x2, float y2, float z2, uint32_t colorBGRA, bool depthTest);
	void DrawRect2D(float x1, float y1, float x2, float y2, float z, uint32_t colorBGRA, bool depthTest);

	void ApplyEndFlash(vec4 flashScale, vec4 flashFog);

	// SSE1-accelerated transform helper (strictly SSE1 / scalar, no SSE2)
	static vec4 TransformClip(const mat4& m, const vec3& p);

private:
	void FreeBuffers();
	int ClipPolygonToFrustum(const SoftClipVertex* inVerts, int inCount, SoftClipVertex* outVerts);
	void RasterizeTriangle(
		const SoftScreenVertex& v0,
		const SoftScreenVertex& v1,
		const SoftScreenVertex& v2,
		const SoftCachedTexture* diffuse,
		const SoftCachedTexture* lightmap,
		uint32_t polyFlags,
		bool lightmapOneX,
		bool gouraudLit,
		bool actorBrighter);

	void RasterizeStencilTriangle(
		const SoftScreenVertex& v0,
		const SoftScreenVertex& v1,
		const SoftScreenVertex& v2,
		StencilPolygonType type);

	int Width = 0;
	int Height = 0;
	int ViewX0 = 0;
	int ViewY0 = 0;
	int ViewX1 = 0;
	int ViewY1 = 0;

	uint8_t StencilRef = 0;

	uint32_t* ColorBuffer = nullptr;
	float* DepthBuffer = nullptr;
	uint8_t* StencilBuffer = nullptr;
};
