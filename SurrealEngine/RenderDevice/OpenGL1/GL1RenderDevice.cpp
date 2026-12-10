
#include "Precomp.h"
#include "GL1RenderDevice.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include "Utils/Logger.h"
#include <surrealwidgets/core/widget.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>

GL1RenderDevice::GL1RenderDevice(Widget* viewport)
{
	Viewport = viewport;
	Viewport->CreateGLContext();
	Viewport->MakeGLContextCurrent();

	gl.Initialize(Viewport);
#ifdef __NetBSD__
	if (gl.Caps.IsSoftwareGL && !std::getenv("SURREAL_FORCE_GL1"))
		throw std::runtime_error("Unaccelerated Mesa software GL ('" + gl.Caps.Renderer + "') detected without S3 Savage DRI");
#endif
	textures = std::make_unique<GL1TextureManager>(gl);

	CurrentSizeX = std::max(1, Viewport->GetNativePixelWidth());
	CurrentSizeY = std::max(1, Viewport->GetNativePixelHeight());

	glShadeModel(GL_SMOOTH);
	glHint(GL_PERSPECTIVE_CORRECTION_HINT, gl.Caps.IsSavageGPU ? GL_FASTEST : GL_NICEST);
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);
}

GL1RenderDevice::~GL1RenderDevice()
{
	textures.reset();
}

void GL1RenderDevice::Flush(bool AllowPrecache)
{
	(void)AllowPrecache;
	if (textures)
		textures->ClearCache();
}

void GL1RenderDevice::Lock(vec4 InFlashScale, vec4 InFlashFog, vec4 ScreenClear, uint8_t* HitData, int* HitSize)
{
	(void)HitData;
	if (HitSize)
		*HitSize = 0;

	Viewport->MakeGLContextCurrent();

	CurrentSizeX = std::max(1, Viewport->GetNativePixelWidth());
	CurrentSizeY = std::max(1, Viewport->GetNativePixelHeight());

	FrameIndex++;
	textures->BeginFrame(FrameIndex);

	FlashScale = InFlashScale;
	FlashFog = InFlashFog;

	glViewport(0, 0, CurrentSizeX, CurrentSizeY);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDepthMask(GL_TRUE);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);
	glDisable(GL_CULL_FACE);
	glDisable(GL_BLEND);
	glDisable(GL_ALPHA_TEST);

	if (gl.Caps.StencilBits > 0)
	{
		glEnable(GL_STENCIL_TEST);
		glStencilMask(0xff);
		glClearStencil(0);
	}
	else
	{
		glDisable(GL_STENCIL_TEST);
	}

	glClearColor(ScreenClear.x, ScreenClear.y, ScreenClear.z, ScreenClear.w);
	glClearDepth(1.0);

	GLbitfield clearMask = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;
	if (gl.Caps.StencilBits > 0)
		clearMask |= GL_STENCIL_BUFFER_BIT;
	glClear(clearMask);

	StencilRef = 0;
	BoundTex[0] = 0;
	BoundTex[1] = 0;
	UnitEnabled[0] = false;
	UnitEnabled[1] = false;
	ActiveUnit = 0;
	if (gl.Caps.StencilBits > 0)
	{
		glStencilFunc(GL_EQUAL, 0, 0xff);
		glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
	}

	IsLocked = true;
}

void GL1RenderDevice::Unlock(bool Blit)
{
	if (!IsLocked)
		return;

	DisableTextureUnit(1);
	DisableTextureUnit(0);
	ResetTexEnv();

	if (Blit)
	{
		Viewport->SetGLSwapInterval(UseVSync ? 1 : 0);
		Viewport->SwapGLBuffers();
	}

	IsLocked = false;
}

