//
// Application.cpp
//

#include "meshgen/Application.h"
#include "meshgen/ApplicationConfig.h"
#include "meshgen/Automation.h"
#include "meshgen/BackgroundTaskManager.h"
#include "meshgen/Editor.h"
#include "meshgen/Logging.h"
#include "meshgen/NavMeshTool.h"
#include "meshgen/RenderManager.h"
#include "meshgen/ResourceManager.h"
#include "meshgen/ZonePicker.h"
#include "meshgen/ZoneProject.h"
#include "eqglib/world_clock.h"
#include "mq/base/Color.h"
#include "mq/base/String.h"

#include "imgui/fonts/IconsLucide.h"
#include "imgui/fonts/IconsLucide.h_lucide.ttf.h"
#include "imgui/imgui.h"
#include "imgui/imgui_impl.h"
#include "imgui/imgui_impl_sdl2.h"
#include "imgui/imgui_internal.h"
#include "imgui/ImGuiUtils.h"

#include "bx/math.h"
#include "fmt/format.h"
#include "glm/gtc/type_ptr.hpp"
#include "imgui/imanim/im_anim.h"
#include "SDL2/SDL.h"
#include "spdlog/sinks/basic_file_sink.h"
#include "spdlog/spdlog.h"

#include "rapidjson/stringbuffer.h"
#include "rapidjson/writer.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#pragma comment(lib, "tinyexr")
#pragma comment(lib, "lodepng")


namespace fs = std::filesystem;

//============================================================================

Application* Application::instance = nullptr;

static std::thread::id main_thread_id;

Application::Application()
{
	Logging::Initialize();

	if (!g_config.IsAutomation())
		g_config.Initialize();

	Logging::InitSecondStage(this);

	instance = this;
	main_thread_id = std::this_thread::get_id();

	//_putenv("TF_ENABLE_PROFILER=taskflow.json");

	SPDLOG_INFO("EverQuest Path: {}", g_config.GetEverquestPath());
	SPDLOG_INFO("MacroQuest Path: {} IsValid={}", g_config.GetMacroQuestPath(), g_config.IsMacroQuestPathValid());
	SPDLOG_INFO("Config Path: {}", g_config.GetConfigPath());
	SPDLOG_INFO("Resources Path: {}", g_config.GetResourcesPath());
	SPDLOG_INFO("Logging Path: {}", g_config.GetLogsPath());
	SPDLOG_INFO("Output Path: {}", g_config.GetOutputPath());

	m_backgroundTaskManager = std::make_unique<BackgroundTaskManager>();

	g_render = new RenderManager();
	g_resourceMgr = new ResourceManager();

	m_editor = std::make_unique<Editor>();
}

Application::~Application()
{
	m_editor.reset();

	delete g_resourceMgr;
	delete g_render;

	Logging::Shutdown();

	instance = nullptr;
}

/* static */
bool Application::IsMainThread()
{
	return std::this_thread::get_id() == main_thread_id;
}

static bool PrepareAutomation(const char* sessionPath)
{
	FILETIME creation;
	FILETIME exitTime;
	FILETIME kernel;
	FILETIME user;
	if (!GetProcessTimes(GetCurrentProcess(), &creation, &exitTime, &kernel, &user))
		return false;

	const uint64_t created = (static_cast<uint64_t>(creation.dwHighDateTime) << 32) | creation.dwLowDateTime;
	const DWORD pid = GetCurrentProcessId();

	char executable[MAX_PATH];
	const DWORD length = ::GetModuleFileNameA(nullptr, executable, MAX_PATH);
	if (!length || length == MAX_PATH)
		return false;

	fs::path session;
	if (sessionPath)
	{
		// Python supplies a fresh session directory. Launching directly needs only --automation.
		session = sessionPath;
		if (!session.is_absolute())
			return false;
		if (!session.has_filename())
			session = session.parent_path();
	}
	else
	{
		fs::path runs;
		const wchar_t* root = _wgetenv(L"MESHGEN_RUNS");
		if (root && *root)
		{
			runs = fs::absolute(root);
		}
		else
		{
			const wchar_t* local = _wgetenv(L"LOCALAPPDATA");
			if (!local || !*local)
				return false;
			runs = fs::path(local) / "MeshGen/automation/runs";
		}

		fs::create_directories(runs);
		const fs::path run = runs / fmt::format("run-{}-{}", created, pid);
		if (!fs::create_directory(run))
			return false;

		session = run / "session";
	}

	const fs::path run = session.parent_path();
	if (!fs::create_directory(session))
		return false;

	g_config.InitializeAutomation(session.string());
	OutputDebugStringW((L"MeshGen automation run: " + run.wstring() + L"\n").c_str());

	rapidjson::StringBuffer buffer;
	rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
	writer.StartObject();
	writer.Key("pid");
	writer.Uint(pid);
	writer.Key("created");
	writer.Uint64(created);
	writer.Key("exe");
	writer.String(reinterpret_cast<const char*>(fs::path(executable).u8string().c_str()));
	writer.EndObject();

	// Publish the complete identity without replacing another editor's file.
	const fs::path temporary = session / "editor.tmp";
	std::ofstream output(temporary, std::ios::binary);
	output << buffer.GetString();
	output.close();
	return output.good() && MoveFileW(temporary.c_str(), (run / "editor.json").c_str());
}

