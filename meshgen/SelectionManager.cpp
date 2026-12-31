
#include "pch.h"
#include "SelectionManager.h"

#include "ZoneProject.h"
#include "meshgen/Components.h"
#include "meshgen/EQComponents.h"
#include "meshgen/RenderDebugDraw.h"
#include "meshgen/ZoneRenderManager.h"

#include <algorithm>
#include <ranges>

SelectionManager::SelectionManager()
{
}

SelectionManager::~SelectionManager()
{
}

void SelectionManager::OnProjectChanged(const std::shared_ptr<ZoneProject>& zoneProject)
{
	Clear();


	if (zoneProject)
	{
		m_renderMgr = zoneProject->GetRenderManager().get();
	}
	else
	{
		m_renderMgr = nullptr;
	}
}

void SelectionManager::Select(entt::entity entity)
{
	if (!IsSelected(entity))
	{
		m_selection.push_back(entity);

		m_registry->emplace<SelectionComponent>(entity);
	}
}

void SelectionManager::Deselect(entt::entity entity)
{
	auto it = std::ranges::find(m_selection, entity);
	if (it != end(m_selection))
	{
		m_selection.erase(it);

		m_registry->remove<SelectionComponent>(entity);
	}
}

void SelectionManager::Clear()
{
	for (auto entity : m_selection)
	{
		m_registry->remove<SelectionComponent>(entity);
	}

	m_selection.clear();
}

bool SelectionManager::IsSelected(entt::entity entity) const
{
	return std::ranges::find(m_selection, entity) != end(m_selection);
}

// Ping-pong between white and yellow over 1.5 seconds
ImColor GetSelectionColor(float timeSeconds)
{
	constexpr float period = 1.5f;
	float t = std::fmod(timeSeconds, period) / period;  // [0, 1)
	t = 1.0f - std::abs(2.0f * t - 1.0f);              // triangle wave [0, 1]

	// Lerp: white (255,255,255) <-> yellow (255,200,0)
	uint8_t g = static_cast<uint8_t>(255 - static_cast<int>(55 * t));   // 255 -> 200
	uint8_t b = static_cast<uint8_t>(255 - static_cast<int>(255 * t));  // 255 -> 0
	return ImColor(255, g, b, 255);
}

void SelectionManager::RenderSelection(float timeStep)
{
	if (!m_registry || m_selection.empty())
		return;

	RenderDebugDraw* debugDraw = m_renderMgr->GetDebugDraw();

	m_time += timeStep;
	ImColor selectionColor = GetSelectionColor(m_time);

	for (entt::entity entity : m_selection)
	{
		if (!m_registry->valid(entity))
			continue;

		if (m_registry->any_of<HiddenComponent>(entity))
			continue;
		if (m_registry->any_of<DynamicObjectComponent>(entity) && !m_registry->any_of<ActorComponent>(entity))
			continue;

		auto* xform = m_registry->try_get<TransformComponent>(entity);
		if (!xform)
			continue;

		float boxSize = 5.0f;
		aabb boundingBox{ aabb::init_invalid };

		// Size the selection box to the entity's bounds
		if (auto* collision = m_registry->try_get<CollisionComponent>(entity))
		{
			// Actors with collision - use bounding box
			boundingBox = collision->boundingBox;
		}
		else if (auto* actor = m_registry->try_get<ActorComponent>(entity))
		{
			// Actors without collision - use scale-based estimate
			float scale = std::max({ xform->scale.x, xform->scale.y, xform->scale.z });
			boxSize = 10.0f * scale;
			boxSize = std::max(boxSize, 3.0f);
		}
		else if (m_registry->try_get<AreaVolumeComponent>(entity))
		{
			continue; // area volumes will render selection state from the area volume renderer
		}
		else if (m_registry->any_of<PointLightComponent>(entity))
		{
			// Point lights - use the light radius for a small indicator
			auto* light = m_registry->try_get<PointLightComponent>(entity);
			boxSize = std::min(light->radius * 0.1f, 20.0f);
			boxSize = std::max(boxSize, 3.0f);
		}

		if (ObjectDiagnostics* diagnostics = m_registry->try_get<ObjectDiagnostics>(entity))
			diagnostics->outlined = true;

		// If we have a valid bounding box, use it to size the selection box

		if (boundingBox.valid())
		{
			debugDraw->DrawLineBox(xform->GetMatrix(), boundingBox, ImColor(0, 0, 0, 0), selectionColor);
		}
		else
		{
			glm::mat4 transform = glm::translate(glm::mat4(1.0f), xform->position)
				* glm::scale(glm::mat4(1.0f), glm::vec3(boxSize));

			debugDraw->DrawLineBox(transform, ImColor(0, 0, 0, 0), selectionColor);
		}
	}
}
