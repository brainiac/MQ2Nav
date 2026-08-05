//
// AreaVolumeRenderSystem.cpp
//

#include "pch.h"
#include "AreaVolumeRenderSystem.h"

#include "meshgen/CommonShaders.h"
#include "meshgen/Components.h"
#include "meshgen/EQComponents.h"
#include "meshgen/GeometryUtils.h"
#include "meshgen/ResourceManager.h"
#include "meshgen/ZoneRenderManager.h"

#include "spdlog/spdlog.h"
#include "glm/gtc/type_ptr.hpp"
#include "imgui/imgui.h"

#include <map>

//============================================================================

AreaVolumeRenderSystem::AreaVolumeRenderSystem(ZoneRenderManager* renderManager)
{
	m_renderManager = renderManager;

	// Load shader programs
	m_simpleColorProgram = g_resourceMgr->GetProgramHandle(ShaderProgram::Simple_Color);
	m_linesProgram = g_resourceMgr->GetProgramHandle(ShaderProgram::Primitives_Lines);
}

AreaVolumeRenderSystem::~AreaVolumeRenderSystem()
{
	if (m_registry)
	{
		m_areaVolumeConstructConnection.release();
		m_areaVolumeDestroyConnection.release();
		m_hiddenConstructConnection.release();
		m_hiddenDestroyConnection.release();
	}

	DestroyBuffers();

	m_registry = nullptr;
	m_renderManager = nullptr;
}

void AreaVolumeRenderSystem::SetRegistry(entt::registry* registry)
{
	// Disconnect from old registry if any
	if (m_registry)
	{
		m_areaVolumeConstructConnection.release();
		m_areaVolumeDestroyConnection.release();
		m_hiddenConstructConnection.release();
		m_hiddenDestroyConnection.release();
	}

	m_registry = registry;

	// Register component callbacks on new registry
	if (m_registry)
	{
		m_areaVolumeConstructConnection = m_registry->on_construct<AreaVolumeComponent>()
			.connect<&AreaVolumeRenderSystem::OnAreaVolumeConstruct>(this);
		m_areaVolumeDestroyConnection = m_registry->on_destroy<AreaVolumeComponent>()
			.connect<&AreaVolumeRenderSystem::OnAreaVolumeDestroy>(this);
		m_hiddenConstructConnection = m_registry->on_construct<HiddenComponent>()
			.connect<&AreaVolumeRenderSystem::OnHiddenConstruct>(this);
		m_hiddenDestroyConnection = m_registry->on_destroy<HiddenComponent>()
			.connect<&AreaVolumeRenderSystem::OnHiddenDestroy>(this);
	}

	m_dirty = true;
}

void AreaVolumeRenderSystem::OnAreaVolumeConstruct(entt::registry& registry, entt::entity entity)
{
	m_dirty = true;
}

void AreaVolumeRenderSystem::OnAreaVolumeDestroy(entt::registry& registry, entt::entity entity)
{
	m_dirty = true;
}

void AreaVolumeRenderSystem::OnHiddenConstruct(entt::registry& registry, entt::entity entity)
{
	// Only care about entities with AreaVolumeComponent
	if (registry.any_of<AreaVolumeComponent>(entity))
	{
		m_dirty = true;
	}
}

void AreaVolumeRenderSystem::OnHiddenDestroy(entt::registry& registry, entt::entity entity)
{
	// Only care about entities with AreaVolumeComponent
	if (registry.any_of<AreaVolumeComponent>(entity))
	{
		m_dirty = true;
	}
}

void AreaVolumeRenderSystem::DestroyBuffers()
{
	if (bgfx::isValid(m_volumeVB))
	{
		bgfx::destroy(m_volumeVB);
		m_volumeVB = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_volumeIB))
	{
		bgfx::destroy(m_volumeIB);
		m_volumeIB = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_outlineVB))
	{
		bgfx::destroy(m_outlineVB);
		m_outlineVB = BGFX_INVALID_HANDLE;
	}
}

