//
// AreaVolumeRenderSystem.h
//

#pragma once

#include "bgfx/bgfx.h"
#include "entt/entity/registry.hpp"

#include <unordered_map>
#include <vector>

class SelectionManager;
class ZoneRenderManager;

class AreaVolumeRenderSystem
{
public:
	AreaVolumeRenderSystem(ZoneRenderManager* renderManager);
	~AreaVolumeRenderSystem();

	void SetRegistry(entt::registry* registry);
	void SetDirty() { m_dirty = true; }

	void SetSelectionManager(SelectionManager* selMgr) { m_selectionMgr = selMgr; }

	void Update(float timeStep);
	void Render();

	bool GetVisible() const { return m_visible; }
	void SetVisible(bool visible) { m_visible = visible; }

	float GetLineWidth() const { return m_lineWidth; }
	void SetLineWidth(float width) { m_lineWidth = width; }

	bool GetDebugColorByPlane() const { return m_debugColorByPlane; }
	void SetDebugColorByPlane(bool enabled) { m_debugColorByPlane = enabled; m_dirty = true; }

private:
	void RebuildBuffers();
	void RenderSelectedVolumes();
	void DestroyBuffers();

	void OnAreaVolumeConstruct(entt::registry& registry, entt::entity entity);
	void OnAreaVolumeDestroy(entt::registry& registry, entt::entity entity);
	void OnHiddenConstruct(entt::registry& registry, entt::entity entity);
	void OnHiddenDestroy(entt::registry& registry, entt::entity entity);
	void OnSelectionConstruct(entt::registry& registry, entt::entity entity);
	void OnSelectionDestroy(entt::registry& registry, entt::entity);

private:
	entt::registry* m_registry = nullptr;
	ZoneRenderManager* m_renderManager = nullptr;
	SelectionManager* m_selectionMgr = nullptr;
	bool m_visible = true;

	// area volumes
	bgfx::VertexBufferHandle m_volumeVB = BGFX_INVALID_HANDLE;
	bgfx::IndexBufferHandle m_volumeIB = BGFX_INVALID_HANDLE;
	bgfx::VertexBufferHandle m_outlineVB = BGFX_INVALID_HANDLE;
	bgfx::ProgramHandle m_simpleColorProgram = BGFX_INVALID_HANDLE;
	bgfx::ProgramHandle m_linesProgram = BGFX_INVALID_HANDLE;

	float m_lineWidth = 2.0f;
	bool m_debugColorByPlane = false;
	bool m_dirty = true;
	uint32_t m_numIndices = 0;
	uint32_t m_numEdges = 0;

	entt::connection m_areaVolumeConstructConnection;
	entt::connection m_areaVolumeDestroyConnection;
	entt::connection m_hiddenConstructConnection;
	entt::connection m_hiddenDestroyConnection;
	entt::connection m_selectedConstructConnection;
	entt::connection m_selectedDestroyConnection;
};
