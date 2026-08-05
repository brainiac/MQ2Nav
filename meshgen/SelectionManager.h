#pragma once

#include "entt/entity/registry.hpp"

#include <vector>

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

	const std::vector<entt::entity>& GetSelection() const { return m_selection; }

	void SetRegistry(entt::registry* registry) { m_registry = registry; }
	void RenderSelection(ZoneRenderManager* renderMgr);

private:
	std::vector<entt::entity> m_selection;
	entt::registry* m_registry = nullptr;
};
