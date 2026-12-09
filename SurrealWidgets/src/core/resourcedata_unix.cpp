#include "surrealwidgets/core/resourcedata.h"
#include <fstream>
#include <stdexcept>
#include <vector>
#include <string>
#include <cmath>
#ifdef HAVE_GLIB
#include <gio/gio.h>
#endif
#ifdef HAVE_FONTCONFIG
#include <fontconfig/fontconfig.h>
#endif

static std::vector<uint8_t> ReadAllBytes(const std::string& filename)
{
	std::ifstream file(filename, std::ios::binary | std::ios::ate);
	if (!file)
		throw std::runtime_error("Could not open: " + filename);

	std::streamsize size = file.tellg();
	file.seekg(0, std::ios::beg);

	std::vector<uint8_t> buffer(size);
	if (!file.read(reinterpret_cast<char*>(buffer.data()), size))
		throw std::runtime_error("Could not read: " + filename);

	return buffer;
}

static bool FileExistsReadable(const std::string& filename)
{
	std::ifstream file(filename, std::ios::binary);
	return static_cast<bool>(file);
}

static std::string TryFindFontViaFontconfig(const std::string& patternName)
{
#ifdef HAVE_FONTCONFIG
	std::string filename;
	FcConfig* config = FcInitLoadConfigAndFonts();
	if (config)
	{
		FcPattern* pat = FcNameParse(reinterpret_cast<const FcChar8*>(patternName.c_str()));
		if (pat)
		{
			FcConfigSubstitute(config, pat, FcMatchPattern);
			FcDefaultSubstitute(pat);
			FcResult res;
			FcPattern* font = FcFontMatch(config, pat, &res);
			if (font)
			{
				FcChar8* file = nullptr;
				if (FcPatternGetString(font, FC_FILE, 0, &file) == FcResultMatch && file)
					filename = reinterpret_cast<const char*>(file);
				FcPatternDestroy(font);
			}
			FcPatternDestroy(pat);
		}
	}
	return filename;
#else
	(void)patternName;
	return {};
#endif
}

static std::vector<SingleFontData> GetUnixUIFont(const std::string& propertyName, const std::string& fallbackPattern, bool monospace)
{
	std::string fontname = fallbackPattern;

#ifdef HAVE_GLIB
	GSettingsSchemaSource* schemaSource = g_settings_schema_source_get_default();
	if (schemaSource)
	{
		GSettingsSchema* schema = g_settings_schema_source_lookup(schemaSource, "org.gnome.desktop.interface", TRUE);
		if (schema)
		{
			if (g_settings_schema_has_key(schema, propertyName.c_str()))
			{
				GSettings* settings = g_settings_new("org.gnome.desktop.interface");
				if (settings)
				{
					gchar* str = g_settings_get_string(settings, propertyName.c_str());
					if (str && *str)
						fontname = str;
					if (str)
						g_free(str);
					g_object_unref(settings);
				}
			}
			g_settings_schema_unref(schema);
		}
	}
#else
	(void)propertyName;
#endif

	std::string filename = TryFindFontViaFontconfig(fontname);
	if (filename.empty() && fontname != fallbackPattern)
		filename = TryFindFontViaFontconfig(fallbackPattern);

	if (filename.empty())
	{
		static const char* const sansFallbacks[] = {
			"/usr/X11R7/lib/X11/fonts/TTF/Vera.ttf",
			"/usr/X11R7/lib/X11/fonts/TTF/luxisr.ttf",
			"/usr/pkg/share/fonts/X11/TTF/DejaVuSans.ttf",
			"/usr/pkg/share/fonts/TTF/DejaVuSans.ttf",
			"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
			"/usr/share/fonts/TTF/DejaVuSans.ttf",
			"/usr/share/fonts/noto/NotoSans-Regular.ttf",
		};
		static const char* const monoFallbacks[] = {
			"/usr/X11R7/lib/X11/fonts/TTF/VeraMono.ttf",
			"/usr/X11R7/lib/X11/fonts/TTF/luximr.ttf",
			"/usr/pkg/share/fonts/X11/TTF/DejaVuSansMono.ttf",
			"/usr/pkg/share/fonts/TTF/DejaVuSansMono.ttf",
			"/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
			"/usr/share/fonts/TTF/DejaVuSansMono.ttf",
		};
		const char* const* list = monospace ? monoFallbacks : sansFallbacks;
		size_t count = monospace ? (sizeof(monoFallbacks) / sizeof(monoFallbacks[0])) : (sizeof(sansFallbacks) / sizeof(sansFallbacks[0]));
		for (size_t i = 0; i < count; i++)
		{
			if (FileExistsReadable(list[i]))
			{
				filename = list[i];
				break;
			}
		}
	}

	if (filename.empty())
		throw std::runtime_error("Could not find UI font filename for: " + fontname);

	SingleFontData fontdata;
	fontdata.fontdata = ReadAllBytes(filename);
	return { std::move(fontdata) };
}

std::vector<SingleFontData> ResourceData::LoadSystemFont()
{
	return GetUnixUIFont("font-name", "sans-serif", false);
}

std::vector<SingleFontData> ResourceData::LoadMonospaceSystemFont()
{
	return GetUnixUIFont("monospace-font-name", "monospace", true);
}

double ResourceData::GetSystemFontSize()
{
	return 11.0;
}

class ResourceLoaderUnix : public ResourceLoader
{
public:
	std::vector<SingleFontData> LoadFont(const std::string& name) override
	{
		if (name == "system")
			return ResourceData::LoadSystemFont();
		else if (name == "monospace")
			return ResourceData::LoadMonospaceSystemFont();
		else
			return { SingleFontData{ReadAllBytes(name + ".ttf"), ""} };
	}

	std::vector<uint8_t> ReadAllBytes(const std::string& filename) override
	{
		return ::ReadAllBytes(filename);
	}
};

struct ResourceDefaultLoader
{
	ResourceDefaultLoader() { loader = std::make_unique<ResourceLoaderUnix>(); }
	std::unique_ptr<ResourceLoader> loader;
};

static std::unique_ptr<ResourceLoader>& GetLoader()
{
	static ResourceDefaultLoader loader;
	return loader.loader;
}

ResourceLoader* ResourceLoader::Get()
{
	return GetLoader().get();
}

void ResourceLoader::Set(std::unique_ptr<ResourceLoader> instance)
{
	GetLoader() = std::move(instance);
}
