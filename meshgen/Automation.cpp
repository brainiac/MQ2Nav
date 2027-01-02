#include "pch.h"
#include "Automation.h"

#include "meshgen/Application.h"
#include "meshgen/ApplicationConfig.h"
#include "meshgen/Components.h"
#include "meshgen/Editor.h"
#include "meshgen/EQComponents.h"
#include "meshgen/RenderManager.h"
#include "meshgen/Scene.h"
#include "meshgen/SelectionManager.h"
#include "meshgen/ZoneProject.h"
#include "meshgen/ZoneRenderManager.h"
#include "meshgen/ZoneCollisionMesh.h"
#include "eqglib/world_clock.h"

#include "bgfx/bgfx.h"
#include "rapidjson/document.h"
#include "rapidjson/stringbuffer.h"
#include "rapidjson/writer.h"
#include "spdlog/spdlog.h"
#include "wil/resource.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>
#include <unordered_map>
#include <sddl.h>

#pragma comment(lib, "advapi32")

static constexpr int PROTOCOL_VERSION = 1;

Automation::Automation()
{
}

Automation::~Automation()
{
}

void Automation::SetManualControl(bool manual, bool pause)
{
	m_manual = manual;
	m_paused = manual && pause;
	if (manual)
	{
		++m_interventions;
		// The editor has no global dirty flag. After manual input, require
		// confirmation before a controller can replace the current project.
		m_modified = true;
	}

	// A paused command owns the pipe, so Python needs an out-of-band signal
	// to suspend its deadline until the user hands control back.
	const std::filesystem::path marker = std::filesystem::path(g_config.GetOutputPath()).parent_path() / "paused";
	if (m_paused)
	{
		std::ofstream file(marker);
		if (!file)
			SPDLOG_ERROR("Could not signal automation pause");
	}
	else
	{
		std::error_code error;
		std::filesystem::remove(marker, error);
		if (error)
			SPDLOG_ERROR("Could not clear automation pause: {}", error.message());
	}
}

void Automation::Start()
{
	StartUI();

	m_worker = std::jthread([this](std::stop_token stop) {
		Serve(stop);
	});
}

static wil::unique_hfile CreateAutomationPipe()
{
	// Restrict control of the editor to the account that owns the pipe. Other
	// local users shouldn't be able to send commands just by knowing the editor's PID.
	// In this Windows security descriptor, D:P prevents inherited permissions.
	// The single allow rule (A) grants full access (GA) to the pipe owner (OW).
	wil::unique_hlocal_security_descriptor descriptor;
	if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
		L"D:P(A;;GA;;;OW)",
		SDDL_REVISION_1,
		descriptor.put(),
		nullptr))
	{
		SPDLOG_ERROR("Failed to create automation pipe security descriptor: {}", GetLastError());
		return {};
	}

	// FALSE keeps child processes from inheriting the server handle.
	SECURITY_ATTRIBUTES security{ sizeof(SECURITY_ATTRIBUTES), descriptor.get(), FALSE };
	std::string name = R"(\\.\pipe\MeshGen-)" + std::to_string(GetCurrentProcessId());

	// The launcher finds this editor by PID. FIRST_PIPE_INSTANCE makes creation
	// fail if another server already owns that name. Accept one local client at
	// a time, with requests and replies sharing the same byte stream.
	// PIPE_NOWAIT lets the worker check for shutdown instead of blocking in I/O.
	// The buffer sizes are hints: 64 KiB for replies and 4 KiB for requests.
	wil::unique_hfile pipe(CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
		PIPE_TYPE_BYTE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 65536, 4096, 0, &security));
	if (!pipe)
	{
		SPDLOG_ERROR("Failed to create automation pipe: {}", GetLastError());
	}

	return pipe;
}

