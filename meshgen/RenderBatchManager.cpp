//
// RenderBatchManager.cpp
//

#include "pch.h"
#include "RenderBatchManager.h"

#include "meshgen/CommonShaders.h"
#include "meshgen/ResourceManager.h"
#include "meshgen/MGBitmap.h"
#include "meshgen/MGTerrainTile.h"
#include "meshgen/RenderManager.h"
#include "meshgen/ZoneRenderManager.h"

#include "eqglib/eqg_material.h"
#include "eqglib/world_clock.h"
#include "glm/gtc/type_ptr.hpp"

#include <algorithm>

glm::vec4 g_globalAmbient = { 0.5f, 0.5f, 0.5f, 1.0f };

glm::vec4 g_directionalLightColor = { 1.0f, 1.0f, 1.0f, 1.0f };
glm::vec4 g_directionalLightBounceColor = { 0.0f, 0.0f, 0.0f, 0.0f };
glm::vec4 g_directionalLightNormal = { 0, -0.707f, -0.707f, 1.0f };

static bgfx::VertexLayout s_staticMeshVertexLayout;

// Truncate XYZ to normalized bytes. W distinguishes a supplied zero vector from a missing attribute.
static uint32_t PackDirection(const glm::vec3& direction)
{
	const glm::uvec3 bytes((direction * 0.5f + 0.5f) * 255.0f);
	return bytes.x | (bytes.y << 8) | (bytes.z << 16) | 0xff000000u;
}

void StaticMeshVertex::SetTangents(const glm::vec3& tangentDir, const glm::vec3& binormalDir)
{
	tangent = PackDirection(tangentDir);
	binormal = PackDirection(binormalDir);
}

