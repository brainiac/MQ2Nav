
#include "meshgen/Application.h"

#include "imgui_impl_bgfx.h"
#include "imgui_impl_sdl2.h"

void ImGui_Impl_Init(SDL_Window* window, ImGuiContext* context)
{
	ImGui_ImplBgfx_Init();
	ImGui_ImplSDL2_InitForD3D(window);
}

void ImGui_Impl_Shutdown()
{
	ImGui_ImplSDL2_Shutdown();
	ImGui_ImplBgfx_Shutdown();

	ImGui::DestroyPlatformWindows();
	ImGui::DestroyContext();
}

void ImGui_Impl_NewFrame()
{
	ImGui_ImplBgfx_NewFrame();

	if (!Application::Get().AcceptsUserInput())
	{
		// No SDL mouse polling, cursor warping or gamepad input during virtual interaction.
		ImGuiIO& io = ImGui::GetIO();
		const glm::ivec2 size = Application::Get().GetWindowSize();
		io.DisplaySize = { static_cast<float>(size.x), static_cast<float>(size.y) };
		io.DeltaTime = 1.f / 60;
	}
	else
	{
		ImGui_ImplSDL2_NewFrame();
	}

	ImGui::NewFrame();
}

void ImGui_Impl_Render(bool sceneOnly)
{
	ImGui::Render();

	ImGui_ImplBgfx_RenderDrawLists(ImGui::GetDrawData(), sceneOnly);
}
