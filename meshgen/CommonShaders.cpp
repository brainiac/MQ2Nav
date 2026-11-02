#include "pch.h"
#include "CommonShaders.h"

#include "ResourceManager.h"

bgfx::VertexBufferHandle UnitQuad::VB = BGFX_INVALID_HANDLE;
bgfx::IndexBufferHandle UnitQuad::IB = BGFX_INVALID_HANDLE;

bgfx::VertexLayout ThickLineVertex::layout;
bgfx::ProgramHandle ThickLineVertex::program;
bgfx::VertexBufferHandle ThickLineVertex::quadVB = BGFX_INVALID_HANDLE;
bgfx::IndexBufferHandle ThickLineVertex::quadIB = BGFX_INVALID_HANDLE;

bgfx::VertexLayout ThickPointVertex::layout;
bgfx::ProgramHandle ThickPointVertex::program;
bgfx::VertexBufferHandle ThickPointVertex::quadVB = BGFX_INVALID_HANDLE;
bgfx::IndexBufferHandle ThickPointVertex::quadIB = BGFX_INVALID_HANDLE;

struct DebugDrawQuadTemplateVertex
{
	glm::vec3 pos;

	static void init()
	{
		ms_layout
			.begin()
				.add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
			.end();
	}

	inline static bgfx::VertexLayout ms_layout;
};

void ThickLineVertex::Encode(bgfx::Encoder* encoder, bgfx::VertexBufferHandle vertexBuffer,
	uint32_t start, uint32_t num, uint64_t state, uint32_t rgba, bgfx::ViewId view)
{
	encoder->setVertexBuffer(0, quadVB);
	encoder->setIndexBuffer(quadIB);
	encoder->setInstanceDataBuffer(vertexBuffer, start, num);
	encoder->setState(state, rgba);

	encoder->submit(view, program);
}

void ThickLineVertex::Encode(bgfx::Encoder* encoder, bgfx::DynamicVertexBufferHandle vertexBuffer,
	uint32_t start, uint32_t num, uint64_t state, uint32_t rgba, bgfx::ViewId view)
{
	encoder->setVertexBuffer(0, quadVB);
	encoder->setIndexBuffer(quadIB);
	encoder->setInstanceDataBuffer(vertexBuffer, start, num);
	encoder->setState(state, rgba);
	encoder->submit(view, program);
}

void ThickPointVertex::Encode(bgfx::Encoder* encoder, bgfx::VertexBufferHandle vertexBuffer, uint32_t start, uint32_t num, uint64_t state, uint32_t rgba, bgfx::ViewId view)
{
	encoder->setVertexBuffer(0, quadVB);
	encoder->setIndexBuffer(quadIB);
	encoder->setInstanceDataBuffer(vertexBuffer, start, num);
	encoder->setState(state, rgba);

	encoder->submit(view, program);
}

void ThickPointVertex::Encode(bgfx::Encoder* encoder, bgfx::DynamicVertexBufferHandle vertexBuffer, uint32_t start, uint32_t num, uint64_t state, uint32_t rgba, bgfx::ViewId view)
{
	encoder->setVertexBuffer(0, quadVB);
	encoder->setIndexBuffer(quadIB);
	encoder->setInstanceDataBuffer(vertexBuffer, start, num);
	encoder->setState(state, rgba);

	encoder->submit(view, program);
}

void CommonShadersInit()
{
	DebugDrawQuadTemplateVertex::init();

	// unit quad

	glm::vec3 pointQuad[] = {
		{ -0.5f, -0.5f, 0.0f },
		{ -0.5f,  0.5f, 0.0f },
		{  0.5f,  0.5f, 0.0f },
		{  0.5f, -0.5f, 0.0f }
	};

	// unit quad index buffer (also shared with the line quad)
	uint16_t linesIndices[] = {
		0, 1, 2, 0, 2, 3
	};

	UnitQuad::VB = bgfx::createVertexBuffer(bgfx::copy(pointQuad, sizeof(pointQuad)),
		DebugDrawQuadTemplateVertex::ms_layout, 0);
	UnitQuad::IB = bgfx::createIndexBuffer(bgfx::copy(linesIndices, sizeof(linesIndices)), 0);

	assert(bgfx::isValid(UnitQuad::VB));
	assert(bgfx::isValid(UnitQuad::IB));

	//
	// thick lines
	//

	glm::vec3 linesQuad[] = {
		{ 0.0, -1.0, 0.0 },
		{ 0.0,  1.0, 0.0 },
		{ 1.0,  1.0, 0.0 },
		{ 1.0, -1.0, 0.0 }
	};

	ThickLineVertex::init();
	ThickLineVertex::program = g_resourceMgr->GetProgramHandle(ShaderProgram::Primitives_Lines);
	ThickLineVertex::quadVB = bgfx::createVertexBuffer(bgfx::copy(linesQuad, sizeof(linesQuad)),
		DebugDrawQuadTemplateVertex::ms_layout, 0);
	ThickLineVertex::quadIB = UnitQuad::IB;

	assert(bgfx::isValid(ThickLineVertex::program));
	assert(bgfx::isValid(ThickLineVertex::quadVB));
	assert(bgfx::isValid(ThickLineVertex::quadIB));

	//
	// thick points
	//

	ThickPointVertex::init();
	ThickPointVertex::program = g_resourceMgr->GetProgramHandle(ShaderProgram::Primitives_Points);
	ThickPointVertex::quadVB = UnitQuad::VB;
	ThickPointVertex::quadIB = UnitQuad::IB;

	assert(bgfx::isValid(ThickPointVertex::program));
	assert(bgfx::isValid(ThickPointVertex::quadVB));
	assert(bgfx::isValid(ThickPointVertex::quadIB));

	// everything else

	SimpleColoredVertex::init();
}

void CommonShadersShutdown()
{
	bgfx::destroy(UnitQuad::VB);
	UnitQuad::VB = BGFX_INVALID_HANDLE;
	ThickPointVertex::quadVB = BGFX_INVALID_HANDLE;

	bgfx::destroy(ThickLineVertex::quadVB);
	ThickLineVertex::quadVB = BGFX_INVALID_HANDLE;

	bgfx::destroy(UnitQuad::IB);
	UnitQuad::IB = BGFX_INVALID_HANDLE;
	ThickLineVertex::quadIB = BGFX_INVALID_HANDLE;
	ThickPointVertex::quadIB = BGFX_INVALID_HANDLE;
}