void GL1RenderDevice::BindTextureUnit(int unit, GL1CachedTexture* tex, bool noSmooth, bool clamp)
{
	if (unit < 0 || unit > 1)
		return;
	if (unit > 0 && !gl.ActiveTextureARB)
		return;

	if (textures->ConsumeTextureBoundFlag())
	{
		BoundTex[0] = 0;
		BoundTex[1] = 0;
	}

	if (ActiveUnit != unit && gl.ActiveTextureARB)
	{
		gl.ActiveTextureARB(GL_TEXTURE0_ARB + unit);
		ActiveUnit = unit;
	}

	if (!UnitEnabled[unit])
	{
		glEnable(GL_TEXTURE_2D);
		UnitEnabled[unit] = true;
	}

	GL1CachedTexture* targetTex = tex ? tex : textures->GetNullTexture();
	GLuint texID = targetTex->TextureID;
	if (BoundTex[unit] != texID)
	{
		glBindTexture(GL_TEXTURE_2D, texID);
		BoundTex[unit] = texID;
	}

	bool hasMips = targetTex->HasMipmaps;
	GLint minFilter = hasMips ? (noSmooth ? GL_NEAREST_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_NEAREST) : (noSmooth ? GL_NEAREST : GL_LINEAR);
	GLint magFilter = noSmooth ? GL_NEAREST : GL_LINEAR;
	GLint wrap = (clamp || targetTex->IsNPOT) ? (gl.Caps.HasClampToEdge ? GL_CLAMP_TO_EDGE : GL_CLAMP) : GL_REPEAT;

	if (targetTex->AppliedMinFilter != minFilter || targetTex->AppliedMagFilter != magFilter || targetTex->AppliedWrap != wrap)
	{
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minFilter);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, magFilter);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
		targetTex->AppliedMinFilter = minFilter;
		targetTex->AppliedMagFilter = magFilter;
		targetTex->AppliedWrap = wrap;
	}
}

void GL1RenderDevice::DisableTextureUnit(int unit)
{
	if (unit < 0 || unit > 1)
		return;
	if (unit > 0 && !gl.ActiveTextureARB)
		return;
	if (!UnitEnabled[unit])
		return;

	if (ActiveUnit != unit && gl.ActiveTextureARB)
	{
		gl.ActiveTextureARB(GL_TEXTURE0_ARB + unit);
		ActiveUnit = unit;
	}
	glDisable(GL_TEXTURE_2D);
	UnitEnabled[unit] = false;
}

void GL1RenderDevice::ResetTexEnv()
{
	if (gl.ActiveTextureARB)
	{
		if (gl.Caps.MaxTextureUnits >= 2)
		{
			if (ActiveUnit != 1)
				gl.ActiveTextureARB(GL_TEXTURE1_ARB);
			glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		}
		gl.ActiveTextureARB(GL_TEXTURE0_ARB);
		ActiveUnit = 0;
	}
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

void GL1RenderDevice::SetupMultitextureLightmap()
{
	if (ActiveUnit != 0)
	{
		gl.ActiveTextureARB(GL_TEXTURE0_ARB);
		ActiveUnit = 0;
	}
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

	gl.ActiveTextureARB(GL_TEXTURE1_ARB);
	ActiveUnit = 1;
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE_ARB);
	glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB_ARB, GL_MODULATE);
	glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB_ARB, GL_PREVIOUS_ARB);
	glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB_ARB, GL_SRC_COLOR);
	glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB_ARB, GL_TEXTURE);
	glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB_ARB, GL_SRC_COLOR);
	glTexEnvf(GL_TEXTURE_ENV, GL_RGB_SCALE_ARB, (LightMode == 1) ? 1.0f : 2.0f);
	gl.ActiveTextureARB(GL_TEXTURE0_ARB);
	ActiveUnit = 0;
}

void GL1RenderDevice::ApplyPolyFlags(uint32_t polyFlags, bool isTile)
{
	if (polyFlags == PF_SubpixelFont)
	{
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		glEnable(GL_ALPHA_TEST);
		glAlphaFunc(GL_GREATER, 0.01f);
		glDepthMask(GL_FALSE);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		return;
	}

	if (polyFlags & PF_Invisible)
	{
		glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
	}
	else
	{
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	}

	if (polyFlags & PF_Translucent)
	{
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
	}
	else if (polyFlags & PF_Modulated)
	{
		glEnable(GL_BLEND);
		glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);
	}
	else if (polyFlags & PF_Highlighted)
	{
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	}
	else
	{
		glDisable(GL_BLEND);
	}

	if (polyFlags & PF_Masked)
	{
		glEnable(GL_ALPHA_TEST);
		glAlphaFunc(GL_GREATER, 0.5f);
	}
	else
	{
		glDisable(GL_ALPHA_TEST);
	}

	glDepthMask((polyFlags & PF_Occlude) ? GL_TRUE : GL_FALSE);
	glDepthFunc(GL_LEQUAL);

	if (gl.Caps.StencilBits > 0)
	{
		glEnable(GL_STENCIL_TEST);
		glStencilFunc(GL_EQUAL, StencilRef, 0xff);
		glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
	}

	(void)isTile;
}

