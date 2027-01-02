#pragma once

#include "EQComponents.h"
#include "entt/entity/entity.hpp"
#include "imgui.h"
#include "rapidjson/document.h"
#include "rapidjson/stringbuffer.h"
#include "rapidjson/writer.h"

#include <expected>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

class Editor;
class PanelWindow;
struct ImGuiTest;
struct ImGuiTestContext;
struct ImGuiTestEngine;

// Lets tools/automation/meshgen.py drive the editor in --automation mode.
// Serve handles named pipe I/O. Update runs one command at a time on the editor
// thread so the pipe thread never accesses the scene or renderer.
class Automation
{
public:
	Automation();
	~Automation();

	void Start();
	bool Update(Editor& editor, bool minimized);

	void StopUI();
	void DestroyUI();
	void PostSwap();
	void BeginFrame();
	void RecordItem(const char* control, int64_t objectId = -1, bool enabled = true, bool checked = false);

	bool ShowUI() const { return m_showUI; }
	bool ManualControl() const { return m_manual; }
	void SetManualControl(bool manual, bool pause);

private:
	void Serve(std::stop_token stop);
	std::string Execute(Editor& editor, bool minimized);

	struct Item
	{
		const char* control;
		int64_t objectId;
		ImGuiID id;
		ImVec2 min;
		ImVec2 max;
		bool visible;
		bool enabled;
		bool checked;
	};

	using Writer = rapidjson::Writer<rapidjson::StringBuffer>;
	using Result = std::expected<void, std::string>;

	// Valid only for this frame. Multi-frame commands keep IDs, not pointers into the scene or UI.
	struct Context
	{
		Editor& editor;
		const rapidjson::Document& request;
		Writer& reply;
		bool minimized;
		bool ready;

		entt::entity target = entt::null;
		int64_t objectId = -1;
		PanelWindow* panel = nullptr;
		const Item* item = nullptr;
		bool pending = false;


		// Defer the reply without treating a multi-frame operation as an error.
		Result WaitForNextFrame()
		{
			pending = true;
			return {};
		}
	};

	using Handler = Result (Automation::*)(Context&);
	Result Dispatch(std::string_view name, Context& ctx);

	Result RequireScene(const Context& ctx) const;
	Result ResolveOptionalObject(Context& ctx);
	Result ResolveObject(Context& ctx);
	Result WriteObjects(Context& ctx);

	Result AppStatus(Context& ctx);
	Result AppQuit(Context& ctx);
	Result AppResize(Context& ctx);
	Result LoadZone(Context& ctx);
	Result AdvanceClock(Context& ctx);
	Result GetCamera(Context& ctx);
	Result SetCamera(Context& ctx);
	Result FocusCamera(Context& ctx);
	Result ClearSelection(Context& ctx);
	Result SelectObject(Context& ctx);
	Result SetObjectVisible(Context& ctx);
	Result ListObjects(Context& ctx);
	Result InspectObject(Context& ctx);
	Result Capture(Context& ctx);

	Result RequireUI() const;
	Result ResolvePanel(Context& ctx);
	Result ResolveItems(Context& ctx);
	Result ResolveControl(Context& ctx, const char* control = nullptr);

	Result SetUIVisible(Context& ctx);
	Result SetLayout(Context& ctx);
	Result ListWindows(Context& ctx);
	Result OpenPanel(Context& ctx);
	Result ClosePanel(Context& ctx);
	Result ResetPanel(Context& ctx);
	Result InspectUI(Context& ctx);
	Result FindControl(Context& ctx);
	Result Click(Context& ctx);
	Result Hover(Context& ctx);
	Result ScrollTo(Context& ctx);
	Result InputText(Context& ctx);
	Result SmokeTest(Context& ctx);


	void StartUI();
	const Item* Find(std::string_view control, int64_t objectId) const;

	using Interaction = void (*)(Automation&, ImGuiTestContext*);
	Result QueueInteraction(Context& ctx, Interaction action);
	Result FinishInteraction(Context& ctx);
	void Drive(ImGuiTestContext* ctx);

	static void DescribeItem(Writer& w, const Item& item);

	ImGuiTestEngine* m_engine = nullptr;
	ImGuiTest* m_action = nullptr;
	std::vector<Item> m_items;

	// The test engine may need several frames to finish an interaction.
	Interaction m_interaction = nullptr;
	std::string m_text;
	ImGuiID m_target = 0;
	int64_t m_smokeObjectId = -1;
	bool m_showUI = false;
	uint64_t m_layoutReadyFrame = 0;
	bool m_manual = false;
	bool m_paused = false;
	bool m_modified = false;
	uint32_t m_interventions = 0;

	std::mutex m_mutex;
	std::string m_request;
	std::string m_reply;
	std::string m_capture;
	uint64_t m_frame = 0;
	uint64_t m_captureFrame = 0;
	uint32_t m_generation = 0;
	ObjectDiagnostics m_captureStats;
	bool m_quit = false;
	std::jthread m_worker;
};
