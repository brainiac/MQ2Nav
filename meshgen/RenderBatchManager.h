//
// RenderBatchManager.h
//

#pragma once
#include "glm/vec2.hpp"
#include "glm/vec3.hpp"
#include "glm/vec4.hpp"

#include <cstdint>

class ZoneRenderManager;
class MGTerrainTile;
class TerrainBuffers;
struct MaterialBatch;

namespace bgfx
{
	struct VertexLayout;
}

namespace eqg
{
	class Material;
}

static constexpr int MAX_POINT_LIGHTS = 3;

// Material batch for rendering
struct MaterialBatch
{
	eqg::Material* material = nullptr;  // Material for this batch
	uint32_t startIndex = 0;            // Start index in index buffer
	uint32_t indexCount = 0;            // Number of indices in this batch
	glm::vec3 center{};                 // Model-space bounds center

	bool isAlphaBlend = false;
	bool isTint = false;

	bool isDetailPass = false;
	glm::vec3 boundsMin{};
	glm::vec3 boundsMax{};
};

// Vertex format for static mesh rendering
struct StaticMeshVertex
{
	glm::vec3 position;
	glm::vec3 normal;
	glm::vec2 uv;
	uint32_t  colorDiffuse;  // ABGR
	uint32_t  colorTint = 0xffffffff;
	glm::vec2 uv2{ 0.0f };
	uint32_t  tangent = 0;
	uint32_t  binormal = 0;

	void SetTangents(const glm::vec3& tangentDir, const glm::vec3& binormalDir);

	static void Init();
	static bgfx::VertexLayout& GetLayout();
};

struct ActivePointLights
{
	glm::vec4 posRadius[MAX_POINT_LIGHTS];        // xyz = world position, w = radius
	glm::vec4 color[MAX_POINT_LIGHTS];            // rgb = color
};

class RenderBatchManager
{
public:
	RenderBatchManager(ZoneRenderManager* renderManager);
	~RenderBatchManager();

	bool RenderMaterialBatch(const glm::mat4& worldMtx, const MaterialBatch& batch,
		bgfx::VertexBufferHandle vertexBuffer, bgfx::IndexBufferHandle indexBuffer);

	// Draws an EQG terrain tile: one pass per ecosystem, the first opaque and the rest alpha blended over it.
	void RenderTerrainTile(const MGTerrainTile& tile, const TerrainBuffers& buffers);

	void SetActivePointLights(const ActivePointLights* lights);

	bgfx::ProgramHandle GetProgram() const { return m_program; }
	bool IsValid() const { return bgfx::isValid(m_program); }

private:
	bool BindMaterial(bgfx::Encoder* encoder, const eqg::Material& material);

	ZoneRenderManager* m_renderManager = nullptr;

	bgfx::ProgramHandle m_program = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_uMaterial = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_texNormal = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_texCoverage = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_texEnvironment = BGFX_INVALID_HANDLE;

	bgfx::UniformHandle m_uShadingMode = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_texColorSampler = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_uTextureFlags = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_uGlobalAmbient = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_uSpecialAmbient = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_uDirectionalLightColor = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_uDirectionalLightBounceColor = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_uDirectionalLightNormal = BGFX_INVALID_HANDLE;
	bgfx::TextureHandle m_whiteTexture = BGFX_INVALID_HANDLE;

	// terrain
	bgfx::ProgramHandle m_regionTerrainProgram = BGFX_INVALID_HANDLE;
	bgfx::ProgramHandle m_detailPaletteProgram = BGFX_INVALID_HANDLE;
	bgfx::ProgramHandle m_terrainProgram = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_texDetailMaskSampler = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_texDetailSamplers[3] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
	bgfx::UniformHandle m_uAtlasUV = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_uDetailScale = BGFX_INVALID_HANDLE;

	// Point light uniforms
	bgfx::UniformHandle m_uPointLightPosRadius = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_uPointLightColor = BGFX_INVALID_HANDLE;

	// Normal matrix (world inverse transpose)
	bgfx::UniformHandle m_uNormalMatrix = BGFX_INVALID_HANDLE;

	// Current active point lights (set per-model before rendering)
	ActivePointLights m_activePointLights;
};
