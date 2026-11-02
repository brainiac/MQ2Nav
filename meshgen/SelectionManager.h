#pragma once

#include "entt/entity/registry.hpp"
#include "imgui/imgui.h"

#include <vector>

class ZoneProject;
class ZoneRenderManager;

class SelectionManager
{
public:
	SelectionManager();
	~SelectionManager();

	void Select(entt::entity entity);
	void Deselect(entt::entity entity);
	void Clear();
	bool IsSelected(entt::entity entity) const;

	void OnProjectChanged(const std::shared_ptr<ZoneProject>& zoneProject);

	const std::vector<entt::entity>& GetSelection() const { return m_selection; }

	void SetRegistry(entt::registry* registry) { m_registry = registry; }
	void RenderSelection(float timeStep);

private:
	ZoneRenderManager* m_renderMgr = nullptr;
	entt::registry* m_registry = nullptr;
	std::vector<entt::entity> m_selection;

	float m_time = 0.0f;
};

ImColor GetSelectionColor(float timeSeconds);
