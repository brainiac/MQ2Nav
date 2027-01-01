// Derived from this Gist by Richard Gale:
//     https://gist.github.com/RichardGale/6e2b74bc42b3005e08397236e4be0fd0

#include "imgui/imgui.h"
#include <bx/bx.h>
// ImGui BGFX binding

// You can copy and use unmodified imgui_impl_* files in your project. See
// main.cpp for an example of using this. If you use this binding you'll need to
// call 4 functions: ImGui_ImplXXXX_Init(), ImGui_ImplXXXX_NewFrame(),
// ImGui::Render() and ImGui_ImplXXXX_Shutdown(). If you are new to ImGui, see
// examples/README.txt and documentation at the top of imgui.cpp.
// https://github.com/ocornut/imgui

void ImGui_ImplBgfx_Init();
void ImGui_ImplBgfx_Shutdown();
void ImGui_ImplBgfx_NewFrame();
void ImGui_ImplBgfx_RenderDrawLists(struct ImDrawData* draw_data, bool sceneOnly);

// Use if you want to reset your rendering device without losing ImGui state.
void ImGui_ImplBgfx_InvalidateDeviceObjects();

#define BGFX_IMGUI_FLAGS_NONE                0x00
#define BGFX_IMGUI_FLAGS_ALPHA_BLEND         0x01
#define BGFX_IMGUI_FLAGS_POINT_SAMPLE        0x02

namespace ImGui
{
	struct TextureBgfx
	{
		bgfx::TextureHandle handle;
		uint8_t  flags;
		uint8_t  mip;
		uint32_t unused;
	};

	inline ImTextureID toId(bgfx::TextureHandle handle, uint8_t flags, uint8_t mip)
	{
		TextureBgfx tex
		{
			.handle = handle,
			.flags = flags,
			.mip = mip,
			.unused = 0,
		};

		return bx::bitCast<ImTextureID>(tex);
	}

	// Helper function for passing bgfx::TextureHandle to ImGui::Image.
	inline void Image(bgfx::TextureHandle handle, uint8_t flags, uint8_t mip, const ImVec2& size, const ImVec2& uv0 = ImVec2(0.0f, 0.0f),
		const ImVec2& uv1 = ImVec2(1.0f, 1.0f), const ImVec4& tintCol = ImVec4(1.0f, 1.0f, 1.0f, 1.0f), const ImVec4& borderCol = ImVec4(0.0f, 0.0f, 0.0f, 0.0f))
	{
		Image(toId(handle, flags, mip), size, uv0, uv1, tintCol, borderCol);
	}

	// Helper function for passing bgfx::TextureHandle to ImGui::ImageButton.
	inline bool ImageButton(const char* str_id, bgfx::TextureHandle handle, uint8_t flags, uint8_t mip, const ImVec2& size,
		const ImVec2& uv0 = ImVec2(0.0f, 0.0f), const ImVec2& uv1 = ImVec2(1.0f, 1.0f), const ImVec4& bgCol = ImVec4(0.0f, 0.0f, 0.0f, 0.0f),
		const ImVec4& tintCol = ImVec4(1.0f, 1.0f, 1.0f, 1.0f))
	{
		return ImageButton(str_id, toId(handle, flags, mip), size, uv0, uv1, bgCol, tintCol);
	}

	// Helper function for passing bgfx::TextureHandle to ImGui::ImageButton.
	inline bool ImageButton(const char* str_id, bgfx::TextureHandle handle, const ImVec2& size, const ImVec2& uv0 = ImVec2(0.0f, 0.0f),
		const ImVec2& uv1 = ImVec2(1.0f, 1.0f), const ImVec4& bgCol = ImVec4(0.0f, 0.0f, 0.0f, 0.0f),
		const ImVec4& tintCol = ImVec4(1.0f, 1.0f, 1.0f, 1.0f))
	{
		return ImageButton(str_id, handle, BGFX_IMGUI_FLAGS_ALPHA_BLEND, 0, size, uv0, uv1, bgCol, tintCol);
	}
}
