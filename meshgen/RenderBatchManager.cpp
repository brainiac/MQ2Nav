//
// RenderBatchManager.cpp
//

#include "pch.h"
#include "RenderBatchManager.h"

#include "meshgen/CommonShaders.h"
#include "meshgen/ResourceManager.h"
#include "meshgen/MGBitmap.h"
#include "meshgen/RenderManager.h"
#include "meshgen/ZoneRenderManager.h"

#include "eqglib/eqg_material.h"
#include "glm/gtc/type_ptr.hpp"

glm::vec4 g_globalAmbient = { 0.5f, 0.5f, 0.5f, 1.0f };

glm::vec4 g_directionalLightColor = { 1.0f, 1.0f, 1.0f, 1.0f };
glm::vec4 g_directionalLightBounceColor = { 0.0f, 0.0f, 0.0f, 0.0f };
glm::vec4 g_directionalLightNormal = { 0, -0.707f, -0.707f, 1.0f };

static bgfx::VertexLayout s_staticMeshVertexLayout;

void StaticMeshVertex::Init()
{
	s_staticMeshVertexLayout
		.begin()
			.add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
			.add(bgfx::Attrib::Normal, 3, bgfx::AttribType::Float)
			.add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
			.add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
			.add(bgfx::Attrib::Color1, 4, bgfx::AttribType::Uint8, true)
		.end();
}

bgfx::VertexLayout& StaticMeshVertex::GetLayout()
{
	return s_staticMeshVertexLayout;
}

static glm::mat4 computeWorldInverseTranspose(const glm::mat4& worldMatrix)
{
	glm::mat4 inv = glm::inverse(worldMatrix);

	inv[0] = glm::vec4(glm::normalize(glm::vec3(inv[0])), inv[0].w);
	inv[1] = glm::vec4(glm::normalize(glm::vec3(inv[1])), inv[1].w);
	inv[2] = glm::vec4(glm::normalize(glm::vec3(inv[2])), inv[2].w);

	return glm::transpose(inv);
}

RenderBatchManager::RenderBatchManager(ZoneRenderManager* renderManager)
{
	m_renderManager = renderManager;

	// Load shader program
	m_program = g_resourceMgr->GetProgramHandle(ShaderProgram::StaticMesh);

	// Create uniforms
	m_texColorSampler = bgfx::createUniform("s_texColor", bgfx::UniformType::Sampler);

	m_uShadingMode = bgfx::createUniform("u_shadingMode", bgfx::UniformType::Vec4);
	m_uTextureFlags = bgfx::createUniform("u_textureFlags", bgfx::UniformType::Vec4);
	m_uGlobalAmbient = bgfx::createUniform("u_globalAmbient", bgfx::UniformType::Vec4);
	m_uSpecialAmbient = bgfx::createUniform("u_specialAmbient", bgfx::UniformType::Vec4);
	m_uDirectionalLightColor = bgfx::createUniform("u_directionalLightColor", bgfx::UniformType::Vec4);
	m_uDirectionalLightBounceColor = bgfx::createUniform("u_directionalLightBounceColor", bgfx::UniformType::Vec4);
	m_uDirectionalLightNormal = bgfx::createUniform("u_directionalLightNormal", bgfx::UniformType::Vec4);
	m_uPointLightPosRadius = bgfx::createUniform("u_pointLightPosRadius", bgfx::UniformType::Vec4, MAX_POINT_LIGHTS);
	m_uPointLightColor = bgfx::createUniform("u_pointLightColor", bgfx::UniformType::Vec4, MAX_POINT_LIGHTS);
	m_uNormalMatrix = bgfx::createUniform("u_normalMatrix", bgfx::UniformType::Mat4);

	// Create 1x1 white fallback texture
	uint32_t whitePixel = 0xFFFFFFFF;
	m_whiteTexture = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8,
		BGFX_TEXTURE_NONE, bgfx::copy(&whitePixel, 4));

	// Initialize vertex layouts
	StaticMeshVertex::Init();
}

