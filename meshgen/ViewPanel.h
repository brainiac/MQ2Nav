
#pragma once

#include "meshgen/PanelManager.h"

class Editor;
class ZoneRenderManager;

// Standalone persistence for view settings - usable from toolbar and ViewPanel alike.
// Reads current state from the render manager and writes to config.
void SaveViewSettings(ZoneRenderManager* renderManager);

// Loads persisted settings and applies them to the render manager.
void LoadAndApplyViewSettings(ZoneRenderManager* renderManager);

class ViewPanel : public PanelWindow
{
public:
	ViewPanel(Editor* app);
	virtual ~ViewPanel() override;

	virtual void OnImGuiRender(bool* p_open) override;
	virtual void OnProjectChanged(const std::shared_ptr<ZoneProject>& zoneProject) override;

private:
	Editor* m_editor;
	std::shared_ptr<ZoneProject> m_project;
};