void GL1RenderDevice::DrawComplexSurface(SurfaceInfo& Surface, SurfaceFacet& Facet)
{
	if (Facet.VertexCount < 3)
		return;

	uint32_t polyFlags = ApplyPrecedenceRules(Surface.PolyFlags);
	bool masked = !!(polyFlags & PF_Masked);
	bool noSmooth = !!(polyFlags & PF_NoSmooth);

	GL1CachedTexture* tex = textures->GetTexture(Surface.Texture, masked);
	GL1CachedTexture* lm = (Surface.LightMap && !(polyFlags & PF_Unlit)) ? textures->GetTexture(Surface.LightMap, false) : nullptr;
	GL1CachedTexture* fog = (Surface.FogMap && Surface.FogMap->NumMips > 0 && !Surface.FogMap->Mips[0].Data.empty()) ? textures->GetTexture(Surface.FogMap, false) : nullptr;

	vec3 xaxis = Facet.MapCoords.XAxis;
	vec3 yaxis = Facet.MapCoords.YAxis;
	float uDot = dot(xaxis, Facet.MapCoords.Origin);
	float vDot = dot(yaxis, Facet.MapCoords.Origin);

	float uPan = uDot + tex->PanX;
	float vPan = vDot + tex->PanY;
	float lmUPan = lm ? (uDot + lm->PanX - 0.5f * lm->UScale) : 0.0f;
	float lmVPan = lm ? (vDot + lm->PanY - 0.5f * lm->VScale) : 0.0f;
	float fogUPan = fog ? (uDot + fog->PanX - 0.5f * fog->UScale) : 0.0f;
	float fogVPan = fog ? (vDot + fog->PanY - 0.5f * fog->VScale) : 0.0f;

	uint32_t vcount = Facet.VertexCount;
	vertexScratch.resize(vcount);
	for (uint32_t i = 0; i < vcount; i++)
	{
		vec3 pt = Facet.Vertices[i];
		float u = dot(xaxis, pt);
		float v = dot(yaxis, pt);

		GL1Vertex& dst = vertexScratch[i];
		dst.x = pt.x;
		dst.y = pt.y;
		dst.z = pt.z;
		dst.u0 = (u - uPan) * tex->UMult;
		dst.v0 = (v - vPan) * tex->VMult;
		if (lm)
		{
			dst.u1 = (u - lmUPan) * lm->UMult;
			dst.v1 = (v - lmVPan) * lm->VMult;
		}
		else
		{
			dst.u1 = 0.0f;
			dst.v1 = 0.0f;
		}
		dst.r = 255;
		dst.g = 255;
		dst.b = 255;
		dst.a = 255;
	}

	ApplyPolyFlags(polyFlags, false);
	BindTextureUnit(0, tex, noSmooth, false);

	bool singlePassLM = (lm != nullptr) && gl.Caps.HasMultitexture && gl.Caps.HasTexEnvCombine;
	if (singlePassLM)
	{
		BindTextureUnit(1, lm, false, true);
		SetupMultitextureLightmap();
	}
	else
	{
		DisableTextureUnit(1);
		ResetTexEnv();
	}

	glEnableClientState(GL_VERTEX_ARRAY);
	glEnableClientState(GL_COLOR_ARRAY);
	glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(GL1Vertex), &vertexScratch[0].r);
	glVertexPointer(3, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].x);

	if (gl.ClientActiveTextureARB)
		gl.ClientActiveTextureARB(GL_TEXTURE0_ARB);
	glEnableClientState(GL_TEXTURE_COORD_ARRAY);
	glTexCoordPointer(2, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].u0);

	if (singlePassLM && gl.ClientActiveTextureARB)
	{
		gl.ClientActiveTextureARB(GL_TEXTURE1_ARB);
		glEnableClientState(GL_TEXTURE_COORD_ARRAY);
		glTexCoordPointer(2, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].u1);
	}

	glDrawArrays(GL_TRIANGLE_FAN, 0, static_cast<GLsizei>(vcount));

	if (singlePassLM && gl.ClientActiveTextureARB)
	{
		gl.ClientActiveTextureARB(GL_TEXTURE1_ARB);
		glDisableClientState(GL_TEXTURE_COORD_ARRAY);
		gl.ClientActiveTextureARB(GL_TEXTURE0_ARB);
	}

	// 2-pass lightmap fallback when hardware lacks ARB_multitexture / ARB_texture_env_combine
	if (lm && !singlePassLM)
	{
		DisableTextureUnit(1);
		ResetTexEnv();
		BindTextureUnit(0, lm, false, true);

		glEnable(GL_BLEND);
		glBlendFunc(GL_DST_COLOR, GL_SRC_COLOR);
		glDepthMask(GL_FALSE);
		glDepthFunc(GL_EQUAL);
		glDisable(GL_ALPHA_TEST);

		glTexCoordPointer(2, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].u1);
		glDrawArrays(GL_TRIANGLE_FAN, 0, static_cast<GLsizei>(vcount));
	}

	// Extra additive fog pass if FogMap present
	if (fog)
	{
		for (uint32_t i = 0; i < vcount; i++)
		{
			vec3 pt = Facet.Vertices[i];
			float u = dot(xaxis, pt);
			float v = dot(yaxis, pt);
			vertexScratch[i].u0 = (u - fogUPan) * fog->UMult;
			vertexScratch[i].v0 = (v - fogVPan) * fog->VMult;
		}
		DisableTextureUnit(1);
		ResetTexEnv();
		BindTextureUnit(0, fog, false, true);

		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		glDepthMask(GL_FALSE);
		glDepthFunc(GL_EQUAL);
		glDisable(GL_ALPHA_TEST);

		glTexCoordPointer(2, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].u0);
		glDrawArrays(GL_TRIANGLE_FAN, 0, static_cast<GLsizei>(vcount));
	}

	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_VERTEX_ARRAY);
}