void Automation::Serve(std::stop_token stop)
{
	using std::chrono::steady_clock;
	using namespace std::chrono_literals;

	wil::unique_hfile pipe = CreateAutomationPipe();
	if (!pipe)
		return;

	while (!stop.stop_requested())
	{
		// A client can open the pipe before we call ConnectNamedPipe. In that
		// case Windows returns FALSE with ERROR_PIPE_CONNECTED, which is success.
		if (!ConnectNamedPipe(pipe.get(), nullptr) && GetLastError() != ERROR_PIPE_CONNECTED)
		{
			std::this_thread::sleep_for(5ms);
			continue;
		}

		// The client sends one line of JSON per connection. Wait for it to read the reply and close the pipe before disconnecting.
		std::string line;
		std::string reply;
		bool pending = false;

		// The 30-second deadline limits the wait for a request, not the time
		// the editor needs to execute it and send the reply.
		steady_clock::time_point deadline = steady_clock::now() + 30s;

		while (!stop.stop_requested() && (pending || steady_clock::now() < deadline))
		{
			char buf[4096];
			DWORD bytesRead = 0;

			// On a nonblocking pipe, ERROR_NO_DATA means there's nothing to read
			// yet. Keep polling for the editor's reply even when the client is silent.
			if (!ReadFile(pipe.get(), buf, sizeof(buf), &bytesRead, nullptr) && GetLastError() != ERROR_NO_DATA)
			{
				break;
			}

			if (bytesRead)
			{
				if (pending)
					break;

				// Byte-mode reads can split a JSON line across several calls.
				line.append(buf, bytesRead);
				if (line.size() > sizeof(buf))
					break;

				if (line.back() == '\n')
				{
					std::scoped_lock lock(m_mutex);
					if (!m_request.empty())
						break;

					m_reply.clear();
					m_request = line;
					pending = true;
				}
			}

			if (!line.empty() && line.back() == '\n' && reply.empty())
			{
				std::scoped_lock lock(m_mutex);
				reply.swap(m_reply);
			}

			if (!reply.empty())
			{
				// A nonblocking WriteFile can succeed without writing the entire
				// reply. Retry only the bytes that didn't fit in the pipe buffer.
				DWORD written = 0;

				if (!WriteFile(pipe.get(), reply.data(), static_cast<DWORD>(reply.size()), &written, nullptr))
				{
					break;
				}

				reply.erase(0, written);
				if (reply.empty())
				{
					line.clear();
					pending = false;

					// DisconnectNamedPipe discards unread bytes. Give the client up to
					// ten seconds to read the reply and close its end first.
					deadline = steady_clock::now() + 10s;
				}
			}

			std::this_thread::sleep_for(2ms);
		}

		// Disconnect releases the client but keeps the server handle for reuse.
		DisconnectNamedPipe(pipe.get());

		std::scoped_lock lock(m_mutex);

		// Ctrl+C can detach Python while a command is waiting for manual control
		// to end. Don't run that abandoned command when the user resumes.
		if (pending && !m_interaction && !m_layoutReadyFrame && m_capture.empty())
			m_request.clear();

		if (m_quit)
		{
			// Update waits for this signal before letting the editor exit.
			m_reply = "closed";
			break;
		}
	}
}

bool Automation::Update(Editor& editor, bool minimized)
{
	++m_frame;

	std::scoped_lock lock(m_mutex);

	if (!m_request.empty())
	{
		m_reply = Execute(editor, minimized);

		if (!m_reply.empty())
		{
			m_request.clear();
		}
	}

	if (editor.GetProject()->IsZoneLoaded())
	{
		entt::registry& registry = editor.GetProject()->GetScene()->GetRegistry();

		for (auto [entity, diagnostics] : registry.view<ObjectDiagnostics>().each())
		{
			diagnostics.submitted = false;
			diagnostics.outlined = false;
		}
	}

	return !(m_quit && m_reply == "closed");
}

