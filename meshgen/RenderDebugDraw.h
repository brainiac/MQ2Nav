#pragma once

#include "meshgen/CommonShaders.h"

#include "common/math/aabb.h"
#include "imgui/imgui.h"

class RenderDebugDraw
{
public:
	RenderDebugDraw();
	~RenderDebugDraw();

	void Render();
	void DestroyObjects();

	// Points

	void SetPointSize(float pointSize) { m_pointSize = pointSize; }
	float GetPointSize() const { return m_pointSize; }

	void DrawPoint(const glm::vec3& pos, uint32_t color, float size);
	void DrawPoint(const glm::vec3& pos, const ImColor& color, float size);

	// Lines

	void DrawLine(const glm::vec3& fromPos, const glm::vec3& toPos, uint32_t color, float size);
	void DrawLine(const glm::vec3& fromPos, const glm::vec3& toPos, const ImColor& color, float size);
	void DrawLine(const glm::vec3& fromPos, uint32_t fromColor, const glm::vec3& toPos, uint32_t toColor, float size);
	void DrawLine(const glm::vec3& fromPos, const ImColor& fromColor, const glm::vec3& toPos, const ImColor& toColor, float size);

	void AddLineVertex(const glm::vec3& pos, uint32_t color, float size);
	void AddLineVertex(const glm::vec3& pos, const ImColor& color, float size);

	// Triangles

	void DrawTriangle(glm::vec3* points, uint32_t color);
	void DrawTriangle(glm::vec3* points, const ImColor& color);
	void DrawTriangle(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, uint32_t color);
	void DrawTriangle(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const ImColor& color);

	void AddTriangleVertex(const glm::vec3& pos, uint32_t color);
	void AddTriangleVertex(const glm::vec3& pos, const ImColor& color);

	// Quads

	void DrawQuad(glm::vec3* points, uint32_t color);
	void DrawQuad(glm::vec3* points, const ImColor& color);
	void DrawQuad(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, uint32_t color);
	void DrawQuad(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, const ImColor& color);

	void AddQuadVertex(const glm::vec3& pos, uint32_t color);
	void AddQuadVertex(const glm::vec3& pos, const ImColor& color);

	// Primitives

	void DrawLineBox(const glm::mat4x4& transform, uint32_t fillColor, uint32_t wireframeColor);
	void DrawLineBox(const glm::mat4x4& transform, const ImColor& fillColor, const ImColor& wireframeColor);

	void DrawLineBox(const glm::mat4x4& transform, aabb boundingBox, uint32_t fillColor, uint32_t wireframeColor);
	void DrawLineBox(const glm::mat4x4& transform, aabb boundingBox, const ImColor& fillColor, const ImColor& wireframeColor);

private:
	std::vector<ThickPointVertex> m_points;
	std::vector<ThickLineVertex> m_lines;
	std::vector<SimpleColoredVertex> m_tris;
	std::vector<uint16_t> m_triIndices;
	float m_pointSize = 0.5f;
	int m_numPendingVerts = 0;

	bool m_pendingLine = false;
	glm::vec3 m_pendingLinePos;
	float m_pendingLineSize = {};
	ImColor m_pendingLineColor;

	bgfx::DynamicVertexBufferHandle m_ddPointsVB = BGFX_INVALID_HANDLE;
	bgfx::DynamicVertexBufferHandle m_ddLinesVB = BGFX_INVALID_HANDLE;
	bgfx::DynamicVertexBufferHandle m_ddTrisVB = BGFX_INVALID_HANDLE;
	bgfx::DynamicIndexBufferHandle m_ddIndexBuffer = BGFX_INVALID_HANDLE;

	bgfx::ProgramHandle m_simpleColorProgram = BGFX_INVALID_HANDLE;
};
