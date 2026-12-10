
#include "Precomp.h"
#include "SoftRenderDevice.h"
#include "LauncherSettings.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include <surrealwidgets/core/widget.h>
#include <algorithm>
#include <cmath>

static inline uint32_t PackVec4ColorBGRA(const vec4& c)
{
	uint32_t r = static_cast<uint32_t>(std::clamp(c.x * 255.0f, 0.0f, 255.0f));
	uint32_t g = static_cast<uint32_t>(std::clamp(c.y * 255.0f, 0.0f, 255.0f));
	uint32_t b = static_cast<uint32_t>(std::clamp(c.z * 255.0f, 0.0f, 255.0f));
	uint32_t a = static_cast<uint32_t>(std::clamp(c.w * 255.0f, 0.0f, 255.0f));
	return (a << 24) | (r << 16) | (g << 8) | b;
}

SoftRenderDevice::SoftRenderDevice(Widget* viewport)
{
	Viewport = viewport;
	int w = HeadlessWidth;
	int h = HeadlessHeight;
	if (Viewport)
	{
		int nativeW = std::max(1, Viewport->GetNativePixelWidth());
		int nativeH = std::max(1, Viewport->GetNativePixelHeight());
		int scale = LauncherSettings::Get().RenderDevice.GetEffectiveRenderScale(nativeW, nativeH);
		w = std::max(1, nativeW / scale);
		h = std::max(1, nativeH / scale);
	}
	rasterizer.Resize(w, h);
}

SoftRenderDevice::~SoftRenderDevice() = default;

void SoftRenderDevice::ResizeHeadless(int width, int height)
{
	HeadlessWidth = std::max(1, width);
	HeadlessHeight = std::max(1, height);
	rasterizer.Resize(HeadlessWidth, HeadlessHeight);
}

void SoftRenderDevice::Flush(bool AllowPrecache)
{
	(void)AllowPrecache;
	textures.ClearCache();
}

void SoftRenderDevice::Lock(vec4 InFlashScale, vec4 InFlashFog, vec4 ScreenClear, uint8_t* HitData, int* HitSize)
{
	(void)HitData;
	if (HitSize)
		*HitSize = 0;

	int w = HeadlessWidth;
	int h = HeadlessHeight;
	if (Viewport)
	{
		int nativeW = std::max(1, Viewport->GetNativePixelWidth());
		int nativeH = std::max(1, Viewport->GetNativePixelHeight());
		int scale = LauncherSettings::Get().RenderDevice.GetEffectiveRenderScale(nativeW, nativeH);
		w = std::max(1, nativeW / scale);
		h = std::max(1, nativeH / scale);
	}
	rasterizer.Resize(w, h);
	rasterizer.SetViewport(0, 0, w, h);

	FrameIndex++;
	textures.BeginFrame(FrameIndex);

	FlashScale = InFlashScale;
	FlashFog = InFlashFog;

	rasterizer.Clear(PackVec4ColorBGRA(ScreenClear), 1.0f, 0, true, true, true);
	rasterizer.SetStencilRef(0);

	IsLocked = true;
}

void SoftRenderDevice::Unlock(bool Blit)
{
	if (!IsLocked)
		return;

	if (Blit && Viewport)
	{
		Viewport->PresentBitmap(rasterizer.GetWidth(), rasterizer.GetHeight(), rasterizer.GetColorBuffer());
	}

	IsLocked = false;
}