RenderBatchManager::~RenderBatchManager()
{
	if (bgfx::isValid(m_uShadingMode))
	{
		bgfx::destroy(m_uShadingMode);
		m_uShadingMode = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_texColorSampler))
	{
		bgfx::destroy(m_texColorSampler);
		m_texColorSampler = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_uTextureFlags))
	{
		bgfx::destroy(m_uTextureFlags);
		m_uTextureFlags = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_uGlobalAmbient))
	{
		bgfx::destroy(m_uGlobalAmbient);
		m_uGlobalAmbient = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_uSpecialAmbient))
	{
		bgfx::destroy(m_uSpecialAmbient);
		m_uSpecialAmbient = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_uDirectionalLightColor))
	{
		bgfx::destroy(m_uDirectionalLightColor);
		m_uDirectionalLightColor = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_uDirectionalLightBounceColor))
	{
		bgfx::destroy(m_uDirectionalLightBounceColor);
		m_uDirectionalLightBounceColor = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_uDirectionalLightNormal))
	{
		bgfx::destroy(m_uDirectionalLightNormal);
		m_uDirectionalLightNormal = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_uPointLightPosRadius))
	{
		bgfx::destroy(m_uPointLightPosRadius);
		m_uPointLightPosRadius = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_uPointLightColor))
	{
		bgfx::destroy(m_uPointLightColor);
		m_uPointLightColor = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_uNormalMatrix))
	{
		bgfx::destroy(m_uNormalMatrix);
		m_uNormalMatrix = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_whiteTexture))
	{
		bgfx::destroy(m_whiteTexture);
		m_whiteTexture = BGFX_INVALID_HANDLE;
	}

	m_renderManager = nullptr;
}

void RenderBatchManager::SetActivePointLights(const ActivePointLights* lights)
{
	if (lights != nullptr)
	{
		memcpy(&m_activePointLights, lights, sizeof(ActivePointLights));
	}
	else
	{
		memset(&m_activePointLights, 0, sizeof(m_activePointLights));
	}
}

