
#include "pch.h"
#include "SceneObjectsPanel.h"

#include "meshgen/Application.h"
#include "meshgen/ApplicationConfig.h"
#include "meshgen/EQComponents.h"
#include "meshgen/Editor.h"
#include "meshgen/Scene.h"
#include "meshgen/SelectionManager.h"
#include "meshgen/Automation.h"
#include "meshgen/ZoneProject.h"
#include "meshgen/ZoneRenderManager.h"
#include "eqglib/eqg_geometry.h"
#include "eqglib/eqg_light.h"
#include "eqglib/eqg_terrain.h"
#include "eqglib/str_util.h"
#include "imgui/fonts/IconsLucide.h"
#include "imgui/scoped_helpers.h"

#include "entt/entity/handle.hpp"
#include "glm/gtc/type_ptr.hpp"
#include "mq/base/Config.h"

#include <algorithm>

SceneObjectsPanel::SceneObjectsPanel(Editor* app)
	: PanelWindow("Scene Objects", "SceneObjectsPanel")
	, m_editor(app)
{
	if ((m_project = m_editor->GetProject()))
		m_scene = m_project->GetScene();
}

SceneObjectsPanel::~SceneObjectsPanel()
{
	SaveFilterSettings();
}

void SceneObjectsPanel::Initialize()
{
	PanelWindow::Initialize();
	LoadFilterSettings();
}

bool SceneObjectsPanel::ResetState()
{
	m_searchFilter[0] = '\0';
	m_filterByDistance = false;
	m_distanceFilter = 100.0f;
	m_propertiesHeight = 200.0f;

	m_showActors = true;
	m_showDynamicObjects = true;
	m_showLights = true;
	m_showAreas = true;
	m_showOther = true;
	return true;
}

void SceneObjectsPanel::LoadFilterSettings()
{
	const std::string& settingsFile = g_config.GetSettingsFileName();

	m_showActors = mq::GetPrivateProfileBool(settingsName, "ShowActors", m_showActors, settingsFile);
	m_showDynamicObjects = mq::GetPrivateProfileBool(settingsName, "ShowDynamicObjects", m_showDynamicObjects, settingsFile);
	m_showLights = mq::GetPrivateProfileBool(settingsName, "ShowLights", m_showLights, settingsFile);
	m_showAreas = mq::GetPrivateProfileBool(settingsName, "ShowAreas", m_showAreas, settingsFile);
	m_showOther = mq::GetPrivateProfileBool(settingsName, "ShowOther", m_showOther, settingsFile);
}

void SceneObjectsPanel::SaveFilterSettings()
{
	const std::string& settingsFile = g_config.GetSettingsFileName();

	mq::WritePrivateProfileBool(settingsName, "ShowActors", m_showActors, settingsFile);
	mq::WritePrivateProfileBool(settingsName, "ShowDynamicObjects", m_showDynamicObjects, settingsFile);
	mq::WritePrivateProfileBool(settingsName, "ShowLights", m_showLights, settingsFile);
	mq::WritePrivateProfileBool(settingsName, "ShowAreas", m_showAreas, settingsFile);
	mq::WritePrivateProfileBool(settingsName, "ShowOther", m_showOther, settingsFile);
}

void SceneObjectsPanel::OnProjectChanged(const std::shared_ptr<ZoneProject>& zoneProject)
{
	if ((m_project = zoneProject))
		m_scene = m_project->GetScene();
	else
		m_scene = nullptr;
}

bool SceneObjectsPanel::PassesFilter(const entt::handle& handle) const
{
	// Type filter
	if (handle.any_of<DynamicObjectComponent>())
	{
		if (!m_showDynamicObjects)
			return false;
	}
	else if (handle.any_of<ActorComponent>())
	{
		if (!m_showActors)
			return false;
	}
	else if (handle.any_of<PointLightComponent>())
	{
		if (!m_showLights)
			return false;
	}
	else if (handle.any_of<AreaComponent, WldAreaComponent>())
	{
		if (!m_showAreas)
			return false;
	}
	else
	{
		if (!m_showOther)
			return false;
	}

	// Text filter
	if (m_searchFilter[0] != '\0')
	{
		auto* identity = handle.try_get<IdentityComponent>();
		if (!identity)
			return false;

		if (mq::ci_find_substr(identity->name, m_searchFilter) == -1)
			return false;
	}

	return true;
}

