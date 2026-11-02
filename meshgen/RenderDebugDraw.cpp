#include "pch.h"
#include "RenderDebugDraw.h"

#include "meshgen/ResourceManager.h"

RenderDebugDraw::RenderDebugDraw()
{
	m_simpleColorProgram = g_resourceMgr->GetProgramHandle(ShaderProgram::Simple_Color);
	assert(bgfx::isValid(m_simpleColorProgram));

	// Reserve dynamic buffers for our debug draw commands
	m_ddPointsVB = bgfx::createDynamicVertexBuffer(0u, ThickPointVertex::layout, BGFX_BUFFER_ALLOW_RESIZE);
	m_ddLinesVB = bgfx::createDynamicVertexBuffer(0u, ThickLineVertex::layout, BGFX_BUFFER_ALLOW_RESIZE);
	m_ddTrisVB = bgfx::createDynamicVertexBuffer(0u, SimpleColoredVertex::layout, BGFX_BUFFER_ALLOW_RESIZE);
	m_ddIndexBuffer = bgfx::createDynamicIndexBuffer(0u, BGFX_BUFFER_ALLOW_RESIZE);

	assert(bgfx::isValid(m_ddPointsVB));
	assert(bgfx::isValid(m_ddLinesVB));
	assert(bgfx::isValid(m_ddTrisVB));
	assert(bgfx::isValid(m_ddIndexBuffer));
}

RenderDebugDraw::~RenderDebugDraw()
{
	DestroyObjects();
}

void RenderDebugDraw::Render()
{
	if (m_points.empty() && m_lines.empty() && m_tris.empty())
		return;

	bgfx::Encoder* encoder = bgfx::begin();

	if (!m_points.empty())
	{
		bgfx::update(m_ddPointsVB, 0, bgfx::copy(m_points.data(), static_cast<uint32_t>(m_points.size()) * ThickPointVertex::layout.getStride()));

		ThickPointVertex::Encode(encoder, m_ddPointsVB, 0, static_cast<uint32_t>(m_points.size()),
			BGFX_STATE_MSAA | BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_BLEND_ALPHA);

		m_points.clear();
	}

	if (!m_lines.empty())
	{
		bgfx::update(m_ddLinesVB, 0, bgfx::copy(m_lines.data(), static_cast<uint32_t>(m_lines.size()) * ThickLineVertex::layout.getStride()));

		encoder->setMarker("DebugDraw: Lines");

		ThickLineVertex::Encode(encoder, m_ddLinesVB, 0, static_cast<uint32_t>(m_lines.size()),
			BGFX_STATE_MSAA | BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_BLEND_ALPHA);

		m_lines.clear();
	}

	if (!m_tris.empty())
	{
		bgfx::update(m_ddTrisVB, 0, bgfx::copy(m_tris.data(), static_cast<uint32_t>(m_tris.size()) * SimpleColoredVertex::layout.getStride()));
		bgfx::update(m_ddIndexBuffer, 0, bgfx::copy(m_triIndices.data(), static_cast<uint32_t>(m_triIndices.size() * sizeof(uint16_t))));

		encoder->setMarker("DebugDraw: Triangles");
		encoder->setVertexBuffer(0, m_ddTrisVB);
		encoder->setIndexBuffer(m_ddIndexBuffer, 0, static_cast<uint32_t>(m_triIndices.size()));
		encoder->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_CULL_CW | BGFX_STATE_WRITE_A | BGFX_STATE_BLEND_ALPHA);
		encoder->submit(View_Transparent, m_simpleColorProgram);

		m_tris.clear();
		m_triIndices.clear();
	}

	bgfx::end(encoder);
}