void GL1RenderDevice::DrawGouraudPolygon(TextureInfo& Info, const GouraudVertex* Pts, int NumPts, uint32_t PolyFlags)
{
	if (NumPts < 3)
		return;

	PolyFlags = ApplyPrecedenceRules(PolyFlags);
	bool masked = !!(PolyFlags & PF_Masked);
	bool noSmooth = !!(PolyFlags & PF_NoSmooth);
	GL1CachedTexture* tex = textures->GetTexture(&Info, masked);

	bool modulated = !!(PolyFlags & PF_Modulated);
	float actorScale = ((PolyFlags & (PF_Translucent | PF_Modulated)) == 0 && LightMode == 2) ? 1.5f : 1.0f;

	vertexScratch.resize(static_cast<size_t>(NumPts));
	bool hasFog = false;
	for (int i = 0; i < NumPts; i++)
	{
		const GouraudVertex& src = Pts[i];
		GL1Vertex& dst = vertexScratch[i];
		dst.x = src.Point.x;
		dst.y = src.Point.y;
		dst.z = src.Point.z;
		dst.u0 = src.UV.x * tex->UMult;
		dst.v0 = src.UV.y * tex->VMult;
		dst.u1 = 0.0f;
		dst.v1 = 0.0f;
		if (modulated)
		{
			dst.r = 255;
			dst.g = 255;
			dst.b = 255;
		}
		else
		{
			dst.r = static_cast<uint8_t>(std::clamp(src.Light.x * actorScale * 255.0f, 0.0f, 255.0f));
			dst.g = static_cast<uint8_t>(std::clamp(src.Light.y * actorScale * 255.0f, 0.0f, 255.0f));
			dst.b = static_cast<uint8_t>(std::clamp(src.Light.z * actorScale * 255.0f, 0.0f, 255.0f));
		}
		dst.a = 255;
		if (src.Fog.w > 0.001f || src.Fog.x > 0.001f || src.Fog.y > 0.001f || src.Fog.z > 0.001f)
			hasFog = true;
	}

	DisableTextureUnit(1);
	ResetTexEnv();
	ApplyPolyFlags(PolyFlags, false);
	BindTextureUnit(0, tex, noSmooth, false);

	glEnableClientState(GL_VERTEX_ARRAY);
	glEnableClientState(GL_COLOR_ARRAY);
	glEnableClientState(GL_TEXTURE_COORD_ARRAY);

	glVertexPointer(3, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].x);
	glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(GL1Vertex), &vertexScratch[0].r);
	glTexCoordPointer(2, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].u0);
	glDrawArrays(GL_TRIANGLE_FAN, 0, NumPts);

	if (hasFog && (PolyFlags & (PF_RenderFog | PF_Translucent | PF_Modulated)) == PF_RenderFog)
	{
		for (int i = 0; i < NumPts; i++)
		{
			const GouraudVertex& src = Pts[i];
			vertexScratch[i].r = static_cast<uint8_t>(std::clamp(src.Fog.x * 255.0f, 0.0f, 255.0f));
			vertexScratch[i].g = static_cast<uint8_t>(std::clamp(src.Fog.y * 255.0f, 0.0f, 255.0f));
			vertexScratch[i].b = static_cast<uint8_t>(std::clamp(src.Fog.z * 255.0f, 0.0f, 255.0f));
			vertexScratch[i].a = static_cast<uint8_t>(std::clamp(src.Fog.w * 255.0f, 0.0f, 255.0f));
		}
		DisableTextureUnit(0);
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		glDepthMask(GL_FALSE);
		glDepthFunc(GL_EQUAL);
		glDisable(GL_ALPHA_TEST);
		glDrawArrays(GL_TRIANGLE_FAN, 0, NumPts);
	}

	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_VERTEX_ARRAY);
}

