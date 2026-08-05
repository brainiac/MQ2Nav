
#include "pch.h"
#include "SelectionManager.h"

#include "meshgen/Components.h"
#include "meshgen/EQComponents.h"
#include "meshgen/RenderDebugDraw.h"
#include "meshgen/ZoneRenderManager.h"

#include <ranges>

SelectionManager::SelectionManager()
{
}

SelectionManager::~SelectionManager()
{
}

void SelectionManager::Select(entt::entity entity)
{
	if (!IsSelected(entity))
	{
		m_selection.push_back(entity);
	}
}

void SelectionManager::Deselect(entt::entity entity)
{
	auto it = std::ranges::find(m_selection, entity);
	if (it != end(m_selection))
	{
		m_selection.erase(it);
	}
}

void SelectionManager::Clear()
{
	m_selection.clear();
}

bool SelectionManager::IsSelected(entt::entity entity) const
{
	return std::ranges::find(m_selection, entity) != end(m_selection);
}

void SelectionManager::RenderSelection(ZoneRenderManager* renderMgr)
{
	if (!m_registry || !renderMgr || m_selection.empty())
		return;

	RenderDebugDraw* debugDraw = renderMgr->GetDebugDraw();

	for (entt::entity entity : m_selection)
	{
		if (!m_registry->valid(entity))
			continue;

		if (m_registry->any_of<HiddenComponent>(entity))
			continue;

		auto* xform = m_registry->try_get<TransformComponent>(entity);
		if (!xform)
			continue;

		float boxSize = 10.0f;

		glm::mat4 transform = glm::translate(glm::mat4(1.0f), xform->position)
			* glm::scale(glm::mat4(1.0f), glm::vec3(boxSize));

		debugDraw->DrawLineBox(transform, ImColor(0, 0, 0, 0), ImColor(255, 200, 0, 255));
	}
}
