#include "pch.h"
#include "Automation.h"

#include "meshgen/Editor.h"
#include "meshgen/PanelManager.h"
#include "meshgen/RenderManager.h"

#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"
#include "imgui_test_engine/imgui_te_engine.h"
#include "imgui_test_engine/imgui_te_context.h"

const Automation::Item* Automation::Find(std::string_view control, int64_t objectId) const
{
	const Item* result = nullptr;

	for (const Item& item : m_items)
	{
		if (item.control != control || item.objectId != objectId)
			continue;

		// Don't click an arbitrary control if two items match the request.
		if (result)
			return nullptr;

		result = &item;
	}

	return result;
}

void Automation::Drive(ImGuiTestContext* ctx)
{
	ctx->SetRef("Scene Objects");
	m_interaction(*this, ctx);

	// Let the panel reflect the interaction before reporting completion.
	ctx->Yield(2);
}

void Automation::StartUI()
{
	m_engine = ImGuiTestEngine_CreateContext();

	ImGuiTestEngineIO& io = ImGuiTestEngine_GetIO(m_engine);
	io.ConfigSavedSettings = false;
	io.ConfigMouseDrawCursor = false;
	io.ConfigFixedDeltaTime = 1.f / 60;
	io.ConfigLogToTTY = true;
	io.ConfigRestoreFocusAfterTests = false;

	ImGuiTestEngine_Start(m_engine, ImGui::GetCurrentContext());

	m_action = IM_REGISTER_TEST(m_engine, "meshgen", "scene_objects");
	m_action->UserData = this;
	m_action->TestFunc = [](ImGuiTestContext* ctx) {
		static_cast<Automation*>(ctx->Test->UserData)->Drive(ctx);
	};
}

void Automation::StopUI()
{
	if (m_worker.joinable())
	{
		m_worker.request_stop();
		m_worker.join();
	}

	if (m_engine)
	{
		ImGuiTestEngine_Stop(m_engine);
	}
}

void Automation::DestroyUI()
{
	if (m_engine)
	{
		ImGuiTestEngine_DestroyContext(m_engine);
	}

	m_engine = nullptr;
}

void Automation::PostSwap()
{
	if (m_engine)
	{
		ImGuiTestEngine_PostSwap(m_engine);
	}
}

void Automation::BeginFrame()
{
	m_items.clear();
}

void Automation::RecordItem(const char* control, int64_t objectId, bool enabled, bool checked)
{
	if (!m_engine)
	{
		return;
	}

	// ImGui's item queries describe the last control the panel submitted.
	m_items.push_back({
		.control = control,
		.objectId = objectId,
		.id = ImGui::GetItemID(),
		.min = ImGui::GetItemRectMin(),
		.max = ImGui::GetItemRectMax(),
		.visible = ImGui::IsItemVisible(),
		.enabled = enabled,
		.checked = checked
	});
}

Automation::Result Automation::SetUIVisible(Context& ctx)
{
	const rapidjson::Document& req = ctx.request;
	if (!req.HasMember("visible") || !req["visible"].IsBool())
		return std::unexpected("visible must be boolean");

	m_showUI = req["visible"].GetBool();
	return {};
}

Automation::Result Automation::SetLayout(Context& ctx)
{
	if (m_layoutReadyFrame)
	{
		if (m_frame < m_layoutReadyFrame)
			return ctx.WaitForNextFrame();

		m_layoutReadyFrame = 0;
		return {};
	}

	const rapidjson::Document& req = ctx.request;
	PanelManager* panels = ctx.editor.GetPanelManager();
	if (!req.HasMember("panels") || !req["panels"].IsArray())
		return std::unexpected("panels must be an array");

	std::unordered_map<std::string, std::string> requested;
	for (const rapidjson::Value& name : req["panels"].GetArray())
	{
		if (!name.IsString() || !requested.try_emplace(std::string(name.GetString(), name.GetStringLength())).second)
			return std::unexpected("expected unique panel names");
	}

	if (req.HasMember("docks"))
	{
		if (!req["docks"].IsObject())
			return std::unexpected("docks must map panel names to dock names");

		const rapidjson::Value& docks = req["docks"];
		for (auto entry = docks.MemberBegin(); entry != docks.MemberEnd(); ++entry)
		{
			auto panelIter = requested.find(std::string(entry->name.GetString(), entry->name.GetStringLength()));
			if (panelIter == requested.end() || !entry->value.IsString() || !entry->value.GetStringLength())
				return std::unexpected("expected a dock name for a requested panel");

			panelIter->second.assign(entry->value.GetString(), entry->value.GetStringLength());
		}
	}

	std::unordered_map<std::string, float> ratios;
	if (req.HasMember("ratios"))
	{
		const rapidjson::Value& values = req["ratios"];
		if (!values.IsObject())
			return std::unexpected("ratios must map dock names to fractions");

		for (auto entry = values.MemberBegin(); entry != values.MemberEnd(); ++entry)
		{
			if (!entry->value.IsNumber())
				return std::unexpected("expected a numeric dock ratio");

			ratios.emplace(std::string(entry->name.GetString(), entry->name.GetStringLength()), entry->value.GetFloat());
		}
	}

	if (const char* error = panels->SetPanelLayout(requested, ratios))
		return std::unexpected(error);

	// The first UI frame creates the dockspace, the next docks the windows,
	// and the following frame reports their final positions.
	m_showUI = true;
	m_layoutReadyFrame = m_frame + 3;
	return ctx.WaitForNextFrame();
}

