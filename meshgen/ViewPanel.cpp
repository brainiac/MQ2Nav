
#include "pch.h"
#include "ViewPanel.h"

#include "ZoneRenderManager.h"
#include "meshgen/ApplicationConfig.h"
#include "meshgen/Editor.h"
#include "meshgen/NavMeshTool.h"

#include "glm/gtc/type_ptr.hpp"

#include <mq/base/Config.h>

//============================================================================
// Standalone view settings persistence
//============================================================================

void SaveViewSettings(ZoneRenderManager* renderManager)
{
	if (!renderManager)
		return;

	const std::string& settingsFile = g_config.GetSettingsFileName();

	bool drawTextured = renderManager->GetGeometryRenderMode() != GeometryRenderMode::Collision;
	mq::WritePrivateProfileBool("ViewSettings", "DrawTextured", drawTextured, settingsFile);
	mq::WritePrivateProfileBool("ViewSettings", "UseVertexColors", renderManager->GetUseVertexColors(), settingsFile);
	mq::WritePrivateProfileBool("ViewSettings", "UseVertexTints", renderManager->GetUseVertexTints(), settingsFile);
	mq::WritePrivateProfileBool("ViewSettings", "DrawInvisibleWalls", renderManager->GetDrawInvisibleWalls(), settingsFile);
	mq::WritePrivateProfileFloat("ViewSettings", "InvisibleWallAlpha", renderManager->GetInvisibleWallAlpha(), settingsFile);
	mq::WritePrivateProfileBool("ViewSettings", "InvisibleWallsUnlit", renderManager->GetInvisibleWallsUnlit(), settingsFile);
	mq::WritePrivateProfileBool("ViewSettings", "UsePointLightShading", renderManager->UsePointLightShading(), settingsFile);
	mq::WritePrivateProfileBool("ViewSettings", "DrawAreaVolumes", renderManager->GetDrawAreaVolumes(), settingsFile);
	mq::WritePrivateProfileBool("ViewSettings", "DrawGrid", renderManager->GetDrawGrid(), settingsFile);
	mq::WritePrivateProfileBool("ViewSettings", "DrawPointLights", renderManager->GetDrawPointLights(), settingsFile);

	if (auto navMeshRender = renderManager->GetNavMeshRender())
	{
		mq::WritePrivateProfileBool("ViewSettings", "DrawNavMesh", navMeshRender->IsVisible(), settingsFile);
		mq::WritePrivateProfileInt("ViewSettings", "NavMeshFlags", static_cast<int>(navMeshRender->GetFlags()), settingsFile);
	}
}

void LoadAndApplyViewSettings(ZoneRenderManager* renderManager)
{
	if (!renderManager)
		return;

	const std::string& settingsFile = g_config.GetSettingsFileName();

	bool drawTextured = mq::GetPrivateProfileBool("ViewSettings", "DrawTextured", true, settingsFile);
	renderManager->SetGeometryRenderMode(drawTextured ? GeometryRenderMode::Models : GeometryRenderMode::Collision);
	renderManager->SetUseVertexColors(mq::GetPrivateProfileBool("ViewSettings", "UseVertexColors", true, settingsFile));
	renderManager->SetUseVertexTints(mq::GetPrivateProfileBool("ViewSettings", "UseVertexTints", true, settingsFile));
	renderManager->SetDrawInvisibleWalls(mq::GetPrivateProfileBool("ViewSettings", "DrawInvisibleWalls", false, settingsFile));
	renderManager->SetInvisibleWallAlpha(mq::GetPrivateProfileFloat("ViewSettings", "InvisibleWallAlpha", 0.25f, settingsFile));
	renderManager->SetInvisibleWallsUnlit(mq::GetPrivateProfileBool("ViewSettings", "InvisibleWallsUnlit", false, settingsFile));
	renderManager->SetUsePointLightShading(mq::GetPrivateProfileBool("ViewSettings", "UsePointLightShading", true, settingsFile));
	renderManager->SetDrawAreaVolumes(mq::GetPrivateProfileBool("ViewSettings", "DrawAreaVolumes", true, settingsFile));
	renderManager->SetDrawGrid(mq::GetPrivateProfileBool("ViewSettings", "DrawGrid", true, settingsFile));
	renderManager->SetDrawPointLights(mq::GetPrivateProfileBool("ViewSettings", "DrawPointLights", true, settingsFile));

	auto navMeshRender = renderManager->GetNavMeshRender();
	if (navMeshRender)
	{
		navMeshRender->SetVisible(mq::GetPrivateProfileBool("ViewSettings", "DrawNavMesh", true, settingsFile));
		navMeshRender->SetFlags(static_cast<uint32_t>(mq::GetPrivateProfileInt("ViewSettings", "NavMeshFlags",
			static_cast<int>(ZoneNavMeshRender::DEFAULT_DRAW_FLAGS), settingsFile)));
	}
}

