
#pragma once

#include "bgfx/bgfx.h"

class BgfxCallback;
class Camera;

class RenderManager
{
public:
	RenderManager();
	~RenderManager();

	bool Initialize(int width, int height, SDL_Window* window);
	void Shutdown();

	void InitStatic();

	void BeginFrame(float timeDelta, const Camera& camera);
	void EndFrame();

	void BeginImGui(float timeDelta, const Camera& camera);

	const glm::mat4& GetViewProjMtx() const { return m_viewModelProjMtx; }
	const glm::ivec4& GetViewport() const { return m_viewport; }
	const glm::vec3& GetCameraPosition() const { return m_cameraPosition; }

	void SetViewport(const glm::ivec2& origin, const glm::ivec2& size);
	void SetWindowSize(int width, int height);

	void Capture(const char* path, bool includeUI);
	int CaptureResult() const;

private:
	void Im3D_NewFrame(float timeDelta, const Camera& camera);
	void Im3D_DrawText();

	std::unique_ptr<BgfxCallback> m_callback;
	bool                    m_sceneOnlyCapture = false;
	int                     m_windowWidth = 0;
	int                     m_windowHeight = 0;
	uint32_t                m_bgfxDebug;
	uint32_t                m_bgfxResetFlags;
	const bgfx::Caps*       m_bgfxCaps = nullptr;
	glm::mat4               m_projMtx;
	glm::mat4               m_viewModelProjMtx;
	glm::vec3               m_cameraPosition{ 0.0f };
	glm::ivec4              m_viewport;
	glm::ivec2              m_windowSize;
};

extern RenderManager* g_render;