void RenderBatchManager::RenderMaterialBatch(const glm::mat4& worldMtx, const MaterialBatch& batch, bgfx::VertexBufferHandle vertexBuffer, bgfx::IndexBufferHandle indexBuffer)
{
	if (batch.indexCount == 0)
		return;

	// Invisible surfaces only draw as an overlay when enabled. the shader would discard them anyway.
	bool isInvisible = batch.material ? batch.material->IsTransparent() : !batch.isOpaqueUntextured;
	if ((!batch.material || batch.material->IsTransparent()) && !m_renderManager->GetDrawInvisibleWalls())
		return;

	bgfx::Encoder* encoder = bgfx::begin();
	encoder->setTransform(glm::value_ptr(worldMtx));

	glm::mat4 normalMatrix = computeWorldInverseTranspose(worldMtx);
	encoder->setUniform(m_uNormalMatrix, glm::value_ptr(normalMatrix));

	// Bind textures
	bgfx::TextureHandle texHandle = BGFX_INVALID_HANDLE;
	bool hasTexture = false;

	// Note: we need special handling for single detail using alt texture...
	if (batch.material)
	{
		if (eqg::STextureSet* textureSet = batch.material->GetTextureSet())
		{
			// This would be where we want to "lazy load" textures...

			eqg::STexture* texture = &textureSet->textures[textureSet->currentFrame];

			// Currently only supporting the default texture, but this is where we'd have
			// other textures (bump map, etc) handled as well.
			if (MGBitmap* bitmap = static_cast<MGBitmap*>(texture->textures[0].get()))
			{
				texHandle = bitmap->GetTextureHandle();
			}
			else
			{
				texHandle = m_whiteTexture;
			}

			hasTexture = bgfx::isValid(texHandle);
		}
	}
	else if (batch.isOpaqueUntextured)
	{
		// Bind white as a blank texture
		texHandle = m_whiteTexture;
		hasTexture = true;
	}

	encoder->setTexture(0, m_texColorSampler, hasTexture ? texHandle : m_whiteTexture);

	bool useVertexColors = m_renderManager->GetUseVertexColors();
	bool useVertexTints = m_renderManager->GetUseVertexTints();

	bool showInvisible = m_renderManager->GetDrawInvisibleWalls();
	bool isTransparent = isInvisible;
	bool isChroma = false;
	bool isAlpha = false;
	bool isAlphaAdditive = false;
	bool isDepthWrite = true;
	bool isChromaHigh = false;

	if (batch.material)
	{
		isTransparent = batch.material->IsTransparent();
		isChroma = batch.material->IsChroma();
		isAlpha = batch.material->IsAlphaBlend();
		isAlphaAdditive = batch.material->IsAdditiveAlpha();
		isDepthWrite = batch.material->IsDepthWrite();
		isChromaHigh = batch.material->IsChromaHigh();
	}

	glm::vec4 uTextureFlags(
		hasTexture ? 1.0f : 0.0f,
		showInvisible ? 1.0f : 0.0f,
		isTransparent ? 1.0f : 0.0f,
		isChromaHigh ? 0.75294117f : isChroma ? 0.0627450980392157 : 0.0f
	);

	// Unlit invisible walls: no vertex colors and zeroed lights make CalculateShading() return exactly 1.0.
	bool unlit = isTransparent && m_renderManager->GetInvisibleWallsUnlit();
	static const glm::vec4 s_zero(0.0f);

	// Set the vertex colors uniform value
	glm::vec4 uShadingMode(
		// Invisible surfaces are untextured - without vertex colors they would shade to flat white.
		!unlit && useVertexColors ? 1.0f : 0.0f,  // 1.0 = modulate by vertex color, 0.0 = modulate by 1.0f
		// Invisible (RM_FILL_TRANSPARENT) surfaces have no real alpha - show them as a translucent overlay.
		isTransparent ? m_renderManager->GetInvisibleWallAlpha() : batch.material ? static_cast<float>(batch.material->m_alpha) / 255.0f : 1.0f,
		!unlit && useVertexTints && batch.isTint ? 1.0f : 0.0f,
		unlit || m_activePointLights.posRadius[0].w < 0.001f ? 0 : 1.0f
	);

	// Special ambient color is infravision/ultravision + constant ambient.
	glm::vec4 uSpecialAmbient = m_renderManager->GetConstantAmbientColor();

	encoder->setUniform(m_uGlobalAmbient, glm::value_ptr(g_globalAmbient));
	encoder->setUniform(m_uSpecialAmbient, glm::value_ptr(uSpecialAmbient));
	encoder->setUniform(m_uTextureFlags, glm::value_ptr(uTextureFlags));
	encoder->setUniform(m_uShadingMode, glm::value_ptr(uShadingMode));
	encoder->setUniform(m_uDirectionalLightColor, glm::value_ptr(unlit ? s_zero : g_directionalLightColor));
	encoder->setUniform(m_uDirectionalLightBounceColor, glm::value_ptr(unlit ? s_zero : g_directionalLightBounceColor));
	encoder->setUniform(m_uDirectionalLightNormal, glm::value_ptr(g_directionalLightNormal));

	// Set point light uniforms
	encoder->setUniform(m_uPointLightPosRadius, m_activePointLights.posRadius, MAX_POINT_LIGHTS);
	encoder->setUniform(m_uPointLightColor, m_activePointLights.color, MAX_POINT_LIGHTS);

	if (bgfx::isValid(vertexBuffer))
		encoder->setVertexBuffer(0, vertexBuffer);
	if (bgfx::isValid(indexBuffer))
		encoder->setIndexBuffer(indexBuffer, batch.startIndex, batch.indexCount);

	uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
		BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_CULL_CW;

	if (isAlpha)
	{
		state |= BGFX_STATE_BLEND_ALPHA;
	}

	if (isAlphaAdditive)
	{
		state |= BGFX_STATE_BLEND_ADD;
	}

	if (isDepthWrite)
	{
		state |= BGFX_STATE_WRITE_Z;
	}

	bool useTransparentView = isTransparent || isAlpha || isAlphaAdditive;
	if (useTransparentView)
	{
		state &= ~BGFX_STATE_WRITE_Z;
	}

	if (isChroma)
	{
		if (isChromaHigh)
			state |= BGFX_STATE_ALPHA_REF(0xc0);
		else
			state |= BGFX_STATE_ALPHA_REF(0x10);
	}

	if (isTransparent)
	{
		// Invisible walls: depth-only pre-pass, then color with LEQUAL so only the nearest wall layer
		// blends over the finished scene, independent of draw order.
		encoder->setState(BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_CULL_CW);
		encoder->submit(View_OverlayDepth, m_program, 0, BGFX_DISCARD_NONE);

		encoder->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_BLEND_ALPHA
			| BGFX_STATE_DEPTH_TEST_LEQUAL | BGFX_STATE_CULL_CW);
		encoder->submit(View_OverlayWalls, m_program);
		return;
	}

	encoder->setState(state);

	if (useTransparentView)
	{
		// View_Transparent sorts by descending depth. Sort per batch by camera distance to its center.
		glm::vec3 center = glm::vec3(worldMtx * glm::vec4(batch.center, 1.0f));
		float distance = glm::distance(center, g_render->GetCameraPosition());
		encoder->submit(View_Transparent, m_program, std::bit_cast<uint32_t>(distance)); // positive floats sort as uints
	}
	else
	{
		encoder->submit(View_Default, m_program);
	}
}