//============================================================================
// ViewPanel
//============================================================================

ViewPanel::ViewPanel(Editor* editor)
	: PanelWindow("View", "ViewPanel")
	, m_editor(editor)
{
}

ViewPanel::~ViewPanel()
{
}

void ViewPanel::OnImGuiRender(bool* p_open)
{
	if (ImGui::Begin(panelName.c_str(), p_open) && m_project)
	{
		auto renderManager = m_project->GetRenderManager();

		ImGui::SeparatorText("Zone Geometry");

		// Geometry render mode - collision mesh vs static meshes
		bool drawTextured = renderManager->GetGeometryRenderMode() != GeometryRenderMode::Collision;
		if (ImGui::Checkbox("Draw Textured", &drawTextured))
		{
			renderManager->SetGeometryRenderMode(drawTextured ? GeometryRenderMode::Models : GeometryRenderMode::Collision);
			SaveViewSettings(renderManager.get());
		}

		ImGui::Indent();
		ImGui::BeginDisabled(!drawTextured);

		bool useVertexColors = renderManager->GetUseVertexColors();
		if (ImGui::Checkbox("Diffuse Vertex Lighting", &useVertexColors))
		{
			renderManager->SetUseVertexColors(useVertexColors);
			SaveViewSettings(renderManager.get());
		}

		bool useVertexTints = renderManager->GetUseVertexTints();
		if (ImGui::Checkbox("Vertex Tints", &useVertexTints))
		{
			renderManager->SetUseVertexTints(useVertexTints);
			SaveViewSettings(renderManager.get());
		}

		bool drawInvisibleWalls = renderManager->GetDrawInvisibleWalls();
		if (ImGui::Checkbox("Invisible Walls", &drawInvisibleWalls))
		{
			renderManager->SetDrawInvisibleWalls(drawInvisibleWalls);
			SaveViewSettings(renderManager.get());
		}

		if (drawInvisibleWalls)
		{
			ImGui::Indent();

			float invisibleWallAlpha = renderManager->GetInvisibleWallAlpha();
			if (ImGui::SliderFloat("Opacity", &invisibleWallAlpha, 0.0f, 1.0f, "%.2f"))
				renderManager->SetInvisibleWallAlpha(invisibleWallAlpha);
			if (ImGui::IsItemDeactivatedAfterEdit())
				SaveViewSettings(renderManager.get());

			bool invisibleWallsUnlit = renderManager->GetInvisibleWallsUnlit();
			if (ImGui::Checkbox("Disable Shading", &invisibleWallsUnlit))
			{
				renderManager->SetInvisibleWallsUnlit(invisibleWallsUnlit);
				SaveViewSettings(renderManager.get());
			}

			ImGui::Unindent();
		}

		bool usePointLightShading = renderManager->UsePointLightShading();
		if (ImGui::Checkbox("Point Light Shading", &usePointLightShading))
		{
			renderManager->SetUsePointLightShading(usePointLightShading);
			SaveViewSettings(renderManager.get());
		}

		ImGui::EndDisabled();
		ImGui::Unindent();

		bool drawAreaVolumes = renderManager->GetDrawAreaVolumes();
		if (ImGui::Checkbox("Area Volumes", &drawAreaVolumes))
		{
			renderManager->SetDrawAreaVolumes(drawAreaVolumes);
			SaveViewSettings(renderManager.get());
		}

		bool drawGrid = renderManager->GetDrawGrid();
		if (ImGui::Checkbox("Draw Grid", &drawGrid))
		{
			renderManager->SetDrawGrid(drawGrid);
			SaveViewSettings(renderManager.get());
		}

		bool drawPointLights = renderManager->GetDrawPointLights();
		if (ImGui::Checkbox("Draw Point Lights", &drawPointLights))
		{
			renderManager->SetDrawPointLights(drawPointLights);
			SaveViewSettings(renderManager.get());
		}

		ImGui::SeparatorText("Navigation Mesh Render");
		auto navMeshRender = renderManager->GetNavMeshRender();

		uint32_t originalFlags = navMeshRender->GetFlags();
		uint32_t flags = originalFlags;
		bool isVisible = navMeshRender->IsVisible();

		if (ImGui::Checkbox("Draw Navigation Mesh", &isVisible))
		{
			navMeshRender->SetVisible(isVisible);
			SaveViewSettings(renderManager.get());
		}

		{
			ImGui::BeginDisabled(!isVisible);
			ImGui::Indent();

			ImGui::CheckboxFlags("Draw Tiles", &flags, ZoneNavMeshRender::DRAW_TILES);

			{
				ImGui::Indent();

				ImGui::CheckboxFlags("Draw Tile Boundaries", &flags, ZoneNavMeshRender::DRAW_TILE_BOUNDARIES);
				ImGui::CheckboxFlags("Draw Polygon Boundaries", &flags, ZoneNavMeshRender::DRAW_POLY_BOUNDARIES);
				ImGui::CheckboxFlags("Draw Polygon Vertices", &flags, ZoneNavMeshRender::DRAW_POLY_VERTICES);

				ImGui::Unindent();
			}

			ImGui::SeparatorText("Navigation Mesh Render - Details");

			ImGui::CheckboxFlags("Draw Closed List (NYI)", &flags, ZoneNavMeshRender::DRAW_CLOSED_LIST);
			ImGui::CheckboxFlags("Draw BV Tree", &flags, ZoneNavMeshRender::DRAW_BV_TREE);
			ImGui::CheckboxFlags("Draw Nodes (NYI)", &flags, ZoneNavMeshRender::DRAW_NODES);
			ImGui::CheckboxFlags("Draw Portals", &flags, ZoneNavMeshRender::DRAW_PORTALS);

			ImGui::Unindent();
			ImGui::EndDisabled();
		}

		ImGui::SeparatorText("Navigation Mesh Render - Components");

		ImGui::CheckboxFlags("Draw Volumes", &flags, ZoneNavMeshRender::DRAW_VOLUMES);
		ImGui::CheckboxFlags("Draw Offmesh Connections", &flags, ZoneNavMeshRender::DRAW_OFFMESH_CONNS);

		// Persist if any nav mesh flags changed this frame
		if (flags != originalFlags)
		{
			navMeshRender->SetFlags(flags);
			SaveViewSettings(renderManager.get());
		}

		ImGui::SeparatorText("Renderer Debugging");

		float pointSize = renderManager->GetNavMeshRender()->GetPointSize();
		if (ImGui::DragFloat("PointSize", &pointSize, 0.01f, 0, 10, "%.2f"))
		{
			renderManager->SetPointSize(pointSize);
			renderManager->GetNavMeshRender()->SetPointSize(pointSize);
		}
	}

	ImGui::End();
}

void ViewPanel::OnProjectChanged(const std::shared_ptr<ZoneProject>& zoneProject)
{
	m_project = zoneProject;

	if (m_project)
	{
		LoadAndApplyViewSettings(m_project->GetRenderManager().get());
	}
}