static bool SmallToolbarToggle(const char* icon, const char* tooltip, bool active)
{
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2, 2));
	ImGui::PushStyleColor(ImGuiCol_Button, active ? IM_COL32(66, 150, 250, 102) : IM_COL32(128, 128, 128, 40));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? IM_COL32(66, 150, 250, 200) : IM_COL32(128, 128, 128, 150));
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, active ? IM_COL32(66, 150, 250, 255) : IM_COL32(128, 128, 128, 100));
	ImGui::PushStyleColor(ImGuiCol_Text, active ? IM_COL32(255, 255, 255, 255) : IM_COL32(160, 160, 160, 200));
	ImGui::PushFont(LCIconFont, 0.0f);

	bool pressed = ImGui::Button(icon, ImVec2(22, 22));

	ImGui::PopFont();
	ImGui::PopStyleColor(4);
	ImGui::PopStyleVar();

	if (tooltip)
		ImGui::SetItemTooltip("%s", tooltip);

	return pressed;
}

void SceneObjectsPanel::DrawToolbar()
{
	// Type filter buttons
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2, 0));

	if (SmallToolbarToggle(ICON_LC_BOX "##ShowActors", "Show/Hide Actors", m_showActors))
	{
		m_showActors = !m_showActors;
		SaveFilterSettings();
	}
	ImGui::SameLine();

	if (SmallToolbarToggle(ICON_LC_DOOR_OPEN "##ShowDynamicObjects", "Show/Hide Dynamic Objects", m_showDynamicObjects))
	{
		m_showDynamicObjects = !m_showDynamicObjects;
		SaveFilterSettings();
	}
	ImGui::SameLine();

	if (Automation* automation = Application::Get().GetAutomation())
	{
		automation->RecordItem("dynamic", -1, true, m_showDynamicObjects);
	}

	if (SmallToolbarToggle(ICON_LC_LIGHTBULB "##ShowLights", "Show/Hide Lights", m_showLights))
	{
		m_showLights = !m_showLights;
		SaveFilterSettings();
	}
	ImGui::SameLine();

	if (SmallToolbarToggle(ICON_LC_HEXAGON "##ShowAreas", "Show/Hide Areas", m_showAreas))
	{
		m_showAreas = !m_showAreas;
		SaveFilterSettings();
	}
	ImGui::SameLine();

	if (SmallToolbarToggle(ICON_LC_SHAPES "##ShowOther", "Show/Hide Other", m_showOther))
	{
		m_showOther = !m_showOther;
		SaveFilterSettings();
	}

	ImGui::PopStyleVar();

	// Search filter
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
	ImGui::InputTextWithHint("##Search", ICON_LC_SEARCH " Filter...", m_searchFilter, sizeof(m_searchFilter));

	if (Automation* automation = Application::Get().GetAutomation())
	{
		automation->RecordItem("filter");
	}
}

static int GetTypeOrder(const entt::handle& h)
{
	if (h.any_of<DynamicObjectComponent>())
		return -1;
	if (h.any_of<ActorComponent>())
		return 0;
	if (h.any_of<PointLightComponent>())
		return 1;
	if (h.any_of<AreaComponent>())
		return 2;
	if (h.any_of<WldAreaComponent>())
		return 2;

	return 3;
}

