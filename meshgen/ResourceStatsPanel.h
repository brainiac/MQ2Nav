#pragma once

#include "meshgen/PanelManager.h"

class ResourceStatsPanel : public PanelWindow
{
public:
	ResourceStatsPanel();
	void OnImGuiRender(bool* p_open) override;
	void OnProjectChanged(const std::shared_ptr<ZoneProject>& project) override { m_project = project; }

private:
	std::weak_ptr<ZoneProject> m_project;
};
