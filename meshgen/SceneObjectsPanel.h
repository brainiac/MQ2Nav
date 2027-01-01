#pragma once

#include "meshgen/PanelManager.h"

#include "entt/entity/fwd.hpp"

#include <string>

class Editor;
class Scene;

class SceneObjectsPanel : public PanelWindow
{
public:
	explicit SceneObjectsPanel(Editor* app);
	virtual ~SceneObjectsPanel() override;

	virtual void Initialize() override;
	bool ResetState() override;
	virtual void OnImGuiRender(bool* p_open) override;
	virtual void OnProjectChanged(const std::shared_ptr<ZoneProject>& zoneProject) override;

private:
	void DrawToolbar();
	void DrawEntityRow(const entt::handle& handle, float distance);
	void DrawSelectedProperties();
	void DrawActorProperties(entt::entity entity);
	void DrawAreaProperties(entt::entity entity);

	void SaveFilterSettings();
	void LoadFilterSettings();

	bool PassesFilter(const entt::handle& handle) const;

private:
	Editor* m_editor;
	std::shared_ptr<Scene> m_scene;
	std::shared_ptr<ZoneProject> m_project;

	// Distance filter
	float m_distanceFilter = 100.0f;
	bool m_filterByDistance = false;

	// Text search filter
	char m_searchFilter[256] = {};

	// Type visibility filters (persisted)
	bool m_showActors = true;
	bool m_showDynamicObjects = true;
	bool m_showLights = true;
	bool m_showAreas = true;
	bool m_showOther = true;

	// Properties section
	float m_propertiesHeight = 200.0f;
};