void GL1RenderDevice::DrawStencilPolygon(StencilPolygonType type, const vec3* Pts, int NumPts)
{
	if (NumPts < 3 || gl.Caps.StencilBits <= 0)
		return;

	DisableTextureUnit(1);
	DisableTextureUnit(0);

	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
	glDisable(GL_BLEND);
	glDisable(GL_ALPHA_TEST);
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_STENCIL_TEST);

	if (type == StencilPolygonType::Increment)
	{
		glDepthFunc(GL_LEQUAL);
		glDepthMask(GL_FALSE);
		glStencilFunc(GL_EQUAL, StencilRef, 0xff);
		glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
	}
	else if (type == StencilPolygonType::Decrement)
	{
		glDepthFunc(GL_ALWAYS);
		glDepthMask(GL_TRUE);
		glStencilFunc(GL_EQUAL, StencilRef, 0xff);
		glStencilOp(GL_KEEP, GL_KEEP, GL_DECR);
	}
	else // DepthClear
	{
		glDepthFunc(GL_ALWAYS);
		glDepthMask(GL_TRUE);
		glStencilFunc(GL_EQUAL, StencilRef, 0xff);
		glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
	}

	if (type == StencilPolygonType::DepthClear)
	{
		glMatrixMode(GL_PROJECTION);
		glPushMatrix();
		glLoadIdentity();
		glMatrixMode(GL_MODELVIEW);
		glPushMatrix();
		glLoadIdentity();
	}

	vertexScratch.resize(static_cast<size_t>(NumPts));
	for (int i = 0; i < NumPts; i++)
	{
		vertexScratch[i].x = Pts[i].x;
		vertexScratch[i].y = Pts[i].y;
		vertexScratch[i].z = (type == StencilPolygonType::DepthClear) ? 1.0f : Pts[i].z;
	}

	glEnableClientState(GL_VERTEX_ARRAY);
	glVertexPointer(3, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].x);
	glDrawArrays(GL_TRIANGLE_FAN, 0, NumPts);
	glDisableClientState(GL_VERTEX_ARRAY);

	if (type == StencilPolygonType::DepthClear)
	{
		glMatrixMode(GL_PROJECTION);
		glPopMatrix();
		glMatrixMode(GL_MODELVIEW);
		glPopMatrix();
	}

	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDepthMask(GL_TRUE);
	glDepthFunc(GL_LEQUAL);
	glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
}

