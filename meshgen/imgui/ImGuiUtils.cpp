/*
 * MacroQuest: The extension platform for EverQuest
 * Copyright (C) 2002-present MacroQuest Authors
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to
 * deal in the Software without restriction, including without limitation the
 * rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
 * sell copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

// Modified for MeshGen. See fonts/NOTICE.txt for the embedded font licenses.
#include "ImGuiUtils.h"

#include <imgui_internal.h>
#include <Windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>

const unsigned int* GetFontAwesomeCompressedData();
const unsigned int GetFontAwesomeCompressedSize();
const unsigned int* GetMaterialIconsCompressedData();
const unsigned int GetMaterialIconsCompressedSize();
const unsigned int* GetRobotoRegularCompressedData();
const unsigned int GetRobotoRegularCompressedSize();

namespace mq::imgui {

ImFont* ConsoleFont = nullptr;
ImFont* LargeIconFont = nullptr;
ImFont* LargeTextFont = nullptr;

static void ConfigureDefaultFont(ImFontAtlas* atlas)
{
	// font: Roboto Regular @ 16px
	ImFontConfig rrConfig;
	strcpy_s(rrConfig.Name, "RobotoRegular");
	rrConfig.OversampleH = rrConfig.OversampleV = 3;
	ImFont* DefaultFont = atlas->AddFontFromMemoryCompressedTTF(GetRobotoRegularCompressedData(), GetRobotoRegularCompressedSize(), 16.0, &rrConfig);

	// font: FontAwesome
	ImFontConfig faConfig;
	faConfig.DstFont = DefaultFont;
	faConfig.MergeMode = true;
	strcpy_s(faConfig.Name, "FontAwesome");
	faConfig.GlyphMinAdvanceX = 14.0f;
	faConfig.GlyphOffset.x = 0.0f;
	static const ImWchar icon_ranges[] = { ICON_MIN_FA, ICON_MAX_FA, 0 };
	atlas->AddFontFromMemoryCompressedTTF(GetFontAwesomeCompressedData(), GetFontAwesomeCompressedSize(), 14.0f, &faConfig, icon_ranges);

	// font: Material Design Icons
	ImFontConfig mdConfig;
	mdConfig.DstFont = DefaultFont;
	mdConfig.MergeMode = true;
	mdConfig.GlyphMinAdvanceX = 16.0f;
	mdConfig.GlyphOffset.y = 3.f;
	strcpy_s(mdConfig.Name, "MaterialDesignIcons");
	static const ImWchar md_icon_ranges[] = { ICON_MIN_MD, ICON_MAX_MD, 0 };
	atlas->AddFontFromMemoryCompressedTTF(GetMaterialIconsCompressedData(), GetMaterialIconsCompressedSize(), 16.0f, &mdConfig, md_icon_ranges);

	char szWindowsPath[MAX_PATH] = { 0 };
	if (::GetWindowsDirectoryA(szWindowsPath, MAX_PATH) != 0)
	{
		// console font: Lucida Console @ 13px
		std::error_code ec;

		char szConsoleFont[MAX_PATH];
		sprintf_s(szConsoleFont, "%s\\fonts\\lucon.ttf", szWindowsPath);

		if (std::filesystem::is_regular_file(szConsoleFont, ec))
		{
			ImFontConfig consoleFontConfig;
			consoleFontConfig.OversampleH = consoleFontConfig.OversampleV = 3;
			ConsoleFont = atlas->AddFontFromFileTTF(szConsoleFont, 13.0f, &consoleFontConfig);
		}
	}

	if (!ConsoleFont)
	{
		ConsoleFont = atlas->AddFontDefault();
	}
}

static void ConfigureLargeFont(ImFontAtlas* atlas)
{
	// font: Roboto Regular @ 22px
	ImFontConfig rrConfig;
	strcpy_s(rrConfig.Name, "RobotoRegular (Large)");
	LargeTextFont = atlas->AddFontFromMemoryCompressedTTF(GetRobotoRegularCompressedData(), GetRobotoRegularCompressedSize(), 22.0, &rrConfig);

	// font: FontAwesome @ 22px
	ImFontConfig faConfig;
	faConfig.DstFont = LargeTextFont;
	faConfig.MergeMode = true;
	strcpy_s(faConfig.Name, "FontAwesome (Large)");
	faConfig.GlyphOffset.x = 1.0f;
	static const ImWchar icon_ranges[] = { ICON_MIN_FA, ICON_MAX_FA, 0 };
	atlas->AddFontFromMemoryCompressedTTF(GetFontAwesomeCompressedData(), GetFontAwesomeCompressedSize(), 20.0f, &faConfig, icon_ranges);

	// font: Material Design Icons @ 22px
	ImFontConfig mdConfig;
	mdConfig.DstFont = LargeTextFont;
	mdConfig.MergeMode = true;
	mdConfig.GlyphMinAdvanceX = 22.0f;
	mdConfig.GlyphOffset.y = 4.f;
	strcpy_s(mdConfig.Name, "MaterialDesignIcons (Large)");
	static const ImWchar md_icon_ranges[] = { ICON_MIN_MD, ICON_MAX_MD, 0 };
	atlas->AddFontFromMemoryCompressedTTF(GetMaterialIconsCompressedData(), GetMaterialIconsCompressedSize(), 22.0f, &mdConfig, md_icon_ranges);

	LargeIconFont = LargeTextFont;
}

void ConfigureFonts(ImFontAtlas* atlas)
{
	ConfigureDefaultFont(atlas);
	ConfigureLargeFont(atlas);
}

void ConfigureStyle()
{
	ImGuiStyle& style = ImGui::GetStyle();

	ImGui::StyleColorsDark(&style);

	style.Alpha = 1.0f;
	style.FrameRounding = 0.0f;
	style.WindowRounding = 0.0f;
	style.ChildRounding = 0.0f;
	style.ScrollbarRounding = 0.0f;
	style.GrabRounding = 0.0f;
	style.WindowTitleAlign = ImVec2(0.5f, 0.5f);
}

void HelpMarker(const char* desc, float width, ImFont* tooltipFont)
{
	ImGui::TextDisabled(ICON_FA_QUESTION_CIRCLE_O);

	if (ImGui::IsItemHovered())
	{
		ImGui::BeginTooltip();
		ImGui::PushTextWrapPos(width);

		if (tooltipFont)
		{
			ImGui::PushFont(tooltipFont, tooltipFont->LegacySize);
		}

		ImGui::TextUnformatted(desc);

		if (tooltipFont)
		{
			ImGui::PopFont();
		}

		ImGui::PopTextWrapPos();
		ImGui::EndTooltip();
	}
}

void RenderText(int x, int y, const ImVec4& color, const char* fmt, ...)
{
	const char* text;
	const char* end;
	va_list args;
	va_start(args, fmt);
	ImFormatStringToTempBufferV(&text, &end, fmt, args);
	va_end(args);

	// Negative coordinates are offsets from the opposite screen edge.
	const ImVec2 display = ImGui::GetIO().DisplaySize;
	const ImVec2 pos(x < 0 ? display.x + x : float(x), y < 0 ? display.y + y : float(y));
	ImGui::GetForegroundDrawList()->AddText(pos, ImGui::ColorConvertFloat4ToU32(color), text, end);
}

bool CollapsingSubHeader(const char* label, ImGuiTreeNodeFlags flags)
{
	ImGui::PushStyleColor(ImGuiCol_Header, (ImVec4)ImColor(96, 96, 96, 128));
	ImGui::PushStyleColor(ImGuiCol_HeaderHovered, (ImVec4)ImColor(96, 96, 96, 196));
	ImGui::PushStyleColor(ImGuiCol_HeaderActive, (ImVec4)ImColor(96, 96, 96, 255));

	bool result = ImGui::CollapsingHeader(label, flags);

	ImGui::PopStyleColor(3);

	return result;
}

} // namespace mq::imgui