std::string Automation::Execute(Editor& editor, bool minimized)
{
	rapidjson::Document req;
	req.Parse(m_request.c_str());

	std::shared_ptr<ZoneProject> project = editor.GetProject();

	rapidjson::StringBuffer out;
	rapidjson::Writer<rapidjson::StringBuffer> w(out);

	w.StartObject();
	w.Key("version");
	w.Int(PROTOCOL_VERSION);
	w.Key("frame");
	w.Uint64(m_frame);
	w.Key("pid");
	w.Uint(GetCurrentProcessId());

	auto finish = [&](const Result& result) {
		if (!result)
		{
			w.Key("error");
			w.String(result.error().c_str());
		}

		w.EndObject();
		return std::string(out.GetString()) + '\n';
	};

	if (!req.IsObject()
		|| !req.HasMember("version") || req["version"] != PROTOCOL_VERSION
		|| !req.HasMember("id") || !req["id"].IsUint64()
		|| !req.HasMember("command") || !req["command"].IsString())
	{
		return finish(std::unexpected("invalid request"));
	}

	const std::string_view cmd(req["command"].GetString(), req["command"].GetStringLength());
	const bool ready = project->IsZoneLoaded() && !project->IsBusy();

	w.Key("id");
	w.Uint64(req["id"].GetUint64());
	w.Key("zone");
	w.String(m_generation ? project->GetShortName().c_str() : "");
	w.Key("ready");
	w.Bool(ready);
	w.Key("renderer");
	w.String(bgfx::getRendererName(bgfx::getRendererType()));
	w.Key("device");
	w.Uint(bgfx::getCaps()->deviceId);
	w.Key("generation");
	w.Uint(m_generation);
	w.Key("manual");
	w.Bool(m_manual);
	w.Key("paused");
	w.Bool(m_paused);
	w.Key("interventions");
	w.Uint(m_interventions);
	w.Key("showUI");
	w.Bool(m_showUI);
	w.Key("modified");
	w.Bool(m_modified);
	w.Key("loadFailed");
	w.Bool(project->LoadFailed());

	Context ctx{
		.editor = editor,
		.request = req,
		.reply = w,
		.minimized = minimized,
		.ready = ready
	};
	const Result result = Dispatch(cmd, ctx);
	if (ctx.pending)
		return {};

	return finish(result);
}

Automation::Result Automation::Dispatch(std::string_view name, Context& ctx)
{
	static const std::unordered_map<std::string_view, Handler> commands = {
		{ "app.status",           &Automation::AppStatus },
		{ "app.quit",             &Automation::AppQuit },
		{ "app.resize",           &Automation::AppResize },
		{ "zone.load",            &Automation::LoadZone },

		{ "clock.advance",        &Automation::AdvanceClock },
		{ "camera.get",           &Automation::GetCamera },
		{ "camera.set",           &Automation::SetCamera },
		{ "camera.focus",         &Automation::FocusCamera },
		{ "scene.list",           &Automation::ListObjects },
		{ "scene.inspect",        &Automation::InspectObject },
		{ "scene.select",         &Automation::SelectObject },
		{ "scene.clearSelection", &Automation::ClearSelection },
		{ "scene.setVisible",     &Automation::SetObjectVisible },
		{ "collision.stats",      &Automation::ListObjects },
		{ "render.stats",         &Automation::ListObjects },
		{ "render.capture",       &Automation::Capture },

		{ "ui.setVisible",        &Automation::SetUIVisible },
		{ "ui.layout",            &Automation::SetLayout },
		{ "ui.windows",           &Automation::ListWindows },
		{ "ui.open",              &Automation::OpenPanel },
		{ "ui.close",             &Automation::ClosePanel },
		{ "ui.reset",             &Automation::ResetPanel },
		{ "ui.inspect",           &Automation::InspectUI },
		{ "ui.find",              &Automation::FindControl },
		{ "ui.click",             &Automation::Click },
		{ "ui.hover",             &Automation::Hover },
		{ "ui.scrollTo",          &Automation::ScrollTo },
		{ "ui.input",             &Automation::InputText },
		{ "ui.smoke",             &Automation::SmokeTest },
	};

	auto it = commands.find(name);
	if (it == commands.end())
		return std::unexpected("unknown command");

	const Handler handler = it->second;
	const rapidjson::Document& req = ctx.request;

	// Status can refresh a stale controller. Both status and quit work while paused.
	if (handler != &Automation::AppStatus && req.HasMember("generation") && req["generation"] != m_generation)
		return std::unexpected("stale scene generation");

	if (m_paused
		&& !m_interaction
		&& !m_layoutReadyFrame
		&& m_capture.empty()
		&& handler != &Automation::AppStatus
		&& handler != &Automation::AppQuit)
	{
		return ctx.WaitForNextFrame();
	}

	// A queued interaction can change its own target. Finish the original
	// request without looking up the control or queueing a second click.
	if (m_interaction)
	{
		return FinishInteraction(ctx);
	}

	return (this->*handler)(ctx);
}

