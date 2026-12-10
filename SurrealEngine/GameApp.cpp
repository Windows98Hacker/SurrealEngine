
#include "Precomp.h"
#include "Utils/Exception.h"
#include "Utils/Logger.h"
#include "Utils/CommandLine.h"
#include "GameApp.h"
#include "GameFolder.h"
#include "Engine.h"
#include "LauncherSettings.h"
#include "UI/WidgetResourceData.h"
#include "UI/ErrorWindow/ErrorWindow.h"
#include "UI/Launcher/LauncherWindow.h"
#include "Utils/File.h"
#include <stdexcept>
#include <iostream>
#include <algorithm>
#include <cctype>

int GameApp::main(Array<std::string> args)
{
	CommandLine cmd(args);
	commandline = &cmd;

	if (commandline->HasArg("-h", "--help"))
	{
		std::cout << "SurrealEngine [--url=<mapname>] [--engineversion=X] [--renderer=<software|opengl1|opengl|vulkan|d3d11>] [--scale=<1|2|4>] [Path to game folder]\n";
		return 0;
	}

	InitWidgetResources("dark");

	try
	{
		if (ErrorWindow::CheckCrashReporter())
			return 0;

		if (commandline->HasArg("-r", "--renderer"))
		{
			std::string r = commandline->GetArg("-r", "--renderer");
			for (char& c : r)
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			auto& settings = LauncherSettings::Get();
			if (r == "software" || r == "soft" || r == "cpu")
				settings.RenderDevice.Type = RenderDeviceType::Software;
			else if (r == "opengl1" || r == "gl1" || r == "supersavage")
				settings.RenderDevice.Type = RenderDeviceType::OpenGL1;
			else if (r == "opengl" || r == "gl" || r == "gl3")
				settings.RenderDevice.Type = RenderDeviceType::OpenGL;
			else if (r == "vulkan" || r == "vk")
				settings.RenderDevice.Type = RenderDeviceType::Vulkan;
			else if (r == "d3d11")
				settings.RenderDevice.Type = RenderDeviceType::D3D11;
		}

		if (commandline->HasArg("-s", "--scale"))
		{
			int scaleVal = commandline->GetArgInt("-s", "--scale", 0);
			if (scaleVal >= 1 && scaleVal <= 4)
				LauncherSettings::Get().RenderDevice.RenderScale = scaleVal;
		}

		int selectedGameIndex = LauncherWindow::ExecModal();
		if (selectedGameIndex >= 0)
		{
			GameLaunchInfo info = GameFolderSelection::GetLaunchInfo(selectedGameIndex);
			Engine engine(info);
			engine.Run();
		}
	}
	catch (const std::exception& e)
	{
		ErrorWindow::ExecModal(e.what(), Logger::Get()->GetLog());
	}

	DeinitWidgetResources();
	return 0;
}
