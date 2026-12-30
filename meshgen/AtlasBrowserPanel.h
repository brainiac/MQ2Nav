#pragma once

#include "meshgen/PanelManager.h"

class AtlasBrowserPanel : public PanelWindow
{
public:
	AtlasBrowserPanel();

	virtual void OnProjectChanged(const std::shared_ptr<ZoneProject>& project) override;
	virtual void OnImGuiRender(bool* p_open) override;

private:
	std::shared_ptr<ZoneProject> m_project;

	int m_atlas = 0;
	int m_page = 1;
	int m_zoom = 0;
	bool m_grid = false;
	bool m_alpha = false;
};