void SceneObjectsPanel::OnImGuiRender(bool* p_open)
{
	if (ImGui::Begin(panelName.c_str(), p_open))
	{
		if (m_project && !m_project->IsBusy())
		{
			// Toolbar with filter buttons and search
			DrawToolbar();

			ImGui::Spacing();

			ImGui::Checkbox("Filter by distance", &m_filterByDistance);

			if (m_filterByDistance)
			{
				ImGui::SliderFloat("Distance Filter", &m_distanceFilter, 0.0f, 1000.0f);
			}

			// Entity list

			mq::imgui::ScopedStyleStack cellPadding(ImGuiStyleVar_CellPadding, ImVec2(4.0f, 0.0f));

			float propertiesHeight = 0.0f;
			SelectionManager* selMgr = m_editor->GetSelectionManager();
			if (!selMgr->GetSelection().empty())
				propertiesHeight = m_propertiesHeight + 4.0f;

			ImVec2 tableSize = ImGui::GetContentRegionAvail();
			tableSize.y -= propertiesHeight;

			// Table
			{
				ImGuiTableFlags tableFlags = ImGuiTableFlags_NoPadInnerX
					| ImGuiTableFlags_Resizable
					| ImGuiTableFlags_Reorderable
					| ImGuiTableFlags_ScrollY
					| ImGuiTableFlags_Sortable;

				constexpr int numColumns = 4;
				glm::vec3 cameraPos = m_editor->GetCamera().GetPosition();

				enum ColumnId
				{
					Col_Visible = 0,
					Col_Name,
					Col_Type,
					Col_Distance,
				};

				if (ImGui::BeginTable("##SceneObjectsTable", numColumns, tableFlags, tableSize))
				{
					ImGui::TableSetupColumn("##Vis", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize | ImGuiTableColumnFlags_NoSort, 20.0f, Col_Visible);
					ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_DefaultSort, 0, Col_Name);
					ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 100.0f, Col_Type);
					ImGui::TableSetupColumn("Dist", ImGuiTableColumnFlags_WidthFixed, 55.0f, Col_Distance);

					ImGui::TableSetupScrollFreeze(0, 1);
					ImGui::TableHeadersRow();

					// Collect visible entities with computed distances
					struct EntityEntry
					{
						entt::handle handle;
						float distance;
					};
					std::vector<EntityEntry> entries;

					auto view = m_scene->GetAllEntitiesWith<IdentityComponent>();
					for (auto entity : view)
					{
						entt::handle handle{ m_scene->GetRegistry(), entity };

						if (!handle.any_of<HierarchicalComponent>())
							continue;

						if (!GetParent(handle).valid())
						{
							if (!PassesFilter(handle))
								continue;

							float distance = 0.0f;
							const bool unplaced = handle.any_of<DynamicObjectComponent>()
								&& !handle.any_of<ActorComponent>();

							if (!unplaced)
							{
								if (auto xform = handle.try_get<TransformComponent>(); xform)
								{
									distance = glm::distance(xform->position, cameraPos);

									if (m_filterByDistance && distance > m_distanceFilter)
										continue;
								}
							}

							entries.push_back({.handle = handle, .distance = distance });
						}
					}

					// Sort based on table sort specs
					if (ImGuiTableSortSpecs* sortSpecs = ImGui::TableGetSortSpecs())
					{
						if (sortSpecs->SpecsCount > 0)
						{
							const ImGuiTableColumnSortSpecs& spec = sortSpecs->Specs[0];
							bool ascending = (spec.SortDirection == ImGuiSortDirection_Ascending);

							std::ranges::sort(entries,
								[&](const EntityEntry& a, const EntityEntry& b)
							{
								int cmp = 0;

								switch (spec.ColumnIndex)
								{
								case Col_Name:
								{
									cmp = mq::ci_string_compare(
										a.handle.get<IdentityComponent>().name,
										b.handle.get<IdentityComponent>().name);
									break;
								}

								case Col_Type:
								{
									cmp = GetTypeOrder(a.handle) - GetTypeOrder(b.handle);
									break;
								}

								case Col_Distance:
									if (a.distance < b.distance) cmp = -1;
									else if (a.distance > b.distance) cmp = 1;
									break;
								}
								return ascending ? cmp < 0 : cmp > 0;
							});
						}
					}

					for (auto& entry : entries)
					{
						DrawEntityRow(entry.handle, entry.distance);
					}

					ImGui::EndTable();
				}
			}

			// Properties section for selected entity
			DrawSelectedProperties();
		}
		
	}

	ImGui::End();
}

