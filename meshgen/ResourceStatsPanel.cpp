#include "pch.h"
#include "ResourceStatsPanel.h"

#include "meshgen/MGBitmap.h"
#include "meshgen/MGTerrainTile.h"
#include "meshgen/ZoneProject.h"
#include "meshgen/ZoneRenderManager.h"
#include "meshgen/ZoneResourceManager.h"

ResourceStatsPanel::ResourceStatsPanel()
	: PanelWindow("Resource Stats", "ResourceStatsPanel")
{
	isOpen = false;
}

void ResourceStatsPanel::OnImGuiRender(bool* p_open)
{
	ImGui::SetNextWindowSize(ImVec2(340, 420), ImGuiCond_FirstUseEver);

	if (ImGui::Begin(panelName.c_str(), p_open))
	{
		ImGui::SeparatorText("MeshGen bitmaps");
		ImGui::Text("Live instances: %u", MGBitmap::GetLiveCount());
		ImGui::Text("Owned texture handles: %u", MGBitmap::GetTextureCount());

		if (auto project = m_project.lock(); project && project->IsZoneLoaded())
		{
			if (const auto* terrain = project->GetResourceManager()->GetTerrainBuffers(); terrain && terrain->tileCount)
			{
				ImGui::SeparatorText("EQG terrain");
				ImGui::Text("Tiles submitted: %u / %u", project->GetRenderManager()->GetSubmittedTileCount(), terrain->tileCount);
				ImGui::Text("Ecosystem layers: %u", terrain->layerCount);
				ImGui::Text("1 vertex buffer: %.2f MiB", terrain->tileCount * terrain->verticesPerTile * sizeof(TerrainTileVertex) / 1048576.0);
				ImGui::Text("1 index buffer: %.2f KiB", terrain->indexCount * sizeof(uint16_t) / 1024.0);
				if (!terrain->pages.empty())
				{
					const auto slots = terrain->columns * terrain->rows * terrain->pages.size();
					const uint32_t size = terrain->textureSize;
					ImGui::Text("Layer resolution: %u x %u", size, size);
					ImGui::Text("%zu atlas pairs, %u x %u", terrain->pages.size(), terrain->columns * size, terrain->rows * size);
					ImGui::Text("%.2f MiB, %.1f%% occupied", slots * size * size * 8 / 1048576.0, terrain->layerCount * 100.0 / slots);
				}
			}
		}

		ImGui::SeparatorText("bgfx totals");

		const auto& stats = *bgfx::getStats();
		const auto& limits = bgfx::getCaps()->limits;

		if (ImGui::BeginTable("Resources", 3, ImGuiTableFlags_RowBg))
		{
			ImGui::TableSetupColumn("Resource", ImGuiTableColumnFlags_WidthStretch);
			ImGui::TableSetupColumn("Used", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableSetupColumn("Limit", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableHeadersRow();

			auto row = [](const char* name, uint32_t used, uint32_t limit)
			{
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(name);
				ImGui::TableNextColumn();
				ImGui::Text("%u", used);
				ImGui::TableNextColumn();
				ImGui::Text("%u", limit);
			};

			row("Textures", stats.numTextures, limits.maxTextures);
			row("Vertex buffers", stats.numVertexBuffers, limits.maxVertexBuffers);
			row("Index buffers", stats.numIndexBuffers, limits.maxIndexBuffers);
			row("Dynamic vertex buffers", stats.numDynamicVertexBuffers, limits.maxDynamicVertexBuffers);
			row("Dynamic index buffers", stats.numDynamicIndexBuffers, limits.maxDynamicIndexBuffers);
			row("Frame buffers", stats.numFrameBuffers, limits.maxFrameBuffers);
			row("Shaders", stats.numShaders, limits.maxShaders);
			row("Programs", stats.numPrograms, limits.maxPrograms);
			row("Uniforms", stats.numUniforms, limits.maxUniforms);

			ImGui::EndTable();
		}

		if (stats.textureMemoryUsed >= 0)
			ImGui::Text("Texture memory: %.2f MiB", stats.textureMemoryUsed / 1048576.0);
		if (stats.rtMemoryUsed >= 0)
			ImGui::Text("Render target memory: %.2f MiB", stats.rtMemoryUsed / 1048576.0);

		ImGui::TextWrapped("bgfx includes terrain and UI textures. Counts may lag a few frames after a zone change.");
	}

	ImGui::End();
}