void SoftRenderDevice::DrawComplexSurface(SurfaceInfo& Surface, SurfaceFacet& Facet)
{
	if (Facet.VertexCount < 3)
		return;

	uint32_t polyFlags = ApplyPrecedenceRules(Surface.PolyFlags);
	bool masked = !!(polyFlags & PF_Masked);

	SoftCachedTexture* tex = textures.GetTexture(Surface.Texture, masked);
	SoftCachedTexture* lm = (Surface.LightMap && !(polyFlags & PF_Unlit)) ? textures.GetTexture(Surface.LightMap, false) : nullptr;
	SoftCachedTexture* fog = nullptr;

	vec3 xaxis = Facet.MapCoords.XAxis;
	vec3 yaxis = Facet.MapCoords.YAxis;
	float uDot = dot(xaxis, Facet.MapCoords.Origin);
	float vDot = dot(yaxis, Facet.MapCoords.Origin);

	float uPan = uDot + tex->PanX;
	float vPan = vDot + tex->PanY;
	float lmUPan = lm ? (uDot + lm->PanX - 0.5f * lm->UScale) : 0.0f;
	float lmVPan = lm ? (vDot + lm->PanY - 0.5f * lm->VScale) : 0.0f;

	uint32_t vcount = Facet.VertexCount;
	vertexScratch.resize(vcount);
	for (uint32_t i = 0; i < vcount; i++)
	{
		vec3 pt = Facet.Vertices[i];
		float u = dot(xaxis, pt);
		float v = dot(yaxis, pt);
		SoftVertex& sv = vertexScratch[i];
		sv.Pos = pt;
		sv.U0 = (u - uPan) * tex->UMult;
		sv.V0 = (v - vPan) * tex->VMult;
		sv.U1 = lm ? ((u - lmUPan) * lm->UMult) : 0.0f;
		sv.V1 = lm ? ((v - lmVPan) * lm->VMult) : 0.0f;
		sv.R = 1.0f;
		sv.G = 1.0f;
		sv.B = 1.0f;
		sv.FogR = sv.FogG = sv.FogB = sv.FogA = 0.0f;
	}

	rasterizer.DrawPolygon3D(
		vertexScratch.data(), static_cast<int>(vcount), ObjectToClip,
		tex, lm, fog, polyFlags, LightMode == 1, false, false);
}

void SoftRenderDevice::DrawGouraudPolygon(TextureInfo& Info, const GouraudVertex* Pts, int NumPts, uint32_t PolyFlags)
{
	if (NumPts < 3)
		return;

	PolyFlags = ApplyPrecedenceRules(PolyFlags);
	bool masked = !!(PolyFlags & PF_Masked);
	SoftCachedTexture* tex = textures.GetTexture(&Info, masked);

	bool modulated = !!(PolyFlags & PF_Modulated);
	bool actorBrighter = ((PolyFlags & (PF_Translucent | PF_Modulated)) == 0 && LightMode == 2);

	vertexScratch.resize(static_cast<size_t>(NumPts));
	for (int i = 0; i < NumPts; i++)
	{
		const GouraudVertex& src = Pts[i];
		SoftVertex& dst = vertexScratch[i];
		dst.Pos = src.Point;
		dst.U0 = src.UV.x * tex->UMult;
		dst.V0 = src.UV.y * tex->VMult;
		dst.U1 = 0.0f;
		dst.V1 = 0.0f;
		dst.R = modulated ? 1.0f : src.Light.x;
		dst.G = modulated ? 1.0f : src.Light.y;
		dst.B = modulated ? 1.0f : src.Light.z;
		dst.FogR = src.Fog.x;
		dst.FogG = src.Fog.y;
		dst.FogB = src.Fog.z;
		dst.FogA = src.Fog.w;
	}

	rasterizer.DrawPolygon3D(
		vertexScratch.data(), NumPts, ObjectToClip,
		tex, nullptr, nullptr, PolyFlags, LightMode == 1, !modulated, actorBrighter);
}

void SoftRenderDevice::DrawStencilPolygon(StencilPolygonType type, const vec3* Pts, int NumPts)
{
	rasterizer.DrawStencilPolygon3D(Pts, NumPts, ObjectToClip, type);
}

void SoftRenderDevice::DrawTile(TextureInfo& Info, float X, float Y, float XL, float YL, float U, float V, float UL, float VL, float Z, vec4 Color, vec4 Fog, uint32_t PolyFlags)
{
	(void)Fog;
	PolyFlags = ApplyPrecedenceRules(PolyFlags);
	bool masked = !!(PolyFlags & PF_Masked);
	SoftCachedTexture* tex = textures.GetTexture(&Info, masked);

	if (CurrentFrame)
	{
		X += static_cast<float>(CurrentFrame->XB);
		Y += static_cast<float>(CurrentFrame->YB);
	}

	rasterizer.DrawTile2D(tex, X, Y, XL, YL, U, V, UL, VL, Z, Color, PolyFlags);
}

void SoftRenderDevice::Draw3DLine(vec4 Color, uint32_t LineFlags, vec3 P1, vec3 P2)
{
	if (IsOrtho && CurrentFrame)
	{
		P1.x = P1.x / CurrentFrame->Zoom + CurrentFrame->FX2;
		P1.y = P1.y / CurrentFrame->Zoom + CurrentFrame->FY2;
		P1.z = 1.0f;
		P2.x = P2.x / CurrentFrame->Zoom + CurrentFrame->FX2;
		P2.y = P2.y / CurrentFrame->Zoom + CurrentFrame->FY2;
		P2.z = 1.0f;
		if (std::abs(P2.x - P1.x) + std::abs(P2.y - P1.y) >= 0.2f)
			Draw2DLine(Color, LineFlags, P1, P2);
		else if (IsOrthoLowDetail)
			Draw2DPoint(Color, LINE_None, P1.x - 1, P1.y - 1, P1.x + 1, P1.y + 1, P1.z);
		return;
	}

	rasterizer.DrawLine3D(P1, P2, ObjectToClip, PackVec4ColorBGRA(Color), !!(LineFlags & LINE_DepthCued));
}