int Application::Run(int argc, const char* const* argv)
{
	// Interactive: MeshGenerator.exe [zone]
	// Editor::OnInit treats argv[1] as the zone short name, for example "poknowledge".
	// Without a zone, the editor starts with an empty project.
	//
	// Automation: MeshGenerator.exe --automation [sessionPath]
	// Python passes the absolute path of a new session directory in argv[2].
	// Omit it when launching directly to let MeshGenerator choose the path.
	// In either case, the editor waits for a "zone.load" command instead of opening a zone.
	if (argc > 1 && mq::string_equals(argv[1], "--automation"))
	{
		try
		{
			if (argc > 3 || !PrepareAutomation(argc == 3 ? argv[2] : nullptr))
				return 2;
		}
		catch (const fs::filesystem_error& error)
		{
			OutputDebugStringA(error.what());
			return 2;
		}
	}

	Application app;

	if (!app.Initialize(argc, argv))
	{
		return 1;
	}

	while (true)
	{
		if (!app.Update())
			break;
	}

	return app.Shutdown();
}

bool Application::Initialize(int32_t argc, const char* const* argv)
{
	m_args.assign(argv, argv + (g_config.IsAutomation() ? 1 : argc));

	return InitSystem();
}

bool Application::InitSystem()
{
	SDL_Init(SDL_INIT_EVENTS | SDL_INIT_TIMER);

	if (!g_config.GetSavedWindowDimensions(m_windowRect))
	{
		m_windowRect = {
			SDL_WINDOWPOS_CENTERED,
			SDL_WINDOWPOS_CENTERED,
			1600,
			900
		};
	}

	// Setup window
	SDL_WindowFlags window_flags = static_cast<SDL_WindowFlags>(SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
	m_window = SDL_CreateWindow("MacroQuest NavMesh Generator", m_windowRect.x, m_windowRect.y, m_windowRect.z, m_windowRect.w, window_flags);
	if (m_window == nullptr)
	{
		char szMessage[256];
		sprintf_s(szMessage, "Error: SDL_CreateWindow(): %s", SDL_GetError());

		if (g_config.IsAutomation())
		{
			SPDLOG_ERROR("{}", szMessage);
		}
		else
		{
			::MessageBoxA(nullptr, szMessage, "Error Starting Engine", MB_OK | MB_ICONERROR);
		}

		return false;
	}

	// TODO: Pump events with SDL_PumpEvents instead of SDL_PollEvents, to avoid blocking on resize
	//SDL_AddEventWatch([](void* data, SDL_Event* event)
	//	{
	//		Application* pThis = static_cast<Application*>(data);
	//		if (event->type == SDL_WINDOWEVENT  && event->window.event == SDL_WINDOWEVENT_RESIZED)
	//		{
	//			SDL_Window* win = SDL_GetWindowFromID(event->window.windowID);
	//			if (win == pThis->m_window)
	//			{
	//				pThis->HandleWindowEvent(event->window);
	//			}
	//		}
	//		return 0;
	//	}, this);

	if (!g_render->Initialize(m_windowRect.z, m_windowRect.w, m_window))
		return false;
	if (!g_resourceMgr->Initialize())
		return false;
	g_render->InitStatic();

	InitImGui();

	m_lastTime = SDL_GetTicks64();
	m_time = 0.0f;

	// Initialize the automation engine
	if (g_config.IsAutomation())
	{
		m_automation = std::make_unique<Automation>();
		m_automation->Start();
		SetWindowTitle(m_windowTitle);
	}

	m_editor->OnInit();

	return true;
}

ImFont* LCIconFont = nullptr;
ImFont* LCIconFontLarge = nullptr;

void Application::InitImGui()
{
	IMGUI_CHECKVERSION();
	ImGuiContext* context = ImGui::CreateContext();

	ImGuiIO& io = ImGui::GetIO();

	fs::path configPath = g_config.GetConfigPath();

	// this requires permanent storage
	m_iniFile = (configPath / "MeshGenerator_UI.ini").string();
	io.IniFilename = g_config.IsAutomation() ? nullptr : m_iniFile.c_str();
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;     // Enable Keyboard Controls
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // Enable Gamepad Controls
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;

	mq::imgui::ConfigureFonts(io.Fonts);
	mq::imgui::ConfigureStyle();

	{
		// Lucide Font @ 14px
		ImFontConfig fontConfig;
		fontConfig.GlyphMinAdvanceX = 14.0f;
		strcpy_s(fontConfig.Name, "Lucide");
		constexpr ImWchar icon_ranges[] = { ICON_MIN_LC, ICON_MAX_LC, 0 };
		LCIconFont = io.Fonts->AddFontFromMemoryCompressedTTF(GetLucideIconsCompressedData(), GetLucideIconsCompressedSize(), 14.0f, &fontConfig, icon_ranges);
	}

	{
		// Lucide Font @ 22px
		ImFontConfig fontConfig;
		strcpy_s(fontConfig.Name, "Lucide (Large)");
		constexpr ImWchar icon_ranges[] = { ICON_MIN_LC, ICON_MAX_LC, 0 };
		LCIconFontLarge = io.Fonts->AddFontFromMemoryCompressedTTF(GetLucideIconsCompressedData(), GetLucideIconsCompressedSize(), 20.0f, &fontConfig, icon_ranges);
	}

	// When viewports are enabled we tweak WindowRounding/WindowBg so platform windows can look identical to regular ones.
	ImGuiStyle& style = ImGui::GetStyle();
	if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
	{
		style.WindowRounding = 0.0f;
		style.Colors[ImGuiCol_WindowBg].w = 1.0f;
	}

	style.FrameRounding = 4;
	style.FrameBorderSize = 1.0f;
	style.ScrollbarRounding = 8;

	ImVec4* colors = style.Colors;
	colors[ImGuiCol_WindowBg] = mq::MQColor(33, 33, 37, 240).ToImColor();
	colors[ImGuiCol_FrameBg] = mq::MQColor(18, 18, 18, 140).ToImColor();
	colors[ImGuiCol_MenuBarBg] = ImVec4(0.06f, 0.06f, 0.06f, 0.94f);
	colors[ImGuiCol_Separator] = ImVec4(0.75f, 0.75f, 0.75f, 0.38f);

	ImGui_Impl_Init(m_window, context);
	m_iam_context = iam_context_create();
	iam_context_set_current(m_iam_context);
}

int Application::Shutdown()
{
	if (m_automation)
	{
		m_automation->StopUI();
	}

	m_backgroundTaskManager->Stop();
	m_editor->OnShutdown();

	iam_context_destroy(m_iam_context);

	g_resourceMgr->Shutdown();
	g_render->Shutdown();

	if (m_automation)
	{
		m_automation->DestroyUI();
		m_automation.reset();
	}

	return 0;
}

bool Application::Update()
{
	if (m_done)
		return false;

	// Update our timestep
	uint64_t time = SDL_GetTicks64();
	const uint64_t elapsedMs = time - m_lastTime;
	const uint64_t deltaTime = m_automation ? 0 : elapsedMs;

	m_timeStep = deltaTime / 1000.0f;
	m_lastTime = time;
	m_time += m_timeStep;

	eqg::world_clock::update(std::chrono::milliseconds(deltaTime));

	m_backgroundTaskManager->Process();
	if (m_done)
		return false;

	if (!HandleEvents())
		return false;

	m_editor->PrepareFrame(elapsedMs / 1000.0f);

	g_render->BeginFrame(m_timeStep, m_editor->GetCamera());

	m_editor->OnUpdate(m_timeStep);

	RenderImGui();

	if (m_automation
		&& !m_automation->Update(*m_editor, SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED))
	{
		Quit();
	}

	g_render->EndFrame();

	if (m_automation)
	{
		m_automation->PostSwap();
	}

	// sleep for the remainder of the frame budget if we finished early.
	int targetFPS = g_config.GetTargetFPS();
	if (targetFPS > 0)
	{
		uint64_t targetFrameMs = 1000 / static_cast<uint64_t>(targetFPS);
		uint64_t elapsed = SDL_GetTicks64() - m_lastTime;
		if (elapsed < targetFrameMs)
			SDL_Delay(static_cast<uint32_t>(targetFrameMs - elapsed));
	}

	return true;
}

bool Application::HandleEvents()
{
	SDL_Event event;
	while (SDL_PollEvent(&event))
	{
		if (m_automation
			&& event.type == SDL_KEYDOWN
			&& !event.key.repeat
			&& event.key.keysym.sym == SDLK_F8
			&& (event.key.keysym.mod & KMOD_CTRL)
			&& (event.key.keysym.mod & KMOD_SHIFT)
			&& SDL_GetKeyboardFocus() == m_window
			&& event.key.windowID == SDL_GetWindowID(m_window))
		{
			// Don't carry held keys or queued clicks across the input handoff.
			ImGuiIO& io = ImGui::GetIO();
			io.ClearEventsQueue();
			io.ClearInputKeys();
			io.ClearInputMouse();

			const bool manual = !m_automation->ManualControl();
			m_automation->SetManualControl(manual, manual && g_config.GetPauseOnManualControl());

			SetWindowTitle(m_windowTitle);
			continue;
		}

		if (!AcceptsUserInput() && event.type != SDL_QUIT && event.type != SDL_WINDOWEVENT)
		{
			continue;
		}

		if (AcceptsUserInput())
			ImGui_ImplSDL2_ProcessEvent(&event);

		switch (event.type)
		{
		case SDL_WINDOWEVENT:
			HandleWindowEvent(event.window);
			break;

		case SDL_KEYDOWN:
			if (event.key.keysym.sym == SDLK_F4
				&& (event.key.keysym.mod & KMOD_ALT))
			{
				m_done = true;
			}
			else
			{
				m_editor->OnKeyDown(event.key);
			}
			break;

		case SDL_MOUSEBUTTONDOWN:
			m_editor->OnMouseDown(event.button);
			break;

		case SDL_MOUSEBUTTONUP:
			m_editor->OnMouseUp(event.button);
			break;

		case SDL_MOUSEMOTION:
			m_editor->OnMouseMotion(event.motion);
			break;

		case SDL_QUIT:
			m_done = true;
			break;

		default:
			break;
		}
	}

	return !m_done;
}

void Application::HandleWindowEvent(SDL_WindowEvent& event)
{
	if (event.event == SDL_WINDOWEVENT_SIZE_CHANGED)
	{
		m_windowRect.z = event.data1;
		m_windowRect.w = event.data2;

		Uint32 flags = SDL_GetWindowFlags(m_window);
		bool isMaximized = flags & SDL_WINDOW_MAXIMIZED;
		if (!isMaximized)
			g_config.SetSavedWindowDimensions(m_windowRect);

		g_render->SetWindowSize(m_windowRect.z, m_windowRect.w);

		m_editor->OnWindowSizeChanged(event);
	}
	else if (event.event == SDL_WINDOWEVENT_MOVED)
	{
		m_windowRect.x = event.data1;
		m_windowRect.y = event.data2;

		Uint32 flags = SDL_GetWindowFlags(m_window);
		bool isMaximized = flags & SDL_WINDOW_MAXIMIZED;
		if (!isMaximized)
			g_config.SetSavedWindowDimensions(m_windowRect);
	}
	else if (event.event == SDL_WINDOWEVENT_SHOWN)
	{
		int x, y, z, w;
		SDL_GetWindowPosition(m_window, &x, &y);
		SDL_GetWindowSize(m_window, &z, &w);

		m_windowRect = { x, y, z, w };

		Uint32 flags = SDL_GetWindowFlags(m_window);
		bool isMaximized = flags & SDL_WINDOW_MAXIMIZED;
		if (!isMaximized)
			g_config.SetSavedWindowDimensions(m_windowRect);
	}
	else if (event.event == SDL_WINDOWEVENT_MAXIMIZED)
	{
		SPDLOG_INFO("Window Maximized");
	}
	else if (event.event == SDL_WINDOWEVENT_RESTORED)
	{
		SPDLOG_INFO("Window Restored");
	}
	else if (event.event == SDL_WINDOWEVENT_MINIMIZED)
	{
		SPDLOG_INFO("Window Minimized");
	}
}


void Application::RenderImGui()
{
	if (m_automation)
	{
		m_automation->BeginFrame();
	}

	g_render->BeginImGui(m_timeStep, m_editor->GetCamera());

	if (!m_automation || m_automation->ShowUI())
	{
		m_editor->OnImGuiRender();
	}
}

//----------------------------------------------------------------------------
//----------------------------------------------------------------------------

void Application::SetWindowTitle(const std::string& title)
{
	m_windowTitle = title;
	const char* state = "";

	if (m_automation)
	{
		state = " [Python]";
		if (m_automation->ManualControl())
		{
			state = g_config.GetPauseOnManualControl() ? " [Manual: automation paused]" : " [Manual: automation running]";
		}
	}

	SDL_SetWindowTitle(m_window, (title + state).c_str());
}

bool Application::AcceptsUserInput() const
{
	return !m_automation || m_automation->ManualControl();
}

void Application::ResizeAutomationWindow(int width, int height)
{
	if (m_automation && width > 0 && height > 0)
	{
		SDL_RestoreWindow(m_window);
		SDL_SetWindowSize(m_window, width, height);
	}
}

int main(int argc, char* argv[])
{
	return Application::Run(argc, argv);
}