Automation::Result Automation::RequireUI() const
{
	if (!m_showUI)
		return std::unexpected("editor panels are hidden; use ui.layout or ui.setVisible first");

	return {};
}

Automation::Result Automation::ResolveItems(Context& ctx)
{
	if (Result result = RequireUI(); !result)
		return result;

	const rapidjson::Document& req = ctx.request;
	if (req.HasMember("objectId"))
	{
		if (!req["objectId"].IsUint())
			return std::unexpected("invalid object ID");

		ctx.objectId = req["objectId"].GetUint();
	}

	return {};
}

Automation::Result Automation::ResolveControl(Context& ctx, const char* control)
{
	if (Result result = ResolveItems(ctx); !result)
		return result;

	if (!control)
	{
		const rapidjson::Document& req = ctx.request;
		if (!req.HasMember("control") || !req["control"].IsString())
			return std::unexpected("control required");

		control = req["control"].GetString();
	}

	ctx.item = Find(control, ctx.objectId);
	if (!ctx.item)
		return std::unexpected("control absent or ambiguous");

	return {};
}

Automation::Result Automation::ResolvePanel(Context& ctx)
{
	if (Result result = RequireUI(); !result)
		return result;

	const rapidjson::Document& req = ctx.request;
	if (!req.HasMember("panel") || !req["panel"].IsString())
		return std::unexpected("panel name required");

	const std::string_view name(req["panel"].GetString(), req["panel"].GetStringLength());
	std::shared_ptr<PanelWindow> panel = ctx.editor.GetPanelManager()->GetPanel<PanelWindow>(name);
	if (!panel || panel->panelName != name)
		return std::unexpected("unknown panel");

	ctx.panel = panel.get();
	return {};
}

Automation::Result Automation::OpenPanel(Context& ctx)
{
	if (Result result = ResolvePanel(ctx); !result)
		return result;

	ctx.panel->isOpen = true;
	return {};
}

Automation::Result Automation::ClosePanel(Context& ctx)
{
	if (Result result = ResolvePanel(ctx); !result)
		return result;

	ctx.panel->isOpen = false;
	return {};
}

Automation::Result Automation::ResetPanel(Context& ctx)
{
	if (Result result = ResolvePanel(ctx); !result)
		return result;

	if (!ctx.panel->ResetState())
		return std::unexpected("panel does not support reset");

	return {};
}

static void WriteRect(rapidjson::Writer<rapidjson::StringBuffer>& w, ImVec2 min, ImVec2 max)
{
	w.Key("rect");
	w.StartArray();
	for (float coordinate : { min.x, min.y, max.x, max.y })
		w.Int(static_cast<int>(coordinate));
	w.EndArray();
}

Automation::Result Automation::ListWindows(Context& ctx)
{
	Writer& w = ctx.reply;
	w.Key("windows");
	w.StartArray();
	for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows)
	{
		if (!window->Active || window->Hidden || window->IsFallbackWindow)
			continue;

		w.StartObject();
		w.Key("name");
		w.String(window->Name);
		WriteRect(w, window->Pos, window->Pos + window->Size);
		w.EndObject();
	}
	w.EndArray();

	// Screenshots use left, top, right, bottom rather than origin and size.
	const glm::ivec4& viewport = g_render->GetViewport();
	w.Key("viewport");
	w.StartArray();
	w.Int(viewport.x);
	w.Int(viewport.y);
	w.Int(viewport.x + viewport.z);
	w.Int(viewport.y + viewport.w);
	w.EndArray();
	return {};
}

