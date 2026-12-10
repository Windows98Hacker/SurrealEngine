
#include "Precomp.h"
#include "GL1Loader.h"
#include "Utils/Logger.h"
#include <surrealwidgets/core/widget.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

static std::string ToLowerASCII(const std::string& s)
{
	std::string out = s;
	for (char& c : out)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return out;
}

static bool ContainsToken(const std::string& haystack, const char* needle)
{
	if (!needle || !*needle)
		return false;
	size_t pos = 0;
	size_t len = std::strlen(needle);
	while ((pos = haystack.find(needle, pos)) != std::string::npos)
	{
		bool startOk = (pos == 0 || haystack[pos - 1] == ' ');
		bool endOk = (pos + len == haystack.size() || haystack[pos + len] == ' ');
		if (startOk && endOk)
			return true;
		pos += len;
	}
	return false;
}

bool GL1Functions::HasExtension(const char* extName) const
{
	return ContainsToken(Extensions, extName);
}

void GL1Functions::Initialize(Widget* viewport)
{
	const char* vendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
	const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
	const char* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
	const char* exts = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));

	Caps = GL1Caps{};
	Caps.Vendor = vendor ? vendor : "";
	Caps.Renderer = renderer ? renderer : "";
	Caps.Version = version ? version : "";
	Extensions = exts ? exts : "";

	if (version)
	{
		int maj = 1, min = 1;
		if (std::sscanf(version, "%d.%d", &maj, &min) >= 1)
		{
			Caps.MajorVersion = maj;
			Caps.MinorVersion = min;
		}
	}

	GLint maxTexSize = 256;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexSize);
	Caps.MaxTextureSize = std::max<int>(maxTexSize, 64);

	GLint stencilBits = 0;
	glGetIntegerv(GL_STENCIL_BITS, &stencilBits);
	Caps.StencilBits = stencilBits;

	GLint depthBits = 16;
	glGetIntegerv(GL_DEPTH_BITS, &depthBits);
	Caps.DepthBits = depthBits;

	bool isAtLeast12 = (Caps.MajorVersion > 1) || (Caps.MajorVersion == 1 && Caps.MinorVersion >= 2);
	bool isAtLeast13 = (Caps.MajorVersion > 1) || (Caps.MajorVersion == 1 && Caps.MinorVersion >= 3);

	Caps.HasClampToEdge = isAtLeast12 || HasExtension("GL_EXT_texture_edge_clamp") || HasExtension("GL_SGIS_texture_edge_clamp");
	Caps.HasBGRA = isAtLeast12 || HasExtension("GL_EXT_bgra");

	auto loadProc = [viewport](const char* primary, const char* fallback) -> void*
	{
		void* p = reinterpret_cast<void*>(viewport->GetGLProcAddress(primary));
		if (!p && fallback)
			p = reinterpret_cast<void*>(viewport->GetGLProcAddress(fallback));
		return p;
	};

	if (isAtLeast13 || HasExtension("GL_ARB_multitexture"))
	{
		ActiveTextureARB = reinterpret_cast<PFNGL1ACTIVETEXTUREARBPROC>(loadProc("glActiveTextureARB", "glActiveTexture"));
		ClientActiveTextureARB = reinterpret_cast<PFNGL1CLIENTACTIVETEXTUREARBPROC>(loadProc("glClientActiveTextureARB", "glClientActiveTexture"));
		if (ActiveTextureARB && ClientActiveTextureARB)
		{
			GLint units = 1;
			glGetIntegerv(GL_MAX_TEXTURE_UNITS_ARB, &units);
			Caps.MaxTextureUnits = std::max<int>(units, 1);
			Caps.HasMultitexture = (Caps.MaxTextureUnits >= 2);
		}
	}

	Caps.HasTexEnvCombine = isAtLeast13 || HasExtension("GL_ARB_texture_env_combine") || HasExtension("GL_EXT_texture_env_combine");

	if (isAtLeast13 || HasExtension("GL_ARB_texture_compression"))
	{
		CompressedTexImage2DARB = reinterpret_cast<PFNGL1COMPRESSEDTEXIMAGE2DARBPROC>(loadProc("glCompressedTexImage2DARB", "glCompressedTexImage2D"));
		CompressedTexSubImage2DARB = reinterpret_cast<PFNGL1COMPRESSEDTEXSUBIMAGE2DARBPROC>(loadProc("glCompressedTexSubImage2DARB", "glCompressedTexSubImage2D"));
	}

	Caps.HasS3TC = CompressedTexImage2DARB &&
		(HasExtension("GL_EXT_texture_compression_s3tc") || HasExtension("GL_S3_s3tc"));

	std::string lowerRenderer = ToLowerASCII(Caps.Renderer);
	std::string lowerVendor = ToLowerASCII(Caps.Vendor);
	if (lowerRenderer.find("savage") != std::string::npos ||
		lowerRenderer.find("s3") != std::string::npos ||
		lowerVendor.find("s3") != std::string::npos)
	{
		Caps.IsSavageGPU = true;
		Caps.Use16BitTextures = true;
	}
	if (lowerRenderer.find("softpipe") != std::string::npos ||
		lowerRenderer.find("llvmpipe") != std::string::npos ||
		lowerRenderer.find("swrast") != std::string::npos ||
		lowerRenderer.find("software rasterizer") != std::string::npos)
	{
		Caps.IsSoftwareGL = true;
	}

	LogMessage("GL1Drv: Vendor='" + Caps.Vendor + "' Renderer='" + Caps.Renderer + "' Version='" + Caps.Version + "'");
	LogMessage("GL1Drv: MaxTex=" + std::to_string(Caps.MaxTextureSize) +
		" Units=" + std::to_string(Caps.MaxTextureUnits) +
		" StencilBits=" + std::to_string(Caps.StencilBits) +
		" S3TC=" + std::string(Caps.HasS3TC ? "yes" : "no") +
		" Combine=" + std::string(Caps.HasTexEnvCombine ? "yes" : "no") +
		(Caps.IsSavageGPU ? " [S3 Savage profile]" : "") +
		(Caps.IsSoftwareGL ? " [Software GL]" : ""));
}