void SceneObjectsPanel::DrawEntityRow(const entt::handle& entity, float distance)
{
	IdentityComponent& tag = entity.get<IdentityComponent>();
	std::string_view name = tag.name;
	if (name.empty())
		name = "Unnamed";

	ImGui::PushID(static_cast<int>(entity.entity()));

	ImGui::TableNextRow();

	SelectionManager* selMgr = m_editor->GetSelectionManager();
	bool isSelected = selMgr->IsSelected(entity.entity());
	bool isHidden = entity.any_of<HiddenComponent>();

	// Visibility toggle column
	ImGui::TableNextColumn();
	{
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 0));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
		ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(0, 0, 0, 0));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(128, 128, 128, 80));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(128, 128, 128, 120));
		ImGui::PushStyleColor(ImGuiCol_Text, isHidden ? IM_COL32(128, 128, 128, 100) : IM_COL32(200, 200, 200, 255));

		ImGui::PushFont(LCIconFont, 0.0f);

		const char* icon = isHidden ? ICON_LC_EYE_OFF "##vis" : ICON_LC_EYE "##vis";

		ImGui::BeginDisabled(entity.any_of<DynamicObjectComponent>() && !entity.any_of<ActorComponent>());
		if (ImGui::Button(icon, ImVec2(18, 18)))
		{
			m_project->SetEntityVisible(entity.entity(), isHidden);
		}

		if (Automation* automation = Application::Get().GetAutomation())
		{
			if (const DynamicObjectComponent* object = entity.try_get<DynamicObjectComponent>())
				automation->RecordItem("visibility", object->id, entity.any_of<ActorComponent>(), !isHidden);
		}

		ImGui::EndDisabled();

		ImGui::PopFont();

		ImGui::PopStyleColor(4);
		ImGui::PopStyleVar(2);
	}

	// Name column
	ImGui::TableNextColumn();

	ImGuiSelectableFlags selectableFlags = ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap;
	if (ImGui::Selectable("##row", isSelected, selectableFlags, ImVec2(0, 0)))
	{
		if (!ImGui::GetIO().KeyCtrl)
			selMgr->Clear();
		selMgr->Select(entity.entity());
	}

	if (Automation* automation = Application::Get().GetAutomation())
	{
		if (const DynamicObjectComponent* object = entity.try_get<DynamicObjectComponent>())
			automation->RecordItem("row", object->id, true, isSelected);
	}

	ImGui::SameLine();
	ImGui::Text("%.*s", static_cast<int>(name.size()), name.data());

	ImGui::TableNextColumn();

	if (auto* object = entity.try_get<DynamicObjectComponent>())
	{
		ImGui::Text("Object #%u", object->id);
	}
	else if (auto actor = entity.try_get<ActorComponent>())
	{
		if (actor->actor->GetSimpleModel())
			ImGui::TextUnformatted("Simple Actor");
		else if (actor->actor->GetHierarchicalModel())
			ImGui::TextUnformatted("Hierarchical Actor");
		else
			ImGui::TextUnformatted("Actor (Other)");
	}
	else if (entity.try_get<PointLightComponent>())
	{
		ImGui::TextUnformatted("Point Light");
	}
	else if (entity.try_get<AreaComponent>())
	{
		ImGui::TextUnformatted("Area Volume");
	}
	else if (entity.try_get<WldAreaComponent>())
	{
		ImGui::TextUnformatted("Area Volume");
	}

	// Distance column
	ImGui::TableNextColumn();
	if (distance > 0.0f)
	{
		ImGui::Text("%.2f", distance);
	}

	ImGui::PopID();
}