void Automation::DescribeItem(Writer& w, const Item& item)
{
	w.StartObject();
	w.Key("control");
	w.String(item.control);

	if (item.objectId >= 0)
	{
		w.Key("objectId");
		w.Int64(item.objectId);
	}

	w.Key("enabled");
	w.Bool(item.enabled);
	w.Key("checked");
	w.Bool(item.checked);
	w.Key("visible");
	w.Bool(item.visible);
	WriteRect(w, item.min, item.max);
	w.EndObject();
}

Automation::Result Automation::InspectUI(Context& ctx)
{
	if (Result result = ResolveItems(ctx); !result)
		return result;

	Writer& w = ctx.reply;
	w.Key("items");
	w.StartArray();
	for (const Item& item : m_items)
	{
		if (ctx.objectId < 0 || ctx.objectId == item.objectId)
			DescribeItem(w, item);
	}
	w.EndArray();
	return {};
}

Automation::Result Automation::FindControl(Context& ctx)
{
	if (Result result = ResolveControl(ctx); !result)
		return result;

	ctx.reply.Key("item");
	DescribeItem(ctx.reply, *ctx.item);
	return {};
}

Automation::Result Automation::QueueInteraction(Context& ctx, Interaction action)
{
	// A disabled control can be inspected but must not receive input.
	if (!ctx.item->enabled)
		return std::unexpected("control disabled");

	m_target = ctx.item->id;
	m_interaction = action;
	ImGuiTestEngine_QueueTest(m_engine, m_action);
	return ctx.WaitForNextFrame();
}

Automation::Result Automation::FinishInteraction(Context& ctx)
{
	if (!ImGuiTestEngine_IsTestQueueEmpty(m_engine))
		return ctx.WaitForNextFrame();

	m_interaction = nullptr;
	if (m_action->Output.Status != ImGuiTestStatus_Success)
		return std::unexpected("ImGui interaction failed");

	return {};
}

Automation::Result Automation::Click(Context& ctx)
{
	if (Result result = ResolveControl(ctx); !result)
		return result;

	return QueueInteraction(ctx, [](Automation& ui, ImGuiTestContext* test) {
		test->ItemClick(ui.m_target);
	});
}

Automation::Result Automation::Hover(Context& ctx)
{
	if (Result result = ResolveControl(ctx); !result)
		return result;

	return QueueInteraction(ctx, [](Automation& ui, ImGuiTestContext* test) {
		test->MouseMove(ui.m_target);
	});
}

Automation::Result Automation::ScrollTo(Context& ctx)
{
	if (Result result = ResolveControl(ctx); !result)
		return result;

	return QueueInteraction(ctx, [](Automation& ui, ImGuiTestContext* test) {
		test->ScrollToItemY(ui.m_target);
	});
}

Automation::Result Automation::InputText(Context& ctx)
{
	if (Result result = ResolveControl(ctx); !result)
		return result;

	const rapidjson::Document& req = ctx.request;
	if (std::string_view(ctx.item->control) != "filter" || !req.HasMember("text") || !req["text"].IsString()
		|| req["text"].GetStringLength() >= 256)
		return std::unexpected("invalid filter input");

	m_text = req["text"].GetString();

	return QueueInteraction(ctx, [](Automation& ui, ImGuiTestContext* test) {
		test->ItemInputValue(ui.m_target, ui.m_text.c_str());
	});
}

Automation::Result Automation::SmokeTest(Context& command)
{
	if (Result result = ResolveControl(command, "row"); !result)
		return result;

	m_smokeObjectId = command.objectId;
	return QueueInteraction(command, [](Automation& ui, ImGuiTestContext* ctx) {
		// Select the object, then toggle its visibility twice to restore the original state.
		ctx->ScrollToItemY(ui.m_target);
		ctx->ItemClick(ui.m_target);
		ctx->Yield(3);

		const Item* row = ui.Find("row", ui.m_smokeObjectId);
		IM_CHECK(row && row->checked);

		const Item* eye = ui.Find("visibility", ui.m_smokeObjectId);
		IM_CHECK(eye);
		const bool initial = eye->checked;

		for (int i = 0; i < 2; ++i)
		{
			IM_CHECK(eye && eye->enabled);

			// The panel rebuilds the item list each frame. Keep only the ID across interactions.
			const ImGuiID id = eye->id;
			ctx->ScrollToItemY(id);
			ctx->ItemClick(id);
			ctx->Yield(2);

			eye = ui.Find("visibility", ui.m_smokeObjectId);
			const bool expected = i == 0 ? !initial : initial;
			IM_CHECK(eye && eye->checked == expected);
		}
	});
}
