#include "pch.h"
#include "Automation.h"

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

#include "bgfx/bgfx.h"
#include "rapidjson/document.h"
#include "rapidjson/stringbuffer.h"
#include "rapidjson/writer.h"
#include "spdlog/spdlog.h"
#include "wil/resource.h"

#include <chrono>
#include <filesystem>
#include <thread>
#include <sddl.h>

#pragma comment(lib, "advapi32")

Automation::Automation()
{
}

Automation::~Automation()
{
}

void Automation::Start()
{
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
	w.Int(1);
	w.Key("frame");
	w.Uint64(m_frame);
	w.Key("pid");
	w.Uint(GetCurrentProcessId());

	auto finish = [&](const char* error = nullptr) {
		if (error)
		{
			w.Key("error");
			w.String(error);
		}

		w.EndObject();
		return std::string(out.GetString()) + '\n';
	};

	if (!req.IsObject()
		|| !req.HasMember("version") || req["version"] != 1
		|| !req.HasMember("id") || !req["id"].IsUint64()
		|| !req.HasMember("command") || !req["command"].IsString())
	{
		return finish("invalid request");
	}

	const std::string_view cmd(req["command"].GetString(), req["command"].GetStringLength());
	const bool ready = project->IsZoneLoaded() && !project->IsBusy();

	w.Key("id");
	w.Uint64(req["id"].GetUint64());
	w.Key("zone");
	w.String(project->GetShortName().c_str());
	w.Key("ready");
	w.Bool(ready);
	w.Key("renderer");
	w.String(bgfx::getRendererName(bgfx::getRendererType()));
	w.Key("device");
	w.Uint(bgfx::getCaps()->deviceId);
	w.Key("generation");
	w.Uint(m_generation);

	if (cmd == "app.status")
		return finish();

	if (req.HasMember("generation") && req["generation"] != m_generation)
		return finish("stale scene generation");

	if (cmd == "app.quit")
	{
		m_quit = true;
		return finish();
	}

	if (!ready)
		return finish("zone not ready");

	if (cmd == "zone.load")
	{
		if (!req.HasMember("zone") || !req["zone"].IsString())
			return finish("zone required");

		const std::string zone(req["zone"].GetString(), req["zone"].GetStringLength());
		if (zone.empty() || zone.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != std::string::npos)
			return finish("invalid zone");

		const std::filesystem::path fixture = std::filesystem::path(g_config.GetNavResourcesPath()) / (zone + "_doors.json");
		if (!std::filesystem::is_regular_file(fixture))
			return finish("missing door fixture");

		editor.OpenProject(zone, false);
		++m_generation;
		return finish();
	}

	entt::registry& registry = project->GetScene()->GetRegistry();
	SelectionManager* selection = editor.GetSelectionManager();
	Camera& camera = editor.GetCamera();

	auto writeVector = [&](const glm::vec3& v) {
		w.StartArray();
		w.Double(v.x);
		w.Double(v.y);
		w.Double(v.z);
		w.EndArray();
	};

	if (cmd == "camera.get" || cmd == "camera.set")
	{
		if (cmd == "camera.set")
		{
			for (const char* key : { "x", "y", "z", "yaw", "pitch" })
			{
				if (!req.HasMember(key) || !req[key].IsNumber() || std::abs(req[key].GetDouble()) > 1000000)
					return finish("invalid camera");
			}

			if (std::abs(req["pitch"].GetDouble()) >= 90)
				return finish("invalid pitch");

			camera.SetPosition({ req["x"].GetFloat(), req["y"].GetFloat(), req["z"].GetFloat() });
			camera.SetYaw(req["yaw"].GetFloat());
			camera.SetPitch(req["pitch"].GetFloat());
		}

		w.Key("position");
		writeVector(camera.GetPosition());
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

		return finish();
	}

	if (cmd == "scene.clearSelection")
	{
		selection->Clear();
		return finish();
	}

	auto doors = registry.view<DynamicObjectComponent, ObjectDiagnostics>();
	entt::entity target = entt::null;

	if (req.HasMember("doorId"))
	{
		if (!req["doorId"].IsUint())
			return finish("invalid door ID");

		const uint32_t doorId = req["doorId"].GetUint();
		for (entt::entity entity : doors)
		{
			if (doors.get<DynamicObjectComponent>(entity).id != doorId)
				continue;

			if (target != entt::null)
				return finish("ambiguous door ID");

			target = entity;
		}

		if (target == entt::null)
			return finish("door not found");
	}

	if (cmd == "render.capture")
	{
		if (m_capture.empty())
		{
			if (minimized)
				return finish("window minimized");

			m_capture = std::to_string(req["id"].GetUint64()) + ".png";
			m_captureFrame = m_frame;

			if (target != entt::null)
				m_captureStats = registry.get<ObjectDiagnostics>(target);

			g_render->Capture((std::filesystem::path(g_config.GetOutputPath()) / m_capture).string().c_str());
			return {};
		}

		const int result = g_render->CaptureResult();
		if (!result)
			return {};

		w.Key("capture");
		w.String(m_capture.c_str());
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
		return finish(result < 0 ? "capture failed" : nullptr);
	}

	if (cmd == "scene.list" || cmd == "collision.stats" || cmd == "scene.inspect" || cmd == "render.stats")
	{
		if (cmd == "scene.inspect" && target == entt::null)
			return finish("door ID required");

		w.Key("triangles");
		w.Int(project->GetCollisionMesh()->getTriCount());

		w.Key("objects");
		w.StartArray();
		for (auto [entity, door, stats] : doors.each())
		{
			if (target != entt::null && target != entity)
				continue;

			w.StartObject();
			w.Key("doorId");
			w.Uint(door.id);
			w.Key("type");
			w.Uint(door.type);
			w.Key("name");
			w.String(registry.get<IdentityComponent>(entity).name.c_str());
			w.Key("position");
			writeVector(registry.get<TransformComponent>(entity).position);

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

		return finish();
	}

	if (target == entt::null)
		return finish("unknown command or missing door ID");

	if (cmd == "scene.select")
	{
		selection->Clear();
		selection->Select(target);
		return finish();
	}

	if (!registry.any_of<ActorComponent>(target))
		return finish("no geometry");

	if (cmd == "scene.setVisible")
	{
		if (!req.HasMember("visible") || !req["visible"].IsBool())
			return finish("visible must be boolean");

		project->SetEntityVisible(target, req["visible"].GetBool());
		return finish();
	}

	if (cmd == "camera.focus")
	{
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
		writeVector(center);
		w.Key("radius");
		w.Double(radius);

		return finish();
	}

	return finish("unknown command");
}