void SceneObjectsPanel::DrawSelectedProperties()
{
	SelectionManager* selMgr = m_editor->GetSelectionManager();
	const auto& selection = selMgr->GetSelection();

	if (selection.empty())
		return;

	// Only show properties for single selection
	if (selection.size() != 1)
		return;

	entt::entity selectedEntity = selection[0];
	entt::registry& registry = m_scene->GetRegistry();

	if (!registry.valid(selectedEntity))
		return;

	// Check if we have any displayable properties
	bool hasProperties = registry.any_of<PointLightComponent, ActorComponent, DynamicObjectComponent, AreaComponent, WldAreaComponent>(selectedEntity);
	if (!hasProperties)
		return;

	// Draw resize handle
	ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_SeparatorHovered));
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::GetStyleColorVec4(ImGuiCol_SeparatorActive));

	ImGui::Button("##PropertiesResizer", ImVec2(-1, 4.0f));
	if (ImGui::IsItemActive())
	{
		float delta = ImGui::GetIO().MouseDelta.y;
		m_propertiesHeight = std::clamp(m_propertiesHeight - delta, 80.0f, 500.0f);
	}
	if (ImGui::IsItemHovered())
	{
		ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
	}

	ImGui::PopStyleColor(3);

	if (ImGui::BeginChild("PropertiesContent", ImVec2(0, m_propertiesHeight), ImGuiChildFlags_Borders))
	{
		if (registry.any_of<PointLightComponent>(selectedEntity))
		{
			if (ImGui::CollapsingHeader("Point Light Properties", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto* lightComp = registry.try_get<PointLightComponent>(selectedEntity);

				if (auto* identity = registry.try_get<IdentityComponent>(selectedEntity))
				{
					ImGui::LabelText("Name", "%s", identity->name.c_str());
				}

				if (auto* xform = registry.try_get<TransformComponent>(selectedEntity))
				{
					ImGui::LabelText("Position", "%.1f, %.1f, %.1f", xform->position.x, xform->position.y, xform->position.z);
				}

				bool changed = false;

				if (ImGui::ColorEdit3("Color", glm::value_ptr(lightComp->color)))
				{
					changed = true;
				}

				if (ImGui::DragFloat("Radius", &lightComp->radius, 1.0f, 0.0f, 10000.0f, "%.1f"))
				{
					changed = true;
				}

				if (ImGui::Button("Reset"))
				{
					lightComp->color = lightComp->light->GetDefinition()->GetColor(0);
					lightComp->radius = lightComp->light->GetRadius();
					changed = true;
				}

				if (changed)
				{
					m_project->GetRenderManager()->InvalidateScene();
				}
			}
		}

		if (auto* object = registry.try_get<DynamicObjectComponent>(selectedEntity))
		{
			ImGui::Text("Object ID: %u   Type: %d", object->id, object->type);
			if (!registry.any_of<ActorComponent>(selectedEntity))
				ImGui::TextDisabled("No geometry: missing model or transform");
			else if (!object->IsStationary())
				ImGui::TextDisabled("Excluded from navmesh: non-stationary");
		}

		if (registry.any_of<ActorComponent>(selectedEntity))
		{
			DrawActorProperties(selectedEntity);
		}

		if (registry.any_of<AreaComponent, WldAreaComponent>(selectedEntity))
		{
			DrawAreaProperties(selectedEntity);
		}
	}
	ImGui::EndChild();
}

void SceneObjectsPanel::DrawActorProperties(entt::entity entity)
{
	entt::registry& registry = m_scene->GetRegistry();
	auto* actorComp = registry.try_get<ActorComponent>(entity);
	if (!actorComp || !actorComp->actor)
		return;

	if (ImGui::CollapsingHeader("Actor Properties", ImGuiTreeNodeFlags_DefaultOpen))
	{
		if (auto* identity = registry.try_get<IdentityComponent>(entity))
		{
			ImGui::LabelText("Name", "%s", identity->name.c_str());
		}

		auto* actor = actorComp->actor.get();
		ImGui::LabelText("Tag", "%s", actor->GetTag().c_str());
		//ImGui::LabelText("Definition", "%s", actor->GetDefinition()->GetTag().c_str());

		if (auto* xform = registry.try_get<TransformComponent>(entity))
		{
			ImGui::LabelText("Position", "%.2f, %.2f, %.2f", xform->position.x, xform->position.y, xform->position.z);

			glm::vec3 rotDeg = glm::degrees(xform->GetRotationEuler());
			ImGui::LabelText("Rotation", "%.1f, %.1f, %.1f", rotDeg.x, rotDeg.y, rotDeg.z);

			ImGui::LabelText("Scale", "%.3f, %.3f, %.3f", xform->scale.x, xform->scale.y, xform->scale.z);
		}

		if (auto* collision = registry.try_get<CollisionComponent>(entity))
		{
			ImGui::LabelText("Bounding Radius", "%.1f", collision->boundingRadius);
		}

		if (actor->GetSimpleModel())
		{
			ImGui::LabelText("Model Type", "Simple");
		}
		else if (actor->GetHierarchicalModel())
		{
			ImGui::LabelText("Model Type", "Hierarchical");
		}

		ImGui::LabelText("Actor Scale", "%.3f", actor->GetScale());
	}
}

