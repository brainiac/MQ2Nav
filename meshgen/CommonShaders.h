#pragma once

#include "imgui/imgui.h"
#include "glm/vec3.hpp"
#include "glm/vec4.hpp"

inline constexpr int View_Default = 0;
inline constexpr int View_Transparent = 1;

// Debug overlays render after the scene so they don't mix into its transparency sort.
inline constexpr int View_Overlay = 2;          // navmesh + wall outlines, no depth writes
inline constexpr int View_OverlayDepth = 3;     // invisible wall depth pre-pass (no color)
inline constexpr int View_OverlayWalls = 4;     // invisible wall color, nearest layer only (DEPTH_TEST_LEQUAL)

struct SimpleColoredVertex
{
	glm::vec3 pos;
	uint32_t  color;

	static void init()
	{
		layout
			.begin()
				.add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
				.add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
			.end();
	}

	SimpleColoredVertex() = default;
	SimpleColoredVertex(glm::vec3 pos, uint32_t color) : pos(pos), color(color) {}

	inline static bgfx::VertexLayout layout;
};

// general purpose 1x1 centered on 0, 0 (-0.5, -0.5 -> 0.5, 0.5);
struct UnitQuad
{
	static bgfx::VertexBufferHandle VB;
	static bgfx::IndexBufferHandle IB;
};

struct ThickLineVertex
{
	glm::vec4 linePosWidthA;
	glm::vec4 lineColA;
	glm::vec4 linePosWidthB;
	glm::vec4 lineColB;

	ThickLineVertex(glm::vec3 posA, float widthA, ImColor colA, glm::vec3 posB, float widthB, ImColor colB)
		: linePosWidthA(posA.x, posA.y, posA.z, widthA)
		, lineColA(colA.Value.x, colA.Value.y, colA.Value.z, colA.Value.w)
		, linePosWidthB(posB.x, posB.y, posB.z, widthB)
		, lineColB(colB.Value.x, colB.Value.y, colB.Value.z, colB.Value.w)
	{
	}

	ThickLineVertex(const glm::vec3& posA, float widthA, const glm::vec4& colA,
		const glm::vec3& posB, float widthB, const glm::vec4& colB)
		: linePosWidthA(posA.x, posA.y, posA.z, widthA)
		, lineColA(colA)
		, linePosWidthB(posB.x, posB.y, posB.z, widthB)
		, lineColB(colB)
	{
	}

	ThickLineVertex(glm::vec3 posA, float widthA, ImColor colA)
		: linePosWidthA(posA.x, posA.y, posA.z, widthA)
		, lineColA(colA.Value.x, colA.Value.y, colA.Value.z, colA.Value.w)
	{
	}

	static void init()
	{
		layout
			.begin()
				.add(bgfx::Attrib::TexCoord7, 4, bgfx::AttribType::Float)
				.add(bgfx::Attrib::TexCoord6, 4, bgfx::AttribType::Float)
				.add(bgfx::Attrib::TexCoord5, 4, bgfx::AttribType::Float)
				.add(bgfx::Attrib::TexCoord4, 4, bgfx::AttribType::Float)
			.end();
	}

	static void Encode(
		bgfx::Encoder* encoder,
		bgfx::VertexBufferHandle vertexBuffer,
		uint32_t start,
		uint32_t num,
		uint64_t state,
		uint32_t rgba = 0,
		bgfx::ViewId view = View_Transparent);

	static void Encode(
		bgfx::Encoder* encoder,
		bgfx::DynamicVertexBufferHandle vertexBuffer,
		uint32_t start,
		uint32_t num,
		uint64_t state,
		uint32_t rgba = 0,
		bgfx::ViewId view = View_Transparent);

	static bgfx::VertexLayout layout;
	static bgfx::ProgramHandle program;

	// unit quad vertex buffer and index buffer used for instanced rendering.
	static bgfx::VertexBufferHandle quadVB;
	static bgfx::IndexBufferHandle quadIB;
};

struct ThickPointVertex
{
	glm::vec4 pos;
	glm::vec4 color;
	glm::vec4 width;

	ThickPointVertex(const glm::vec3& pos, float width, ImColor color)
		: pos(pos.x, pos.y, pos.z, 1.0f)
		, color(color.Value.x, color.Value.y, color.Value.z, color.Value.w)
		, width(width, 0, 0, 0)
	{
	}

	static void Encode(
		bgfx::Encoder* encoder,
		bgfx::VertexBufferHandle vertexBuffer,
		uint32_t start,
		uint32_t num,
		uint64_t state,
		uint32_t rgba = 0,
		bgfx::ViewId view = View_Transparent);

	static void Encode(
		bgfx::Encoder* encoder,
		bgfx::DynamicVertexBufferHandle vertexBuffer,
		uint32_t start,
		uint32_t num,
		uint64_t state,
		uint32_t rgba = 0,
		bgfx::ViewId view = View_Transparent);

	static void init()
	{
		layout
			.begin()
				.add(bgfx::Attrib::TexCoord7, 4, bgfx::AttribType::Float)
				.add(bgfx::Attrib::TexCoord6, 4, bgfx::AttribType::Float)
				.add(bgfx::Attrib::TexCoord5, 4, bgfx::AttribType::Float)
			.end();
	}

	static bgfx::VertexLayout layout;
	static bgfx::ProgramHandle program;

	// unit quad vertex buffer and index buffer used for instanced rendering.
	static bgfx::VertexBufferHandle quadVB;
	static bgfx::IndexBufferHandle quadIB;
};

void CommonShadersInit();
void CommonShadersShutdown();