void GL1RenderDevice::DrawTile(TextureInfo& Info, float X, float Y, float XL, float YL, float U, float V, float UL, float VL, float Z, vec4 Color, vec4 Fog, uint32_t PolyFlags)
{
	(void)Fog;
	if (!CurrentFrame)
		return;

	PolyFlags = ApplyPrecedenceRules(PolyFlags);
	bool masked = !!(PolyFlags & PF_Masked);
	bool noSmooth = !!(PolyFlags & PF_NoSmooth);
	GL1CachedTexture* tex = textures->GetTexture(&Info, masked);

	float u0 = U * tex->UMult;
	float v0 = V * tex->VMult;
	float u1 = (U + UL) * tex->UMult;
	float v1 = (V + VL) * tex->VMult;
	bool clamp = (u0 >= 0.0f && u1 <= tex->UScaleFactor + 0.0001f && v0 >= 0.0f && v1 <= tex->VScaleFactor + 0.0001f);

	uint8_t r, g, b, a;
	if (PolyFlags & PF_Modulated)
	{
		r = g = b = a = 255;
	}
	else if (PolyFlags == PF_SubpixelFont)
	{
		r = static_cast<uint8_t>(std::clamp(Color.x * 255.0f, 0.0f, 255.0f));
		g = static_cast<uint8_t>(std::clamp(Color.y * 255.0f, 0.0f, 255.0f));
		b = static_cast<uint8_t>(std::clamp(Color.z * 255.0f, 0.0f, 255.0f));
		a = static_cast<uint8_t>(std::clamp(Color.w * 255.0f, 0.0f, 255.0f));
	}
	else
	{
		r = static_cast<uint8_t>(std::clamp(Color.x * 255.0f, 0.0f, 255.0f));
		g = static_cast<uint8_t>(std::clamp(Color.y * 255.0f, 0.0f, 255.0f));
		b = static_cast<uint8_t>(std::clamp(Color.z * 255.0f, 0.0f, 255.0f));
		a = 255;
	}

	float rfx2z = RFX2 * Z;
	float rfy2z = RFY2 * Z;
	float x0 = rfx2z * (X - CurrentFrame->FX2);
	float y0 = rfy2z * (Y - CurrentFrame->FY2);
	float x1 = rfx2z * (X + XL - CurrentFrame->FX2);
	float y1 = rfy2z * (Y + YL - CurrentFrame->FY2);

	DisableTextureUnit(1);
	ResetTexEnv();
	ApplyPolyFlags(PolyFlags, true);
	BindTextureUnit(0, tex, noSmooth, clamp);

	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glLoadIdentity();

	vertexScratch.resize(4);
	vertexScratch[0] = { x0, y0, Z, u0, v0, 0.0f, 0.0f, r, g, b, a };
	vertexScratch[1] = { x1, y0, Z, u1, v0, 0.0f, 0.0f, r, g, b, a };
	vertexScratch[2] = { x1, y1, Z, u1, v1, 0.0f, 0.0f, r, g, b, a };
	vertexScratch[3] = { x0, y1, Z, u0, v1, 0.0f, 0.0f, r, g, b, a };

	glEnableClientState(GL_VERTEX_ARRAY);
	glEnableClientState(GL_COLOR_ARRAY);
	glEnableClientState(GL_TEXTURE_COORD_ARRAY);

	glVertexPointer(3, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].x);
	glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(GL1Vertex), &vertexScratch[0].r);
	glTexCoordPointer(2, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].u0);
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);

	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_VERTEX_ARRAY);

	glPopMatrix();
}

void GL1RenderDevice::Draw3DLine(vec4 Color, uint32_t LineFlags, vec3 P1, vec3 P2)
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

	DisableTextureUnit(1);
	DisableTextureUnit(0);
	ApplyPolyFlags(PF_Highlighted | PF_Occlude, false);
	if (!(LineFlags & LINE_DepthCued))
		glDepthRange(0.0, 0.1);

	uint8_t r = static_cast<uint8_t>(std::clamp(Color.x * 255.0f, 0.0f, 255.0f));
	uint8_t g = static_cast<uint8_t>(std::clamp(Color.y * 255.0f, 0.0f, 255.0f));
	uint8_t b = static_cast<uint8_t>(std::clamp(Color.z * 255.0f, 0.0f, 255.0f));

	vertexScratch.resize(2);
	vertexScratch[0] = { P1.x, P1.y, P1.z, 0, 0, 0, 0, r, g, b, 255 };
	vertexScratch[1] = { P2.x, P2.y, P2.z, 0, 0, 0, 0, r, g, b, 255 };

	glEnableClientState(GL_VERTEX_ARRAY);
	glEnableClientState(GL_COLOR_ARRAY);
	glVertexPointer(3, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].x);
	glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(GL1Vertex), &vertexScratch[0].r);
	glDrawArrays(GL_LINES, 0, 2);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_VERTEX_ARRAY);

	if (!(LineFlags & LINE_DepthCued))
		glDepthRange(0.1, 1.0);
}

