
#include "pch.h"
#include "SceneObjectsPanel.h"

#include "eqglib/eqg_light.h"
#include "imgui/scoped_helpers.h"
#include "meshgen/EQComponents.h"
#include "meshgen/Editor.h"
#include "meshgen/Scene.h"
#include "meshgen/SelectionManager.h"
#include "meshgen/ZoneProject.h"
#include "meshgen/ZoneRenderManager.h"

#include "entt/entity/handle.hpp"
#include "glm/gtc/type_ptr.hpp"

SceneObjectsPanel::SceneObjectsPanel(Editor* app)
	: PanelWindow("Scene Objects", "SceneObjectsPanel")
	, m_editor(app)
{
	if ((m_project = m_editor->GetProject()))
		m_scene = m_project->GetScene();
}

SceneObjectsPanel::~SceneObjectsPanel()
{
}

void SceneObjectsPanel::OnProjectChanged(const std::shared_ptr<ZoneProject>& zoneProject)
{
	if ((m_project = zoneProject))
		m_scene = m_project->GetScene();
	else
		m_scene = nullptr;
}

void SceneObjectsPanel::OnImGuiRender(bool* p_open)
{
	if (ImGui::Begin(panelName.c_str(), p_open))
	{
		if (m_project && !m_project->IsBusy())
		{

			ImGui::Checkbox("Filter by distance", &m_filterByDistance);

			if (m_filterByDistance)
			{
				ImGui::SliderFloat("Distance Filter", &m_distanceFilter, 0.0f, 100.0f);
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
					| ImGuiTableFlags_ScrollY;

				constexpr int numColumns = 2;
				glm::vec3 cameraPos = m_editor->GetCamera().GetPosition();
				float distanceFilterSq = m_distanceFilter * m_distanceFilter;

				if (ImGui::BeginTable("##SceneObjectsTable", numColumns, tableFlags, tableSize))
				{
					ImGui::TableSetupColumn("Name");
					ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 100.0f);

					ImGui::TableSetupScrollFreeze(0, 1);
					ImGui::TableHeadersRow();

					auto view = m_scene->GetAllEntitiesWith<IdentityComponent>();
					for (auto entity : view)
					{
						entt::handle handle{ m_scene->GetRegistry(), entity };

						if (!handle.any_of<HierarchicalComponent>())
							continue;

						if (m_filterByDistance)
						{
							if (auto xform = handle.try_get<TransformComponent>())
							{
								float dist = glm::distance2(xform->position, cameraPos);

								if (dist > distanceFilterSq)
									continue;
							}
						}

						if (!GetParent(handle).valid())
						{
							DrawEntityRow(handle);
						}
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

void SceneObjectsPanel::DrawEntityRow(const entt::handle& entity)
{
	IdentityComponent& tag = entity.get<IdentityComponent>();
	std::string_view name = tag.name;
	if (name.empty())
		name = "Unnamed";

	ImGui::PushID(static_cast<int>(entity.entity()));

	ImGui::TableNextRow();

	SelectionManager* selMgr = m_editor->GetSelectionManager();
	bool isSelected = selMgr->IsSelected(entity.entity());

	ImGui::TableNextColumn();

	ImGuiSelectableFlags selectableFlags = ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap;
	if (ImGui::Selectable("##row", isSelected, selectableFlags, ImVec2(0, 0)))
	{
		if (!ImGui::GetIO().KeyCtrl)
			selMgr->Clear();
		selMgr->Select(entity.entity());
	}
	ImGui::SameLine();
	ImGui::Text("%.*s", static_cast<int>(name.size()), name.data());

	ImGui::TableNextColumn();

	if (auto actor = entity.try_get<ActorComponent>())
	{
		if (actor->actor->GetSimpleModel())
			ImGui::TextUnformatted("Simple Actor");
		else if (actor->actor->GetHierarchicalModel())
			ImGui::TextUnformatted("Hierarchical Actor");
		else
			ImGui::TextUnformatted("Actor (Unknown)");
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
		ImGui::TextUnformatted("Area Volume (old)");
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

	auto* lightComp = registry.try_get<PointLightComponent>(selectedEntity);
	if (!lightComp)
		return;

	// Draw resize handle
	ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImGui::GetStyleColorVec4(ImGuiCol_SeparatorHovered));
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImGui::GetStyleColorVec4(ImGuiCol_SeparatorActive));

	ImGui::Button("##PropertiesResizer", ImVec2(-1, 4.0f));
	if (ImGui::IsItemActive())
	{
		float delta = ImGui::GetIO().MouseDelta.y;
		m_propertiesHeight = std::clamp(m_propertiesHeight - delta, 80.0f, 400.0f);
	}
	if (ImGui::IsItemHovered())
	{
		ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
	}

	ImGui::PopStyleColor(3);

	if (ImGui::BeginChild("PropertiesContent", ImVec2(0, m_propertiesHeight), ImGuiChildFlags_Borders))
	{
		if (ImGui::CollapsingHeader("Point Light Properties", ImGuiTreeNodeFlags_DefaultOpen))
		{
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
				m_project->GetRenderManager()->InvalidatePointLights();
			}
		}
	}
	ImGui::EndChild();
}
