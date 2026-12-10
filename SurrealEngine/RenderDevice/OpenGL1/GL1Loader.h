#pragma once

#if defined(__APPLE__)
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif

#ifndef APIENTRY
#define APIENTRY
#endif

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT 0x80E1
#endif

#ifndef GL_UNSIGNED_SHORT_5_6_5
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#endif

#ifndef GL_TEXTURE0_ARB
#define GL_TEXTURE0_ARB 0x84C0
#define GL_TEXTURE1_ARB 0x84C1
#define GL_MAX_TEXTURE_UNITS_ARB 0x84E2
#endif

#ifndef GL_COMBINE_ARB
#define GL_COMBINE_ARB 0x8570
#define GL_COMBINE_RGB_ARB 0x8571
#define GL_COMBINE_ALPHA_ARB 0x8572
#define GL_RGB_SCALE_ARB 0x8573
#define GL_SOURCE0_RGB_ARB 0x8580
#define GL_SOURCE1_RGB_ARB 0x8581
#define GL_OPERAND0_RGB_ARB 0x8590
#define GL_OPERAND1_RGB_ARB 0x8591
#define GL_PREVIOUS_ARB 0x8578
#endif

#ifndef GL_COMPRESSED_RGB_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGB_S3TC_DXT1_EXT 0x83F0
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#endif

#ifndef GL_RGB5
#define GL_RGB5 0x8050
#endif
#ifndef GL_RGB5_A1
#define GL_RGB5_A1 0x8057
#endif
#ifndef GL_RGBA4
#define GL_RGBA4 0x8056
#endif
#ifndef GL_RGB8
#define GL_RGB8 0x8051
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif

class Widget;

typedef void (APIENTRY* PFNGL1ACTIVETEXTUREARBPROC)(GLenum texture);
typedef void (APIENTRY* PFNGL1CLIENTACTIVETEXTUREARBPROC)(GLenum texture);
typedef void (APIENTRY* PFNGL1COMPRESSEDTEXIMAGE2DARBPROC)(GLenum target, GLint level, GLenum internalformat, GLsizei width, GLsizei height, GLint border, GLsizei imageSize, const void* data);
typedef void (APIENTRY* PFNGL1COMPRESSEDTEXSUBIMAGE2DARBPROC)(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei width, GLsizei height, GLenum format, GLsizei imageSize, const void* data);

struct GL1Caps
{
	int MajorVersion = 1;
	int MinorVersion = 1;
	int MaxTextureSize = 256;
	int MaxTextureUnits = 1;
	int StencilBits = 0;
	int DepthBits = 16;

	bool HasMultitexture = false;
	bool HasTexEnvCombine = false;
	bool HasS3TC = false;
	bool HasClampToEdge = false;
	bool HasBGRA = false;
	bool IsSavageGPU = false;
	bool IsSoftwareGL = false;
	bool Use16BitTextures = false;

	std::string Vendor;
	std::string Renderer;
	std::string Version;
};

struct GL1Functions
{
	PFNGL1ACTIVETEXTUREARBPROC ActiveTextureARB = nullptr;
	PFNGL1CLIENTACTIVETEXTUREARBPROC ClientActiveTextureARB = nullptr;
	PFNGL1COMPRESSEDTEXIMAGE2DARBPROC CompressedTexImage2DARB = nullptr;
	PFNGL1COMPRESSEDTEXSUBIMAGE2DARBPROC CompressedTexSubImage2DARB = nullptr;

	GL1Caps Caps;

	void Initialize(Widget* viewport);
	bool HasExtension(const char* extName) const;

private:
	std::string Extensions;
};