void RenderDebugDraw::DestroyObjects()
{
	if (bgfx::isValid(m_ddLinesVB))
	{
		bgfx::destroy(m_ddLinesVB);
		m_ddLinesVB = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_ddPointsVB))
	{
		bgfx::destroy(m_ddPointsVB);
		m_ddPointsVB = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_ddTrisVB))
	{
		bgfx::destroy(m_ddTrisVB);
		m_ddTrisVB = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_ddIndexBuffer))
	{
		bgfx::destroy(m_ddIndexBuffer);
		m_ddIndexBuffer = BGFX_INVALID_HANDLE;
	}

	m_numPendingVerts = 0;
	m_pendingLine = false;
}

//
// Points
//

void RenderDebugDraw::DrawPoint(const glm::vec3& pos, uint32_t color, float size)
{
	DrawPoint(pos, ImColor(color), size);
}

void RenderDebugDraw::DrawPoint(const glm::vec3& pos, const ImColor& color, float size)
{
	m_points.emplace_back(pos, size * m_pointSize, color);
}

//
// Lines
//

void RenderDebugDraw::DrawLine(const glm::vec3& fromPos, const glm::vec3& toPos, uint32_t color, float size)
{
	DrawLine(fromPos, toPos, ImColor(color), size);
}

void RenderDebugDraw::DrawLine(const glm::vec3& fromPos, const glm::vec3& toPos, const ImColor& color, float size)
{
	m_lines.emplace_back(fromPos, size, color, toPos, size, color);
}

void RenderDebugDraw::DrawLine(const glm::vec3& fromPos, uint32_t fromColor, const glm::vec3& toPos, uint32_t toColor, float size)
{
	DrawLine(fromPos, ImColor(fromColor), toPos, ImColor(toColor), size);
}

void RenderDebugDraw::DrawLine(const glm::vec3& fromPos, const ImColor& fromColor, const glm::vec3& toPos, const ImColor& toColor, float size)
{
	m_lines.emplace_back(fromPos, size, fromColor, toPos, size, toColor);
}

void RenderDebugDraw::AddLineVertex(const glm::vec3& pos, uint32_t color, float size)
{
	AddLineVertex(pos, ImColor(color), size);
}

void RenderDebugDraw::AddLineVertex(const glm::vec3& pos, const ImColor& color, float size)
{
	if (m_pendingLine)
	{
		m_lines.emplace_back(m_pendingLinePos, m_pendingLineSize, m_pendingLineColor,
			pos, size, color);

		m_pendingLine = false;
	}
	else
	{
		m_pendingLinePos = pos;
		m_pendingLineSize = size;
		m_pendingLineColor = color;

		m_pendingLine = true;
	}
}

//
// Triangles
//

void RenderDebugDraw::DrawTriangle(glm::vec3* points, uint32_t color)
{
	DrawTriangle(points, ImColor(color));
}

void RenderDebugDraw::DrawTriangle(glm::vec3* points, const ImColor& color)
{
	assert(m_numPendingVerts == 0);

	m_tris.emplace_back(points[0], color);
	m_tris.emplace_back(points[1], color);
	m_tris.emplace_back(points[2], color);

	uint16_t index = static_cast<uint16_t>(m_tris.size()) - 3;
	m_triIndices.push_back(index);
	m_triIndices.push_back(index + 1);
	m_triIndices.push_back(index + 2);
}

void RenderDebugDraw::DrawTriangle(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, uint32_t color)
{
	DrawTriangle(p0, p1, p2, ImColor(color));
}

void RenderDebugDraw::DrawTriangle(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const ImColor& color)
{
	assert(m_numPendingVerts == 0);

	m_tris.emplace_back(p0, color);
	m_tris.emplace_back(p1, color);
	m_tris.emplace_back(p2, color);

	uint16_t index = static_cast<uint16_t>(m_tris.size()) - 3;
	m_triIndices.push_back(index);
	m_triIndices.push_back(index + 1);
	m_triIndices.push_back(index + 2);
}

void RenderDebugDraw::AddTriangleVertex(const glm::vec3& pos, uint32_t color)
{
	AddTriangleVertex(pos, ImColor(color));
}