void AreaVolumeRenderSystem::RebuildBuffers()
{
	m_numIndices = 0;
	m_numEdges = 0;
	DestroyBuffers();

	if (!m_registry)
		return;

	auto view = m_registry->view<AreaVolumeComponent, AreaVolumeRenderComponent, TransformComponent>();

	// Build unified vertex and index arrays, recording batch ranges
	std::vector<SimpleColoredVertex> allVertices;
	std::vector<uint16_t> allIndices;
	std::vector<ThickLineVertex> allLineInstances;

	for (auto entity : view)
	{
		// Combine volumes in this color group
		std::vector<glm::vec3> vertices;
		std::vector<std::vector<uint16_t>> faces;
		std::vector<uint32_t> debugFaceColors;  // Per-face colors for debug mode

		const auto& volumeComp = view.get<AreaVolumeComponent>(entity);
		const auto& transformComp = view.get<TransformComponent>(entity);
		const auto& renderComp = view.get<AreaVolumeRenderComponent>(entity);
		uint32_t color = renderComp.color;

		if (volumeComp.vertices.empty() || volumeComp.faces.empty())
			continue;

		glm::mat4 worldMat = transformComp.GetMatrix();
		uint16_t baseIndex = static_cast<uint16_t>(vertices.size());

		// Transform vertices to world space and append
		vertices.reserve(vertices.size() + volumeComp.vertices.size());
		for (const auto& vert : volumeComp.vertices)
		{
			vertices.emplace_back(worldMat * glm::vec4(vert, 1.0f));
		}

		for (const auto& face : volumeComp.faces)
		{
			std::vector<uint16_t> adjustedFace;
			adjustedFace.reserve(face.size());
			for (uint16_t idx : face)
			{
				adjustedFace.push_back(baseIndex + idx);
			}
			faces.emplace_back(std::move(adjustedFace));
		}

		if (faces.empty())
		{
			continue;
		}

		// Store debug colors for use when building vertices
		if (m_debugColorByPlane)
		{
			debugFaceColors = DebugColorFacesByPlane(vertices, faces);
		}
	
		// outline color - same RGB as fill, but full alpha
		uint32_t outlineColor = color | 0xFF000000;
		ImColor outlineImColor = ImColor(outlineColor);
		glm::vec4 outlineCol(outlineImColor.Value.x, outlineImColor.Value.y, outlineImColor.Value.z, outlineImColor.Value.w);

		// In debug mode, we emit vertices per-face so each face can have its own color
		if (m_debugColorByPlane && !debugFaceColors.empty())
		{
			// emit separate vertices for each face with per-face color
			for (size_t faceIdx = 0; faceIdx < faces.size(); ++faceIdx)
			{
				const auto& face = faces[faceIdx];
				uint32_t faceColor = (faceIdx < debugFaceColors.size()) ? debugFaceColors[faceIdx] : color;

				// Add vertices for this face
				uint16_t faceBaseVertex = static_cast<uint16_t>(allVertices.size());
				for (uint16_t idx : face)
				{
					allVertices.emplace_back(vertices[idx], faceColor);
				}

				// Fan triangulate this face
				for (uint16_t i = 1; i + 1 < static_cast<uint16_t>(face.size()); ++i)
				{
					// Front
					allIndices.push_back(faceBaseVertex + 0);
					allIndices.push_back(faceBaseVertex + i);
					allIndices.push_back(faceBaseVertex + i + 1);
				}
			}
		}
		else
		{
			uint16_t vertexOffset = static_cast<uint16_t>(allVertices.size());

			allVertices.reserve(vertices.size() + allVertices.size());
			allIndices.reserve(faces.size() + allIndices.size());
			allLineInstances.reserve(faces.size() + allLineInstances.size());

			for (const auto& vert : vertices)
			{
				allVertices.emplace_back(vert, color);
			}

			for (const auto& face : faces)
			{
				for (size_t i = 0; i + 2 < face.size(); ++i)
				{
					// Front
					allIndices.push_back(vertexOffset + face[0]);
					allIndices.push_back(vertexOffset + face[i + 1]);
					allIndices.push_back(vertexOffset + face[i + 2]);
					// Back
					//allIndices.push_back(vertexOffset + face[0]);
					//allIndices.push_back(vertexOffset + face[i + 2]);
					//allIndices.push_back(vertexOffset + face[i + 1]);
				}

				for (size_t i = 0; i < face.size(); ++i)
				{
					uint16_t v0 = face[i];
					uint16_t v1 = face[(i + 1) % face.size()];
					if (v0 > v1)
						std::swap(v0, v1);

					const glm::vec3& vert0 = vertices[v0];
					const glm::vec3& vert1 = vertices[v1];

					allLineInstances.emplace_back(vert0, m_lineWidth, outlineCol, vert1, m_lineWidth, outlineCol);
				}
			}
		}
	}

	m_numIndices = static_cast<uint32_t>(allIndices.size());
	m_numEdges = static_cast<uint32_t>(allLineInstances.size());

	// Create unified GPU buffers
	if (!allVertices.empty() && !allIndices.empty())
	{
		m_volumeVB = bgfx::createVertexBuffer(
			bgfx::copy(allVertices.data(), static_cast<uint32_t>(allVertices.size() * sizeof(SimpleColoredVertex))),
			SimpleColoredVertex::layout);

		m_volumeIB = bgfx::createIndexBuffer(
			bgfx::copy(allIndices.data(), static_cast<uint32_t>(allIndices.size() * sizeof(uint16_t))));
	}

	if (!allLineInstances.empty())
	{
		m_outlineVB = bgfx::createVertexBuffer(
			bgfx::copy(allLineInstances.data(), static_cast<uint32_t>(allLineInstances.size() * sizeof(ThickLineVertex))),
			ThickLineVertex::layout);
	}

	m_dirty = false;
}

void AreaVolumeRenderSystem::Update()
{
	if (m_dirty)
	{
		RebuildBuffers();
	}
}

void AreaVolumeRenderSystem::Render()
{
	if (!m_registry || !m_visible)
		return;

	if (!bgfx::isValid(m_volumeVB) || !bgfx::isValid(m_volumeIB))
		return;

	// Render filled volumes 

	if (m_numIndices == 0 && m_numEdges == 0)
		return;

	bgfx::Encoder* encoder = bgfx::begin();

	if (m_numIndices != 0)
	{
		encoder->setVertexBuffer(0, m_volumeVB);
		encoder->setIndexBuffer(m_volumeIB, 0, m_numIndices);
		encoder->setState(
			BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_BLEND_ALPHA |
			BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_WRITE_Z |
			BGFX_STATE_CULL_CW);

		encoder->submit(View_Transparent, m_simpleColorProgram);
	}

	// Render outlines
	if (bgfx::isValid(m_outlineVB) && m_numEdges != 0)
	{
		ThickLineVertex::Encode(encoder, m_outlineVB, 0, m_numEdges,
			BGFX_STATE_MSAA | BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_BLEND_ALPHA |
			BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_WRITE_Z);
	}

	bgfx::end(encoder);
}
