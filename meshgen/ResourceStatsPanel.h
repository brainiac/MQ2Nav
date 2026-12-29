#pragma once

#include "meshgen/PanelManager.h"

class ResourceStatsPanel : public PanelWindow
{
public:
	ResourceStatsPanel();
	void OnImGuiRender(bool* p_open) override;
};