static void DrawAreaEnvironment(const eqg::AreaEnvironment& environment)
{
	if (environment.type != 0)
	{
		const char* labelText = "Unknown";

		switch (environment.type)
		{
		case eqg::AreaEnvironment::UnderWater: labelText = "UnderWater"; break;
		case eqg::AreaEnvironment::UnderSlime: labelText = "UnderSlime"; break;
		case eqg::AreaEnvironment::UnderLava: labelText = "UnderLava"; break;
		case eqg::AreaEnvironment::UnderIceWater: labelText = "UnderIceWater"; break;
		case eqg::AreaEnvironment::UnderWater2: labelText = "UnderWater2"; break;
		case eqg::AreaEnvironment::UnderWater3: labelText = "UnderWater3"; break;
		case eqg::AreaEnvironment::Fog: labelText = "Fog"; break;
		case eqg::AreaEnvironment::Portal: labelText = "Portal"; break;
		case eqg::AreaEnvironment::Type_None: break;
		default: break;
		}
		ImGui::LabelText("Environment Type", "%s (%d)", labelText, environment.type);
	}

	if (environment.flags != 0)
	{
		std::string flagsStr;
		if (environment.flags & eqg::AreaEnvironment::Flags::Mover) flagsStr += "Mover, ";
		if (environment.flags & eqg::AreaEnvironment::Flags::Pain) flagsStr += "Pain, ";
		if (environment.flags & eqg::AreaEnvironment::Flags::Slippery) flagsStr += "Slippery, ";
		if (environment.flags & eqg::AreaEnvironment::Flags::Kill) flagsStr += "Kill, ";
		if (environment.flags & eqg::AreaEnvironment::Flags::Teleport) flagsStr += "Teleport, ";
		if (environment.flags & eqg::AreaEnvironment::Flags::TeleportIndex) flagsStr += "TeleportIndex, ";
		if (!flagsStr.empty())
			flagsStr.pop_back(); // Remove trailing space
		if (!flagsStr.empty())
			flagsStr.pop_back(); // Remove trailing comma
		ImGui::LabelText("Environment Flags", "%s (%d)", flagsStr.c_str(), environment.flags);
	}

	if (environment.teleportIndex != -1)
	{
		ImGui::LabelText("Teleport Index", "%d", environment.teleportIndex);
	}

	if (environment.hasTeleportEntry != 0)
	{
		ImGui::LabelText("Has Teleport Entry", "Yes");
	}
}

void SceneObjectsPanel::DrawAreaProperties(entt::entity entity)
{
	entt::registry& registry = m_scene->GetRegistry();

	if (ImGui::CollapsingHeader("Area Properties", ImGuiTreeNodeFlags_DefaultOpen))
	{
		if (auto* identity = registry.try_get<IdentityComponent>(entity))
		{
			ImGui::LabelText("Name", "%s", identity->name.c_str());
		}

		if (auto* xform = registry.try_get<TransformComponent>(entity))
		{
			ImGui::LabelText("Position", "%.2f, %.2f, %.2f", xform->position.x, xform->position.y, xform->position.z);
		}

		if (auto* areaComp = registry.try_get<AreaComponent>(entity))
		{
			ImGui::LabelText("Type", "Terrain Area");

			ImGui::LabelText("Name", "%s", areaComp->area->name.c_str());
			
			DrawAreaEnvironment(areaComp->area->environment);

			ImColor col = areaComp->color.ToImColor();
			ImGui::ColorEdit4("Color", &col.Value.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoPicker);
		}

		if (auto* wldArea = registry.try_get<WldAreaComponent>(entity))
		{
			ImGui::LabelText("Type", "WLD Area");
			ImGui::LabelText("Area Index", "%u", wldArea->areaIndex);

			DrawAreaEnvironment(wldArea->environment);

			if (wldArea->teleport.zoneId != 0)
			{
				ImGui::LabelText("Teleport Zone", "%d", wldArea->teleport.zoneId);
			}

			if (wldArea->teleport.teleportIndex != -1)
			{
				ImGui::LabelText("Teleport Index", "%d", wldArea->teleport.teleportIndex);
			}

			ImVec4 col = ImVec4(
				wldArea->color.Red / 255.0f,
				wldArea->color.Green / 255.0f,
				wldArea->color.Blue / 255.0f,
				wldArea->color.Alpha / 255.0f
			);
			ImGui::ColorEdit4("Color", &col.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoPicker);
		}
	}
}