void RenderDebugDraw::AddTriangleVertex(const glm::vec3& pos, const ImColor& color)
{
	++m_numPendingVerts;

	m_tris.emplace_back(pos, color);

	if (m_numPendingVerts == 3)
	{
		uint16_t index = static_cast<uint16_t>((m_tris.size())) - 3;
		m_triIndices.push_back(index);
		m_triIndices.push_back(index + 1);
		m_triIndices.push_back(index + 2);

		m_numPendingVerts = 0;
	}
}

//
// Quads
//

void RenderDebugDraw::DrawQuad(glm::vec3* points, uint32_t color)
{
	DrawQuad(points, ImColor(color));
}

void RenderDebugDraw::DrawQuad(glm::vec3* points, const ImColor& color)
{
	assert(m_numPendingVerts == 0);

	m_tris.emplace_back(points[0], color);
	m_tris.emplace_back(points[1], color);
	m_tris.emplace_back(points[2], color);
	m_tris.emplace_back(points[3], color);

	uint16_t index = static_cast<uint16_t>(m_tris.size()) - 4;
	m_triIndices.push_back(index);
	m_triIndices.push_back(index + 1);
	m_triIndices.push_back(index + 2);
	m_triIndices.push_back(index + 1);
	m_triIndices.push_back(index + 3);
	m_triIndices.push_back(index + 2);
}

void RenderDebugDraw::DrawQuad(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, uint32_t color)
{
	DrawTriangle(p0, p1, p2, ImColor(color));
}

void RenderDebugDraw::DrawQuad(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, const ImColor& color)
{
	assert(m_numPendingVerts == 0);

	m_tris.emplace_back(p0, color);
	m_tris.emplace_back(p1, color);
	m_tris.emplace_back(p2, color);
	m_tris.emplace_back(p3, color);

	uint16_t index = static_cast<uint16_t>(m_tris.size()) - 4;
	m_triIndices.push_back(index);
	m_triIndices.push_back(index + 1);
	m_triIndices.push_back(index + 2);
	m_triIndices.push_back(index + 1);
	m_triIndices.push_back(index + 3);
	m_triIndices.push_back(index + 2);
}

void RenderDebugDraw::AddQuadVertex(const glm::vec3& pos, uint32_t color)
{
	AddQuadVertex(pos, ImColor(color));
}

void RenderDebugDraw::AddQuadVertex(const glm::vec3& pos, const ImColor& color)
{
	++m_numPendingVerts;

	m_tris.emplace_back(pos, color);

	if (m_numPendingVerts == 4)
	{
		uint16_t index = static_cast<uint16_t>((m_tris.size())) - 4;
		m_triIndices.push_back(index);
		m_triIndices.push_back(index + 1);
		m_triIndices.push_back(index + 2);
		m_triIndices.push_back(index + 1);
		m_triIndices.push_back(index + 3);
		m_triIndices.push_back(index + 2);

		m_numPendingVerts = 0;
	}
}

//
// Primitives
//

void RenderDebugDraw::DrawLineBox(const glm::mat4x4& transform, uint32_t fillColor, uint32_t wireframeColor)
{
	DrawLineBox(transform, ImColor(fillColor), ImColor(wireframeColor));
}

static constexpr uint16_t faceIndices[6][12] = {
	{ 4, 6, 5,  4, 7, 6,   4, 5, 6,  4, 6, 7 },
	{ 0, 1, 2,  0, 2, 3,   0, 2, 1,  0, 3, 2 },
	{ 1, 6, 2,  1, 5, 6,   1, 2, 6,  1, 6, 5 },
	{ 0, 3, 7,  0, 7, 4,   0, 7, 3,  0, 4, 7 },
	{ 2, 7, 3,  2, 6, 7,   2, 3, 7,  2, 7, 6 },
	{ 0, 5, 1,  0, 4, 5,   0, 1, 5,  0, 5, 4 },
};

static constexpr uint16_t edgeIndices[12][2] = {
	{ 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 },
	{ 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 },
	{ 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 },
};