Automation::Result Automation::AppStatus(Context& ctx)
{
	Writer& w = ctx.reply;
	const glm::ivec2 size = Application::Get().GetWindowSize();

	w.Key("windowSize");
	w.StartArray();
	w.Int(size.x);
	w.Int(size.y);
	w.EndArray();

	return {};
}

Automation::Result Automation::AppQuit(Context&)
{
	m_quit = true;
	return {};
}

Automation::Result Automation::AppResize(Context& ctx)
{
	const rapidjson::Document& req = ctx.request;
	if (!req.HasMember("width") || !req["width"].IsUint() || !req.HasMember("height") || !req["height"].IsUint())
		return std::unexpected("width and height required");

	const unsigned width = req["width"].GetUint();
	const unsigned height = req["height"].GetUint();
	if (!width || !height || width > 8192 || height > 8192)
		return std::unexpected("invalid window size");

	Application::Get().ResizeAutomationWindow(width, height);
	return {};
}

Automation::Result Automation::LoadZone(Context& ctx)
{
	const rapidjson::Document& req = ctx.request;

	if (!req.HasMember("zone") || !req["zone"].IsString())
		return std::unexpected("zone required");

	const std::string zone(req["zone"].GetString(), req["zone"].GetStringLength());
	if (zone.empty() || zone.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != std::string::npos)
		return std::unexpected("invalid zone");

	if (ctx.editor.GetProject()->IsBusy())
		return std::unexpected("zone busy");
	if (m_modified && !(req.HasMember("discard") && req["discard"].IsTrue()))
		return std::unexpected("confirm before replacing the modified scene");

	if (!req.HasMember("eq") || !req["eq"].IsString()
		|| !req.HasMember("resources") || !req["resources"].IsString())
	{
		return std::unexpected("zone input paths required");
	}

	const std::filesystem::path eq = req["eq"].GetString();
	const std::filesystem::path resources = req["resources"].GetString();
	std::error_code error;
	if (!eq.is_absolute() || !std::filesystem::is_directory(eq, error))
		return std::unexpected("invalid EverQuest directory");
	if (!resources.is_absolute() || !std::filesystem::is_regular_file(resources / "MQ2Nav" / (zone + "_doors.json"), error))
		return std::unexpected("missing object definitions");

	g_config.SetAutomationInputs(eq.string(), resources.string());
	ctx.editor.OpenProject(zone, false);
	m_modified = m_manual;
	++m_generation;
	return {};
}

static void WriteVector(rapidjson::Writer<rapidjson::StringBuffer>& w, const glm::vec3& v)
{
	w.StartArray();
	w.Double(v.x);
	w.Double(v.y);
	w.Double(v.z);
	w.EndArray();
}

Automation::Result Automation::RequireScene(const Context& ctx) const
{
	if (!ctx.ready)
		return std::unexpected(m_generation ? "zone not ready" : "no zone loaded");

	return {};
}

Automation::Result Automation::AdvanceClock(Context& ctx)
{
	if (Result result = RequireScene(ctx); !result)
		return result;

	const rapidjson::Document& req = ctx.request;
	if (!req.HasMember("milliseconds") || !req["milliseconds"].IsUint() || req["milliseconds"].GetUint() > 100000)
		return std::unexpected("milliseconds must be between 0 and 100000");

	eqg::world_clock::update(std::chrono::milliseconds(req["milliseconds"].GetUint()));
	return {};
}

Automation::Result Automation::GetCamera(Context& ctx)
{
	if (Result result = RequireScene(ctx); !result)
		return result;

	Camera& camera = ctx.editor.GetCamera();
	Writer& w = ctx.reply;

	w.Key("position");
	WriteVector(w, camera.GetPosition());
	w.Key("yaw");
	w.Double(camera.GetYaw());
	w.Key("pitch");
	w.Double(camera.GetPitch());
	w.Key("fov");
	w.Double(camera.GetFieldOfView());
	w.Key("near");
	w.Double(camera.GetNearClipPlane());
	w.Key("far");
	w.Double(camera.GetFarClipPlane());

	return {};
}