void SoftRenderDevice::Draw2DLine(vec4 Color, uint32_t LineFlags, vec3 P1, vec3 P2)
{
	float ox = CurrentFrame ? static_cast<float>(CurrentFrame->XB) : 0.0f;
	float oy = CurrentFrame ? static_cast<float>(CurrentFrame->YB) : 0.0f;
	rasterizer.DrawLine2D(P1.x + ox, P1.y + oy, P1.z, P2.x + ox, P2.y + oy, P2.z, PackVec4ColorBGRA(Color), !!(LineFlags & LINE_DepthCued));
}

void SoftRenderDevice::Draw2DPoint(vec4 Color, uint32_t LineFlags, float X1, float Y1, float X2, float Y2, float Z)
{
	float ox = CurrentFrame ? static_cast<float>(CurrentFrame->XB) : 0.0f;
	float oy = CurrentFrame ? static_cast<float>(CurrentFrame->YB) : 0.0f;
	rasterizer.DrawRect2D(X1 + ox, Y1 + oy, X2 + ox, Y2 + oy, Z, PackVec4ColorBGRA(Color), !!(LineFlags & LINE_DepthCued));
}

void SoftRenderDevice::SetStencilRef(int reference)
{
	rasterizer.SetStencilRef(reference);
}

void SoftRenderDevice::ClearZ()
{
	rasterizer.Clear(0, 1.0f, 0, false, true, false);
}

void SoftRenderDevice::PushHit(const uint8_t* Data, int Count)
{
	(void)Data;
	(void)Count;
}

void SoftRenderDevice::PopHit(int Count, bool bForce)
{
	(void)Count;
	(void)bForce;
}

void SoftRenderDevice::ReadPixels(TextureColor* Pixels)
{
	if (!Pixels)
		return;

	int w = rasterizer.GetWidth();
	int h = rasterizer.GetHeight();
	const uint32_t* src = rasterizer.GetColorBuffer();
	if (!src || w <= 0 || h <= 0)
		return;

	size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
	for (size_t i = 0; i < count; i++)
	{
		uint32_t p = src[i];
		Pixels[i].B = static_cast<uint8_t>(p & 0xff);
		Pixels[i].G = static_cast<uint8_t>((p >> 8) & 0xff);
		Pixels[i].R = static_cast<uint8_t>((p >> 16) & 0xff);
		Pixels[i].A = static_cast<uint8_t>((p >> 24) & 0xff);
	}
}

void SoftRenderDevice::EndFlash()
{
	rasterizer.ApplyEndFlash(FlashScale, FlashFog);
}

void SoftRenderDevice::SetSceneNode(SceneNode* Frame)
{
	CurrentFrame = Frame;
	if (!Frame || Frame->FX <= 0.0f || Frame->FY <= 0.0f)
		return;

	rasterizer.SetViewport(Frame->XB, Frame->YB, Frame->X, Frame->Y);

	float aspect = Frame->FY / Frame->FX;
	float rProjZ = static_cast<float>(std::tan(radians(Frame->FovAngle) * 0.5));
	mat4 proj = mat4::frustum(-rProjZ, rProjZ, -aspect * rProjZ, aspect * rProjZ, 1.0f, 32768.0f, handedness::left, clipzrange::zero_positive_w);
	ObjectToClip = proj * Frame->WorldToView * Frame->ObjectToWorld;
}

void SoftRenderDevice::PrecacheTexture(TextureInfo& Info, uint32_t PolyFlags)
{
	textures.GetTexture(&Info, !!(PolyFlags & PF_Masked));
}

bool SoftRenderDevice::SupportsTextureFormat(TextureFormat Format)
{
	return textures.SupportsTextureFormat(Format);
}

void SoftRenderDevice::UpdateTextureRect(TextureInfo& Info, int U, int V, int UL, int VL)
{
	textures.UpdateTextureRect(&Info, U, V, UL, VL);
}