void GL1RenderDevice::Draw2DLine(vec4 Color, uint32_t LineFlags, vec3 P1, vec3 P2)
{
	if (!CurrentFrame)
		return;

	DisableTextureUnit(1);
	DisableTextureUnit(0);
	ApplyPolyFlags(PF_Highlighted | PF_Occlude, true);
	if (!(LineFlags & LINE_DepthCued))
		glDepthRange(0.0, 0.1);

	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glLoadIdentity();

	uint8_t r = static_cast<uint8_t>(std::clamp(Color.x * 255.0f, 0.0f, 255.0f));
	uint8_t g = static_cast<uint8_t>(std::clamp(Color.y * 255.0f, 0.0f, 255.0f));
	uint8_t b = static_cast<uint8_t>(std::clamp(Color.z * 255.0f, 0.0f, 255.0f));

	vertexScratch.resize(2);
	vertexScratch[0] = { RFX2 * P1.z * (P1.x - CurrentFrame->FX2), RFY2 * P1.z * (P1.y - CurrentFrame->FY2), P1.z, 0, 0, 0, 0, r, g, b, 255 };
	vertexScratch[1] = { RFX2 * P2.z * (P2.x - CurrentFrame->FX2), RFY2 * P2.z * (P2.y - CurrentFrame->FY2), P2.z, 0, 0, 0, 0, r, g, b, 255 };

	glEnableClientState(GL_VERTEX_ARRAY);
	glEnableClientState(GL_COLOR_ARRAY);
	glVertexPointer(3, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].x);
	glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(GL1Vertex), &vertexScratch[0].r);
	glDrawArrays(GL_LINES, 0, 2);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_VERTEX_ARRAY);

	glPopMatrix();

	if (!(LineFlags & LINE_DepthCued))
		glDepthRange(0.1, 1.0);
}

void GL1RenderDevice::Draw2DPoint(vec4 Color, uint32_t LineFlags, float X1, float Y1, float X2, float Y2, float Z)
{
	if (!CurrentFrame)
		return;

	DisableTextureUnit(1);
	DisableTextureUnit(0);
	ApplyPolyFlags(PF_Highlighted | PF_Occlude, true);
	if (!(LineFlags & LINE_DepthCued))
		glDepthRange(0.0, 0.1);

	glMatrixMode(GL_MODELVIEW);
	glPushMatrix();
	glLoadIdentity();

	uint8_t r = static_cast<uint8_t>(std::clamp(Color.x * 255.0f, 0.0f, 255.0f));
	uint8_t g = static_cast<uint8_t>(std::clamp(Color.y * 255.0f, 0.0f, 255.0f));
	uint8_t b = static_cast<uint8_t>(std::clamp(Color.z * 255.0f, 0.0f, 255.0f));

	float x0 = RFX2 * Z * (X1 - CurrentFrame->FX2 - 0.5f);
	float y0 = RFY2 * Z * (Y1 - CurrentFrame->FY2 - 0.5f);
	float x1 = RFX2 * Z * (X2 - CurrentFrame->FX2 + 0.5f);
	float y1 = RFY2 * Z * (Y2 - CurrentFrame->FY2 + 0.5f);

	vertexScratch.resize(4);
	vertexScratch[0] = { x0, y0, Z, 0, 0, 0, 0, r, g, b, 255 };
	vertexScratch[1] = { x1, y0, Z, 0, 0, 0, 0, r, g, b, 255 };
	vertexScratch[2] = { x1, y1, Z, 0, 0, 0, 0, r, g, b, 255 };
	vertexScratch[3] = { x0, y1, Z, 0, 0, 0, 0, r, g, b, 255 };

	glEnableClientState(GL_VERTEX_ARRAY);
	glEnableClientState(GL_COLOR_ARRAY);
	glVertexPointer(3, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].x);
	glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(GL1Vertex), &vertexScratch[0].r);
	glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_VERTEX_ARRAY);

	glPopMatrix();

	if (!(LineFlags & LINE_DepthCued))
		glDepthRange(0.1, 1.0);
}

void GL1RenderDevice::SetStencilRef(int reference)
{
	StencilRef = reference;
	if (gl.Caps.StencilBits > 0)
		glStencilFunc(GL_EQUAL, StencilRef, 0xff);
}

void GL1RenderDevice::ClearZ()
{
	glDepthMask(GL_TRUE);
	glClearDepth(1.0);
	glClear(GL_DEPTH_BUFFER_BIT);
}

void GL1RenderDevice::PushHit(const uint8_t* Data, int Count)
{
	(void)Data;
	(void)Count;
}

void GL1RenderDevice::PopHit(int Count, bool bForce)
{
	(void)Count;
	(void)bForce;
}

void GL1RenderDevice::ReadPixels(TextureColor* Pixels)
{
	if (!Pixels || CurrentSizeX <= 0 || CurrentSizeY <= 0)
		return;

	std::vector<TextureColor> rowBuf(static_cast<size_t>(CurrentSizeX) * static_cast<size_t>(CurrentSizeY));
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, CurrentSizeX, CurrentSizeY, GL_RGBA, GL_UNSIGNED_BYTE, rowBuf.data());

	for (int y = 0; y < CurrentSizeY; y++)
	{
		const TextureColor* src = rowBuf.data() + static_cast<size_t>(CurrentSizeY - 1 - y) * CurrentSizeX;
		TextureColor* dst = Pixels + static_cast<size_t>(y) * CurrentSizeX;
		std::memcpy(dst, src, static_cast<size_t>(CurrentSizeX) * sizeof(TextureColor));
	}
}