Automation::Result Automation::SetCamera(Context& ctx)
{
	if (Result result = RequireScene(ctx); !result)
		return result;

	const rapidjson::Document& req = ctx.request;
	for (const char* key : { "x", "y", "z", "yaw", "pitch" })
	{
		if (!req.HasMember(key) || !req[key].IsNumber() || std::abs(req[key].GetDouble()) > 1000000)
			return std::unexpected("invalid camera");
	}

	if (std::abs(req["pitch"].GetDouble()) >= 90)
		return std::unexpected("invalid pitch");

	Camera& camera = ctx.editor.GetCamera();
	camera.SetPosition({ req["x"].GetFloat(), req["y"].GetFloat(), req["z"].GetFloat() });
	camera.SetYaw(req["yaw"].GetFloat());
	camera.SetPitch(req["pitch"].GetFloat());

	return GetCamera(ctx);
}

Automation::Result Automation::ResolveOptionalObject(Context& ctx)
{
	if (Result result = RequireScene(ctx); !result)
		return result;

	const rapidjson::Document& req = ctx.request;
	if (!req.HasMember("objectId"))
		return {};

	if (!req["objectId"].IsUint())
		return std::unexpected("invalid object ID");

	entt::registry& registry = ctx.editor.GetProject()->GetScene()->GetRegistry();
	auto objects = registry.view<DynamicObjectComponent, ObjectDiagnostics>();
	const uint32_t objectId = req["objectId"].GetUint();
	for (entt::entity entity : objects)
	{
		if (objects.get<DynamicObjectComponent>(entity).id != objectId)
			continue;

		if (ctx.target != entt::null)
			return std::unexpected("ambiguous object ID");

		ctx.target = entity;
	}

	if (ctx.target == entt::null)
		return std::unexpected("object not found");

	return {};
}

Automation::Result Automation::ResolveObject(Context& ctx)
{
	if (Result result = ResolveOptionalObject(ctx); !result)
		return result;

	if (ctx.target == entt::null)
		return std::unexpected("unknown command or missing object ID");

	return {};
}

Automation::Result Automation::ClearSelection(Context& ctx)
{
	if (Result result = RequireScene(ctx); !result)
		return result;

	ctx.editor.GetSelectionManager()->Clear();
	return {};
}

Automation::Result Automation::SelectObject(Context& ctx)
{
	if (Result result = ResolveObject(ctx); !result)
		return result;

	SelectionManager* selection = ctx.editor.GetSelectionManager();
	selection->Clear();
	selection->Select(ctx.target);
	return {};
}

Automation::Result Automation::SetObjectVisible(Context& ctx)
{
	if (Result result = ResolveObject(ctx); !result)
		return result;

	entt::registry& registry = ctx.editor.GetProject()->GetScene()->GetRegistry();
	if (!registry.any_of<ActorComponent>(ctx.target))
		return std::unexpected("no geometry");

	const rapidjson::Document& req = ctx.request;
	if (!req.HasMember("visible") || !req["visible"].IsBool())
		return std::unexpected("visible must be boolean");

	ctx.editor.GetProject()->SetEntityVisible(ctx.target, req["visible"].GetBool());
	return {};
}

Automation::Result Automation::FocusCamera(Context& ctx)
{
	if (Result result = ResolveObject(ctx); !result)
		return result;

	entt::registry& registry = ctx.editor.GetProject()->GetScene()->GetRegistry();
	const entt::entity target = ctx.target;
	if (!registry.any_of<ActorComponent>(target))
		return std::unexpected("no geometry");

	Camera& camera = ctx.editor.GetCamera();
	Writer& w = ctx.reply;
	const TransformComponent& transform = registry.get<TransformComponent>(target);
	glm::vec3 center = transform.position;
	float radius = 5.0f;

	const CollisionComponent* collision = registry.try_get<CollisionComponent>(target);
	if (collision && collision->boundingBox.valid())
	{
		const aabb& box = collision->boundingBox;
		const glm::vec3 lo(box[0], box[1], box[2]);
		const glm::vec3 hi(box[3], box[4], box[5]);

		center = transform.GetMatrix() * glm::vec4((lo + hi) * 0.5f, 1);
		radius = std::max(1.f, glm::length((hi - lo) * transform.scale) * 0.5f);
	}

	// MeshGen pairs lookAtLH with a negative-Z perspective projection.
	camera.SetPosition(center + camera.GetDirection() * (radius * 3.f));

	w.Key("center");
	WriteVector(w, center);
	w.Key("radius");
	w.Double(radius);

	return {};
}

