#include "pch.h"
#include "AtlasBrowserPanel.h"

#include "meshgen/MGTerrainTile.h"
#include "meshgen/ZoneProject.h"
#include "meshgen/ZoneResourceManager.h"
#include "eqglib/eqg_material.h"
#include "eqglib/eqg_terrain_loader.h"
#include "imgui/imgui_impl_bgfx.h"

#include <algorithm>

AtlasBrowserPanel::AtlasBrowserPanel()
	: PanelWindow("Atlas Browser", "AtlasBrowserPanel")
{
	isOpen = false;
}

void AtlasBrowserPanel::OnProjectChanged(const std::shared_ptr<ZoneProject>& project)
{
	m_project = project;
	m_page = 1;
	m_zoom = 0;
}

struct AtlasPage
{
	bgfx::TextureHandle texture;
	uint32_t columns, rows, cellSize, used;
};

// Same row-major order as TerrainBuffers::Build, excluding tiles with no faces.
static void DescribeTerrainCell(const ZoneResourceManager& resources, uint32_t index)
{
	for (const auto& tile : resources.GetTerrainTiles())
	{
		if (!tile->GetIndexCount())
			continue;

		const auto& layers = tile->GetLayers();
		if (index >= layers.size())
		{
			index -= static_cast<uint32_t>(layers.size());
			continue;
		}

		const auto* source = tile->GetTile();
		ImGui::Text("Tile (%d, %d), layer %u", source->m_tileLoc.x, source->m_tileLoc.y, index + 1);
		ImGui::TextUnformatted(source->m_ecosystems[index].ecosystem->name.c_str());

		const auto& layer = layers[index];
		for (uint32_t i = 0; i < layer.numDetailMaps; ++i)
			ImGui::Text("%c: %s", "RGB"[i], layer.detailMaps[i]->GetFileName().c_str());

		return;
	}
}

template <typename Callback>
static void DrawAtlasPage(const AtlasPage& page, int zoom, bool grid, bool alpha, Callback&& describeCell)
{
	const uint32_t width = page.columns * page.cellSize;
	const uint32_t height = page.rows * page.cellSize;
	ImGui::Text("%u x %u px, %u px cells, %u / %u used", width, height, page.cellSize,
		page.used, page.columns * page.rows);

	if (ImGui::BeginChild("Atlas", ImVec2(0, 0), 0, ImGuiWindowFlags_HorizontalScrollbar))
	{
		const ImVec2 available = ImGui::GetContentRegionAvail();
		const float scale = zoom == 0 ? std::max(0.0f, std::min(available.x / width, available.y / height))
			: static_cast<float>(1 << (zoom - 1));
		const ImVec2 size(width * scale, height * scale);

		const uint8_t flags = alpha ? 0x01 : 0;
		ImGui::Image(page.texture, flags | (scale > 1 ? BGFX_IMGUI_FLAGS_POINT_SAMPLE : 0), 0, size);

		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const float cell = page.cellSize * scale;

		ImDrawList* draw = ImGui::GetWindowDrawList();
		if (grid && cell >= 3.0f)
		{
			constexpr uint32_t line = IM_COL32(255, 255, 255, 90);

			for (uint32_t x = 1; x < page.columns; ++x)
				draw->AddLine({ origin.x + x * cell, origin.y }, { origin.x + x * cell, origin.y + size.y }, line);

			for (uint32_t y = 1; y < page.rows; ++y)
				draw->AddLine({ origin.x, origin.y + y * cell }, { origin.x + size.x, origin.y + y * cell }, line);
		}

		if (cell > 0 && ImGui::IsItemHovered())
		{
			const ImVec2 mouse = ImGui::GetMousePos();
			const uint32_t x = std::min(page.columns - 1, static_cast<uint32_t>((mouse.x - origin.x) / cell));
			const uint32_t y = std::min(page.rows - 1, static_cast<uint32_t>((mouse.y - origin.y) / cell));
			const uint32_t index = y * page.columns + x;
			const ImVec2 pos(origin.x + x * cell, origin.y + y * cell);
			draw->AddRect(pos, { pos.x + cell, pos.y + cell }, IM_COL32(255, 220, 0, 255));

			if (ImGui::BeginTooltip())
			{
				ImGui::Text("Cell (%u, %u)", x, y);

				if (index < page.used)
				{
					const ImVec2 uv0(static_cast<float>(x) / page.columns, static_cast<float>(y) / page.rows);
					const ImVec2 uv1(static_cast<float>(x + 1) / page.columns, static_cast<float>(y + 1) / page.rows);
					ImGui::Image(page.texture, flags | BGFX_IMGUI_FLAGS_POINT_SAMPLE, 0, { 192, 192 }, uv0, uv1);

					describeCell(index);
				}
				else
				{
					ImGui::TextDisabled("Unused");
				}

				ImGui::EndTooltip();
			}
		}
	}

	ImGui::EndChild();
}

void AtlasBrowserPanel::OnImGuiRender(bool* p_open)
{
	ImGui::SetNextWindowSize(ImVec2(680, 540), ImGuiCond_FirstUseEver);

	if (ImGui::Begin(panelName.c_str(), p_open))
	{
		ZoneResourceManager* resources = m_project && m_project->IsZoneLoaded() ? m_project->GetResourceManager() : nullptr;
		const TerrainBuffers* terrain = resources ? resources->GetTerrainBuffers() : nullptr;

		if (!terrain || terrain->pages.empty())
		{
			ImGui::TextWrapped("No atlases to display. Render an EQG terrain zone in Models mode first.");
		}
		else
		{
			ImGui::SetNextItemWidth(-1);
			ImGui::Combo("##Source", &m_atlas, "Terrain color\0Terrain detail mask\0");

			const int count = static_cast<int>(terrain->pages.size());
			m_page = std::clamp(m_page, 1, count);

			if (count > 1)
			{
				ImGui::SetNextItemWidth(-1);
				ImGui::SliderInt("##Page", &m_page, 1, count, "Page %d", ImGuiSliderFlags_AlwaysClamp);
			}

			ImGui::SetNextItemWidth(85);
			static constexpr const char* const zoomLevels[] = { "Fit", "1:1", "2x", "4x" };
			ImGui::Combo("##Zoom", &m_zoom, zoomLevels, IM_ARRAYSIZE(zoomLevels));
			ImGui::SameLine();
			ImGui::Checkbox("Grid", &m_grid);
			ImGui::SameLine();
			ImGui::Checkbox("Alpha", &m_alpha);
			ImGui::SetItemTooltip("Blend the atlas over the window background using its alpha channel.");

			const auto& page = terrain->pages[m_page - 1];
			const uint32_t capacity = terrain->columns * terrain->rows;
			const uint32_t first = (m_page - 1) * capacity;
			const AtlasPage atlas{ m_atlas == 0 ? page.color : page.mask, terrain->columns, terrain->rows,
				terrain->textureSize, std::min(capacity, terrain->layerCount - first) };

			DrawAtlasPage(atlas, m_zoom, m_grid, m_alpha,
				[&](uint32_t index) { DescribeTerrainCell(*resources, first + index); });
		}
	}

	ImGui::End();
}