void GL1RenderDevice::EndFlash()
{
	if (FlashScale != vec4(0.5f, 0.5f, 0.5f, 0.0f) || FlashFog != vec4(0.0f))
	{
		DisableTextureUnit(1);
		DisableTextureUnit(0);

		glMatrixMode(GL_PROJECTION);
		glPushMatrix();
		glLoadIdentity();
		glMatrixMode(GL_MODELVIEW);
		glPushMatrix();
		glLoadIdentity();

		glDisable(GL_DEPTH_TEST);
		glDepthMask(GL_FALSE);
		glDisable(GL_ALPHA_TEST);
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

		uint8_t r = static_cast<uint8_t>(std::clamp(FlashFog.x * 255.0f, 0.0f, 255.0f));
		uint8_t g = static_cast<uint8_t>(std::clamp(FlashFog.y * 255.0f, 0.0f, 255.0f));
		uint8_t b = static_cast<uint8_t>(std::clamp(FlashFog.z * 255.0f, 0.0f, 255.0f));
		uint8_t a = static_cast<uint8_t>(std::clamp((1.0f - std::min(FlashScale.x * 2.0f, 1.0f)) * 255.0f, 0.0f, 255.0f));

		vertexScratch.resize(4);
		vertexScratch[0] = { -1.0f, -1.0f, 0.0f, 0, 0, 0, 0, r, g, b, a };
		vertexScratch[1] = {  1.0f, -1.0f, 0.0f, 0, 0, 0, 0, r, g, b, a };
		vertexScratch[2] = {  1.0f,  1.0f, 0.0f, 0, 0, 0, 0, r, g, b, a };
		vertexScratch[3] = { -1.0f,  1.0f, 0.0f, 0, 0, 0, 0, r, g, b, a };

		glEnableClientState(GL_VERTEX_ARRAY);
		glEnableClientState(GL_COLOR_ARRAY);
		glVertexPointer(3, GL_FLOAT, sizeof(GL1Vertex), &vertexScratch[0].x);
		glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(GL1Vertex), &vertexScratch[0].r);
		glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
		glDisableClientState(GL_COLOR_ARRAY);
		glDisableClientState(GL_VERTEX_ARRAY);

		glMatrixMode(GL_PROJECTION);
		glPopMatrix();
		glMatrixMode(GL_MODELVIEW);
		glPopMatrix();

		glEnable(GL_DEPTH_TEST);
		glDepthMask(GL_TRUE);
	}
}

void GL1RenderDevice::SetSceneNode(SceneNode* Frame)
{
	CurrentFrame = Frame;
	if (!Frame || Frame->FX <= 0.0f || Frame->FY <= 0.0f)
		return;

	Aspect = Frame->FY / Frame->FX;
	RProjZ = static_cast<float>(std::tan(radians(Frame->FovAngle) * 0.5));
	RFX2 = 2.0f * RProjZ / Frame->FX;
	RFY2 = 2.0f * RProjZ * Aspect / Frame->FY;

	glViewport(Frame->XB, CurrentSizeY - Frame->YB - Frame->Y, Frame->X, Frame->Y);
	glDepthRange(0.1, 1.0);

	CurrentProjection = mat4::frustum(-RProjZ, RProjZ, Aspect * RProjZ, -Aspect * RProjZ, 1.0f, 32768.0f, handedness::left, clipzrange::negative_positive_w);
	mat4 modelView = Frame->WorldToView * Frame->ObjectToWorld;

	glMatrixMode(GL_PROJECTION);
	glLoadMatrixf(CurrentProjection.matrix);
	glMatrixMode(GL_MODELVIEW);
	glLoadMatrixf(modelView.matrix);
}

void GL1RenderDevice::PrecacheTexture(TextureInfo& Info, uint32_t PolyFlags)
{
	textures->GetTexture(&Info, !!(PolyFlags & PF_Masked));
}

bool GL1RenderDevice::SupportsTextureFormat(TextureFormat Format)
{
	return textures->SupportsTextureFormat(Format);
}

void GL1RenderDevice::UpdateTextureRect(TextureInfo& Info, int U, int V, int UL, int VL)
{
	textures->UpdateTextureRect(&Info, U, V, UL, VL);
}