Automation::Result Automation::Capture(Context& ctx)
{
	if (Result result = ResolveOptionalObject(ctx); !result)
		return result;

	const rapidjson::Document& req = ctx.request;
	Writer& w = ctx.reply;
	const entt::entity target = ctx.target;

	if (req.HasMember("includeUI") && !req["includeUI"].IsBool())
		return std::unexpected("includeUI must be boolean");

	const bool includeUI = req.HasMember("includeUI") && req["includeUI"].GetBool();
	if (m_capture.empty())
	{
		if (ctx.minimized)
			return std::unexpected("window minimized");

		m_capture = std::to_string(req["id"].GetUint64()) + ".png";
		m_captureFrame = m_frame;

		if (target != entt::null)
			m_captureStats = ctx.editor.GetProject()->GetScene()->GetRegistry().get<ObjectDiagnostics>(target);

		g_render->Capture((std::filesystem::path(g_config.GetOutputPath()) / m_capture).string().c_str(), includeUI);
		return ctx.WaitForNextFrame();
	}

	const int result = g_render->CaptureResult();
	if (!result)
		return ctx.WaitForNextFrame();

	w.Key("capture");
	w.String(m_capture.c_str());
	w.Key("includeUI");
	w.Bool(includeUI);
	w.Key("captureFrame");
	w.Uint64(m_captureFrame);

	if (target != entt::null)
	{
		w.Key("submitted");
		w.Bool(m_captureStats.submitted);
		w.Key("outlined");
		w.Bool(m_captureStats.outlined);
	}

	m_capture.clear();
	if (result < 0)
		return std::unexpected("capture failed");

	return {};
}

Automation::Result Automation::InspectObject(Context& ctx)
{
	if (Result result = ResolveOptionalObject(ctx); !result)
		return result;
	if (ctx.target == entt::null)
		return std::unexpected("object ID required");

	return WriteObjects(ctx);
}

Automation::Result Automation::ListObjects(Context& ctx)
{
	if (Result result = ResolveOptionalObject(ctx); !result)
		return result;

	return WriteObjects(ctx);
}

Automation::Result Automation::WriteObjects(Context& ctx)
{
	std::shared_ptr<ZoneProject> project = ctx.editor.GetProject();
	entt::registry& registry = project->GetScene()->GetRegistry();
	SelectionManager* selection = ctx.editor.GetSelectionManager();
	auto objects = registry.view<DynamicObjectComponent, ObjectDiagnostics>();
	const entt::entity target = ctx.target;
	Writer& w = ctx.reply;

	w.Key("triangles");
	w.Int(project->GetCollisionMesh()->getTriCount());

	w.Key("objects");
	w.StartArray();
	for (auto [entity, object, stats] : objects.each())
	{
		if (target != entt::null && target != entity)
			continue;

		w.StartObject();
		w.Key("objectId");
		w.Uint(object.id);
		w.Key("type");
		w.Uint(object.type);
		w.Key("name");
		w.String(registry.get<IdentityComponent>(entity).name.c_str());
		w.Key("position");
		WriteVector(w, registry.get<TransformComponent>(entity).position);

		w.Key("renderable");
		w.Bool(registry.any_of<StaticMeshRenderComponent, SkeletalMeshRenderComponent>(entity));
		w.Key("visible");
		w.Bool(!registry.any_of<HiddenComponent>(entity));
		w.Key("selected");
		w.Bool(selection->IsSelected(entity));
		w.Key("submitted");
		w.Bool(stats.submitted);
		w.Key("outlined");
		w.Bool(stats.outlined);

		w.Key("collision");
		w.Bool(registry.any_of<CollisionComponent>(entity));
		w.Key("admitted");
		w.Bool(stats.admitted);
		w.Key("triangles");
		w.Int(stats.triangles);
		w.Key("probe");
		w.Int(stats.probeTriangles);
		w.EndObject();
	}
	w.EndArray();

	return {};
}