void RenderDebugDraw::DrawLineBox(const glm::mat4x4& transform, const ImColor& fillColor, const ImColor& wireframeColor)
{
	assert(m_numPendingVerts == 0);

	static constexpr glm::vec3 unitCubeVerts[8] = {
		{ -0.5f, -0.5f, -0.5f },
		{  0.5f, -0.5f, -0.5f },
		{  0.5f, -0.5f,  0.5f },
		{ -0.5f, -0.5f,  0.5f },
		{ -0.5f,  0.5f, -0.5f },
		{  0.5f,  0.5f, -0.5f },
		{  0.5f,  0.5f,  0.5f },
		{ -0.5f,  0.5f,  0.5f },
	};

	// Transform vertices to world space
	glm::vec3 verts[8];
	for (int i = 0; i < 8; ++i)
	{
		glm::vec4 v = transform * glm::vec4(unitCubeVerts[i], 1.0f);
		verts[i] = glm::vec3(v);
	}

	if (fillColor.Value.w > 0)
	{
		uint16_t baseIndex = static_cast<uint16_t>(m_tris.size());
		for (int i = 0; i < 8; ++i)
		{
			m_tris.emplace_back(verts[i], fillColor);
		}

		for (int face = 0; face < 6; ++face)
		{
			for (int tri = 0; tri < 12; ++tri)
			{
				m_triIndices.push_back(baseIndex + faceIndices[face][tri]);
			}
		}
	}

	if (wireframeColor.Value.w > 0)
	{
		for (int edge = 0; edge < 12; ++edge)
		{
			const glm::vec3& v0 = verts[edgeIndices[edge][0]];
			const glm::vec3& v1 = verts[edgeIndices[edge][1]];
			m_lines.emplace_back(v0, 2.0f, wireframeColor, v1, 2.0f, wireframeColor);
		}
	}
}

void RenderDebugDraw::DrawLineBox(const glm::mat4x4& transform, aabb boundingBox, uint32_t fillColor, uint32_t wireframeColor)
{
	DrawLineBox(transform, boundingBox, ImColor(fillColor), ImColor(wireframeColor));
}

void RenderDebugDraw::DrawLineBox(const glm::mat4x4& transform, aabb boundingBox, const ImColor& fillColor, const ImColor& wireframeColor)
{
	assert(m_numPendingVerts == 0);

	const glm::vec3 cubeVerts[8] = {
		{ boundingBox[0], boundingBox[1], boundingBox[2] },
		{ boundingBox[3], boundingBox[1], boundingBox[2] },
		{ boundingBox[3], boundingBox[1], boundingBox[5] },
		{ boundingBox[0], boundingBox[1], boundingBox[5] },
		{ boundingBox[0], boundingBox[4], boundingBox[2] },
		{ boundingBox[3], boundingBox[4], boundingBox[2] },
		{ boundingBox[3], boundingBox[4], boundingBox[5] },
		{ boundingBox[0], boundingBox[4], boundingBox[5] },
	};

	// Transform vertices to world space
	glm::vec3 verts[8];
	for (int i = 0; i < 8; ++i)
	{
		glm::vec4 v = transform * glm::vec4(cubeVerts[i], 1.0f);
		verts[i] = glm::vec3(v);
	}

	if (fillColor.Value.w > 0)
	{
		uint16_t baseIndex = static_cast<uint16_t>(m_tris.size());
		for (int i = 0; i < 8; ++i)
		{
			m_tris.emplace_back(verts[i], fillColor);
		}

		for (int face = 0; face < 6; ++face)
		{
			for (int tri = 0; tri < 12; ++tri)
			{
				m_triIndices.push_back(baseIndex + faceIndices[face][tri]);
			}
		}
	}

	if (wireframeColor.Value.w > 0)
	{
		for (int edge = 0; edge < 12; ++edge)
		{
			const glm::vec3& v0 = verts[edgeIndices[edge][0]];
			const glm::vec3& v1 = verts[edgeIndices[edge][1]];
			m_lines.emplace_back(v0, 2.0f, wireframeColor, v1, 2.0f, wireframeColor);
		}
	}
}