void StaticMeshVertex::Init()
{
	s_staticMeshVertexLayout
		.begin()
			.add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
			.add(bgfx::Attrib::Normal, 3, bgfx::AttribType::Float)
			.add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
			.add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
			.add(bgfx::Attrib::Color1, 4, bgfx::AttribType::Uint8, true)
			.add(bgfx::Attrib::TexCoord1, 2, bgfx::AttribType::Float)
			.add(bgfx::Attrib::Tangent, 4, bgfx::AttribType::Uint8, true)
			.add(bgfx::Attrib::Bitangent, 4, bgfx::AttribType::Uint8, true)
		.end();
	assert(s_staticMeshVertexLayout.getStride() == sizeof(StaticMeshVertex));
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

// Get texture bound to a named effect parameter
static bgfx::TextureHandle GetEffectTexture(const eqg::Material& material, std::string_view name, bgfx::TextureHandle fallback)
{
	const eqg::STextureSet* textureSet = material.GetTextureSet();
	if (!textureSet || textureSet->textures.empty())
		return fallback;

	const eqg::STexture& texture = textureSet->textures[textureSet->currentFrame];

	for (const eqg::SFXParameter& param : material.GetEffectParams())
	{
		if (param.type != eqg::FXParameterType_Texture || param.name != name || param.index >= std::size(texture.textures))
			continue;

		if (MGBitmap* bitmap = static_cast<MGBitmap*>(texture.textures[param.index].get()))
		{
			if (auto handle = bitmap->GetTextureHandle(); bgfx::isValid(handle))
				return handle;
		}
		break;
	}

	return fallback;
}

// Get float value bound to a named effect parameter
static float GetEffectFloat(const eqg::Material& material, std::string_view name, float fallback)
{
	for (const eqg::SFXParameter& param : material.GetEffectParams())
	{
		if (param.type == eqg::FXParameterType_Float && param.name == name)
			return param.f_value;
	}

	return fallback;
}

static glm::vec4 GetEffectColor(const eqg::Material& material, std::string_view name, const glm::vec4& fallback)
{
	for (const auto& param : material.GetEffectParams())
	{
		if (param.type == eqg::FXParameterType_Color && param.name == name)
		{
			uint32_t c = param.n_value;
			return glm::vec4((c >> 16) & 255, (c >> 8) & 255, c & 255, c >> 24) / 255.0f;
		}
	}

	return fallback;
}

// The lighting family selects which lights use the normal map in the fragment
// shader. The vertex shader handles the remaining lights using the mesh normal.
// BindMaterial sends this value in u_material[1].w. Keep the numbers in sync
// with staticmesh.sh, which uses range comparisons to select the lights.
enum class LightingFamily
{
	CB    = 0, // Directional light only
	CBS   = 1, // Directional light and primary point light
	MPL   = 2, // Primary point light only, with surface-tinted highlights
	Water = 3, // Primary point light only, with animated normals and Fresnel reflection
};

static bool UsesNormalMapping(eqg::EMaterialType type)
{
	using namespace eqg;

	switch (type)
	{
	case MaterialType_OpaqueFull_2UV:
	case MaterialType_OpaqueSB:
	case MaterialType_OpaqueBump:
	case MaterialType_OpaqueCB1:
	case MaterialType_ChromaCB1:
	case MaterialType_OpaqueCBS1:
	case MaterialType_OpaqueCBSG1:
	case MaterialType_OpaqueCBSGE1:
	case MaterialType_AlphaWater:
		return true;
	default:
		return false;
	}
}

bool RenderBatchManager::BindMaterial(bgfx::Encoder* encoder, const eqg::Material& material)
{
	using namespace eqg;

	// The caller uses our return value to select hybrid lighting in staticmesh.
	// Leave other materials on the vertex-lit path without binding extra textures.
	const EMaterialType type = material.GetType();
	if (!UsesNormalMapping(type))
		return false;

	// The caller already bound diffuse at stage 0. Keep missing maps invalid here
	// so the shader flags reflect which maps exist, even when we bind white below.
	const bgfx::TextureHandle missing = BGFX_INVALID_HANDLE;
	auto normal = GetEffectTexture(material, "e_TextureNormal0", missing);
	auto coverage = GetEffectTexture(material, "e_TextureCoverage0", missing);
	auto environment = GetEffectTexture(material, "e_TextureEnvironment0", missing);
	encoder->setTexture(1, m_texNormal, bgfx::isValid(normal) ? normal : m_whiteTexture);
	encoder->setTexture(2, m_texCoverage, bgfx::isValid(coverage) ? coverage : m_whiteTexture);
	encoder->setTexture(3, m_texEnvironment, bgfx::isValid(environment) ? environment : m_whiteTexture);

	// Full 2UV uses the second UV set for coverage and tint alpha for specular.
	// Glow materials store emission in the normal map's blue channel instead of Z.
	const bool full = type == MaterialType_OpaqueFull_2UV;
	const bool glow = type == MaterialType_OpaqueCBSG1 || type == MaterialType_OpaqueCBSGE1;
	const bool water = type == MaterialType_AlphaWater;

	// Select the lighting split by effect, even if a texture failed to load.
	const bool cb = type == MaterialType_OpaqueCB1 || type == MaterialType_ChromaCB1;
	const bool mpl = full || type == MaterialType_OpaqueBump || type == MaterialType_OpaqueSB;
	const LightingFamily family = water ? LightingFamily::Water
		: mpl ? LightingFamily::MPL
		: cb ? LightingFamily::CB
		: LightingFamily::CBS;

	// Keep these rows in sync with u_material in shaders/staticmesh/staticmesh.sh.
	// The first three hold map flags, shading parameters and the camera position.
	glm::vec4 params[8];
	params[0] = glm::vec4(bgfx::isValid(normal), bgfx::isValid(coverage), full, glow);
	params[1] = glm::vec4(GetEffectFloat(material, "e_fShininess0", 0.0f),
		GetEffectFloat(material, "e_fCoverageScale0", 1.0f),
		bgfx::isValid(environment) ? GetEffectFloat(material, "e_fEnvMapStrength0", 1.0f) : 0.0f, static_cast<float>(family));
	params[2] = glm::vec4(g_render->GetCameraPosition(), 0.0f);

	if (water)
	{
		// Match the client's 100-second scroll cycle. Both normal samples use
		// the same clock but have independent UV velocities in params[3].
		const uint32_t worldMillis = world_clock::now().time_since_epoch().count();
		params[2].w = static_cast<float>(worldMillis % 100000) * 0.001f;
		params[3] = glm::vec4(GetEffectFloat(material, "e_fSlide1X", 0.02f), GetEffectFloat(material, "e_fSlide1Y", 0.02f),
			GetEffectFloat(material, "e_fSlide2X", 0.03f), GetEffectFloat(material, "e_fSlide2Y", 0.03f));

		// The client only substitutes a sky cube for an environment texture parameter.
		// Guild Hall supplies reflection strength and tint but no environment sampler input.
		const auto& effects = material.GetEffectParams();
		const bool hasEnvironment = std::any_of(effects.begin(), effects.end(), [](const SFXParameter& param) {
			return param.type == FXParameterType_Texture && param.name.starts_with("e_TextureEnvironment");
		});
		params[4] = glm::vec4(GetEffectFloat(material, "e_fFresnelBias", 0.25f), GetEffectFloat(material, "e_fFresnelPower", 8.0f),
			hasEnvironment ? GetEffectFloat(material, "e_fReflectionAmount", 0.7f) : 0.0f, GetEffectFloat(material, "e_fUVScale", 1.0f));
		params[5] = GetEffectColor(material, "e_fWaterColor1", glm::vec4(0.0f, 0.04f, 0.11f, 1.0f));
		params[6] = GetEffectColor(material, "e_fWaterColor2", glm::vec4(0.0f, 0.23f, 0.17f, 1.0f));
		params[7] = GetEffectColor(material, "e_fReflectionColor", glm::vec4(1.0f));
	}

	// Only water.sh reads rows 3 through 7, so skip their upload for other draws.
	encoder->setUniform(m_uMaterial, params, water ? 8 : 3);
	return true;
}

RenderBatchManager::RenderBatchManager(ZoneRenderManager* renderManager)
{
	m_renderManager = renderManager;

	// Load shader program
	m_program = g_resourceMgr->GetProgramHandle(ShaderProgram::StaticMesh);
	m_uMaterial = bgfx::createUniform("u_material", bgfx::UniformType::Vec4, 8);
	m_texNormal = bgfx::createUniform("s_texNormal", bgfx::UniformType::Sampler);
	m_texCoverage = bgfx::createUniform("s_texCoverage", bgfx::UniformType::Sampler);
	m_texEnvironment = bgfx::createUniform("s_texEnvironment", bgfx::UniformType::Sampler);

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

	m_terrainProgram = g_resourceMgr->GetProgramHandle(ShaderProgram::Terrain);
	m_regionTerrainProgram = g_resourceMgr->GetProgramHandle(ShaderProgram::RegionTerrain);
	m_detailPaletteProgram = g_resourceMgr->GetProgramHandle(ShaderProgram::DetailPalette);
	m_texDetailMaskSampler = bgfx::createUniform("s_texDetailMask", bgfx::UniformType::Sampler);
	m_texDetailSamplers[0] = bgfx::createUniform("s_texDetail0", bgfx::UniformType::Sampler);
	m_texDetailSamplers[1] = bgfx::createUniform("s_texDetail1", bgfx::UniformType::Sampler);
	m_texDetailSamplers[2] = bgfx::createUniform("s_texDetail2", bgfx::UniformType::Sampler);
	m_uAtlasUV = bgfx::createUniform("u_atlasUV", bgfx::UniformType::Vec4);
	m_uDetailScale = bgfx::createUniform("u_detailScale", bgfx::UniformType::Vec4);

	// Initialize vertex layouts
	StaticMeshVertex::Init();
}

RenderBatchManager::~RenderBatchManager()
{
	bgfx::destroy(m_uMaterial);
	bgfx::destroy(m_texNormal);
	bgfx::destroy(m_texCoverage);
	bgfx::destroy(m_texEnvironment);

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

	for (bgfx::UniformHandle* handle : { &m_texDetailMaskSampler, &m_texDetailSamplers[0], &m_texDetailSamplers[1], &m_texDetailSamplers[2], &m_uDetailScale, &m_uAtlasUV })
	{
		if (bgfx::isValid(*handle))
		{
			bgfx::destroy(*handle);
			*handle = BGFX_INVALID_HANDLE;
		}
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

bool RenderBatchManager::RenderMaterialBatch(const glm::mat4& worldMtx, const MaterialBatch& batch, bgfx::VertexBufferHandle vertexBuffer, bgfx::IndexBufferHandle indexBuffer)
{
	if (batch.indexCount == 0)
		return false;

	// Invisible surfaces only draw as an overlay when enabled. the shader would discard them anyway.
	bool isInvisible = !batch.material || batch.material->IsTransparent();
	if (isInvisible && !m_renderManager->GetDrawInvisibleWalls())
		return false;

	// Detail palette passes fade with the camera's horizontal manhattan distance to the batch bounds,
	// reaching zero at 600 units and never exceeding 160/255.
	float detailAlpha = 1.0f;
	if (batch.isDetailPass)
	{
		glm::vec3 boundsMin = glm::vec3(worldMtx * glm::vec4(batch.boundsMin, 1.0f));
		glm::vec3 boundsMax = glm::vec3(worldMtx * glm::vec4(batch.boundsMax, 1.0f));
		glm::vec3 camera = g_render->GetCameraPosition();

		float dx = std::max({ 0.0f, boundsMin.x - camera.x, camera.x - boundsMax.x });
		float dz = std::max({ 0.0f, boundsMin.z - camera.z, camera.z - boundsMax.z });
		detailAlpha = std::min(1.0f - (dx + dz) / 600.0f, 160.0f / 255.0f);
		if (detailAlpha <= 0.0f)
			return false;
	}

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

			eqg::STexture* texture = &textureSet->textures[textureSet->currentFrame];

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

	encoder->setTexture(0, m_texColorSampler, hasTexture ? texHandle : m_whiteTexture);

	// EQG region terrain has two detail maps weighted by the second uv set and modulated by a
	// coverage map.
	bool isRegionTerrain = batch.material && batch.material->GetType() == eqg::MaterialType_OpaqueTerrain;
	if (isRegionTerrain)
	{
		encoder->setTexture(1, m_texDetailMaskSampler, GetEffectTexture(*batch.material, "e_TextureCoverage", m_whiteTexture));
		encoder->setTexture(2, m_texDetailSamplers[0], GetEffectTexture(*batch.material, "e_TextureDetail1", m_whiteTexture));
		encoder->setTexture(3, m_texDetailSamplers[1], GetEffectTexture(*batch.material, "e_TextureDetail2", m_whiteTexture));

		glm::vec4 detailScale(GetEffectFloat(*batch.material, "e_fCoverageScale", 0.1f), 0.0f, 0.0f, 0.0f);
		encoder->setUniform(m_uDetailScale, glm::value_ptr(detailScale));
	}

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

	const bool useMaterial = batch.material && hasTexture && !isTransparent && !batch.isDetailPass
		&& !isRegionTerrain && BindMaterial(encoder, *batch.material);
	glm::vec4 uTextureFlags(
		hasTexture ? 1.0f : 0.0f,
		showInvisible ? 1.0f : 0.0f,
		isTransparent ? 1.0f : 0.0f,
		useMaterial ? 1.0f : 0.0f
	);

	// Unlit invisible walls: no vertex colors and zeroed lights make CalculateShading() return exactly 1.0.
	bool unlit = isTransparent && m_renderManager->GetInvisibleWallsUnlit();
	static const glm::vec4 s_zero(0.0f);

	// Set the vertex colors uniform value
	glm::vec4 uShadingMode(
		// Invisible surfaces are untextured - without vertex colors they would shade to flat white.
		!unlit && useVertexColors ? 1.0f : 0.0f,  // 1.0 = modulate by vertex color, 0.0 = modulate by 1.0f
		// Invisible (RM_FILL_TRANSPARENT) surfaces have no real alpha - show them as a translucent overlay.
		isTransparent ? m_renderManager->GetInvisibleWallAlpha() : batch.isDetailPass ? detailAlpha : batch.material ? static_cast<float>(batch.material->m_alpha) / 255.0f : 1.0f,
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

	if (batch.isDetailPass)
	{
		// Blended over the base terrain on the same geometry; per-vertex weight comes from the vertex alpha.
		encoder->setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_BLEND_ALPHA
			| BGFX_STATE_DEPTH_TEST_LEQUAL | BGFX_STATE_CULL_CW);
		encoder->submit(View_Default, m_detailPaletteProgram);
		return true;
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
		return true;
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
		encoder->submit(View_Default, isRegionTerrain ? m_regionTerrainProgram : m_program);
	}
	return true;
}

void RenderBatchManager::RenderTerrainTile(const MGTerrainTile& tile, const TerrainBuffers& buffers)
{
	if (tile.GetIndexCount() == 0)
		return;

	const glm::mat4 identity(1.0f);
	const glm::vec4 shadingMode(
		m_renderManager->GetUseVertexColors() ? 1.0f : 0.0f,
		1.0f,
		m_renderManager->GetUseVertexTints() ? 1.0f : 0.0f,
		0.0f);  // terrain doesn't use point lights
	const glm::vec4 specialAmbient = m_renderManager->GetConstantAmbientColor();

	// Tiles without ecosystems still draw once, untextured.
	static const MGTerrainTileLayer s_untextured;
	const auto& layers = tile.GetLayers();
	const size_t passCount = std::max<size_t>(layers.size(), 1);

	bgfx::Encoder* encoder = bgfx::begin();

	for (size_t pass = 0; pass < passCount; ++pass)
	{
		const MGTerrainTileLayer& layer = layers.empty() ? s_untextured : layers[pass];

		encoder->setTransform(glm::value_ptr(identity));
		encoder->setUniform(m_uNormalMatrix, glm::value_ptr(identity));
		encoder->setUniform(m_uShadingMode, glm::value_ptr(shadingMode));
		encoder->setUniform(m_uGlobalAmbient, glm::value_ptr(g_globalAmbient));
		encoder->setUniform(m_uSpecialAmbient, glm::value_ptr(specialAmbient));
		encoder->setUniform(m_uDirectionalLightColor, glm::value_ptr(g_directionalLightColor));
		encoder->setUniform(m_uDirectionalLightBounceColor, glm::value_ptr(g_directionalLightBounceColor));
		encoder->setUniform(m_uDirectionalLightNormal, glm::value_ptr(g_directionalLightNormal));

		glm::vec4 detailScale(layer.detailRepeat[0], layer.detailRepeat[1], layer.detailRepeat[2],
			static_cast<float>(layer.numDetailMaps));
		encoder->setUniform(m_uDetailScale, glm::value_ptr(detailScale));

		auto valid = [this](bgfx::TextureHandle handle) { return bgfx::isValid(handle) ? handle : m_whiteTexture; };

		encoder->setUniform(m_uAtlasUV, glm::value_ptr(layer.atlasUV));
		const auto* page = layers.empty() ? nullptr : &buffers.pages[layer.page];
		encoder->setTexture(0, m_texColorSampler, page ? page->color : m_whiteTexture);
		encoder->setTexture(1, m_texDetailMaskSampler, page ? page->mask : m_whiteTexture);
		for (uint32_t d = 0; d < 3; ++d)
		{
			// Unused detail slots have a zero mask weight, so any texture works.
			bgfx::TextureHandle detail = d < layer.numDetailMaps
				? static_cast<MGBitmap*>(layer.detailMaps[d].get())->GetTextureHandle() : m_whiteTexture;
			encoder->setTexture(static_cast<uint8_t>(2 + d), m_texDetailSamplers[d], valid(detail));
		}

		encoder->setVertexBuffer(0, buffers.vertices, tile.GetVertexOffset(), buffers.verticesPerTile);
		encoder->setIndexBuffer(buffers.indices, tile.GetIndexOffset(), tile.GetIndexCount());

		// Same geometry each pass: later ecosystems blend over the first with LEQUAL depth.
		uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_CULL_CW;
		state |= pass == 0
			? BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS
			: BGFX_STATE_BLEND_ALPHA | BGFX_STATE_DEPTH_TEST_LEQUAL;
		encoder->setState(state);
		encoder->submit(View_Default, m_terrainProgram);
	}
}
