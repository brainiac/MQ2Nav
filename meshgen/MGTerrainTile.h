//
// MGTerrainTile.h
//

#pragma once

#include "bgfx/bgfx.h"
#include "glm/glm.hpp"

#include <array>
#include <memory>
#include <vector>

namespace eqg
{
	class Bitmap;
	class ResourceManager;
	class TerrainTile;
	class TerrainSystem;
}

// One ecosystem pass over a terrain tile. The first layer of a tile is drawn opaque,
// later ones are alpha blended over it using the colour texture's alpha.
struct MGTerrainTileLayer
{
	std::vector<uint8_t> colorData;       // TextureSize^2 RGBA8: rgb = ecosystem colour, a = coverage
	std::vector<uint8_t> detailMaskData;  // TextureSize^2 RGBA8: rgb = weights of detail maps 0..2
	std::array<std::shared_ptr<eqg::Bitmap>, 3> detailMaps;
	std::array<float, 3> detailRepeat{ 1.0f, 1.0f, 1.0f };
	uint32_t numDetailMaps = 0;

	bgfx::TextureHandle colorTexture = BGFX_INVALID_HANDLE;
	bgfx::TextureHandle detailMaskTexture = BGFX_INVALID_HANDLE;
};

struct TerrainTileVertex
{
	glm::vec3 position;
	glm::vec3 normal;
	glm::vec2 uv;            // tile-relative, inset by half a texel of the tile textures
	glm::vec2 detailUv;      // 0..1 across the tile, scaled by detail repeat in the shader
	uint32_t  colorDiffuse;  // ABGR baked lighting
	uint32_t  colorTint;     // ABGR vertex colour

	static bgfx::VertexLayout& GetLayout();
};

class MGTerrainTile
{
public:
	static constexpr int TextureSize = 32;

	MGTerrainTile(eqg::TerrainSystem* terrainSystem, eqg::TerrainTile* tile);
	~MGTerrainTile();

	bool BuildGPUBuffers();
	void DestroyGPUBuffers();

	bool HasGPUBuffers() const { return m_gpuBuffersBuilt; }

	bgfx::VertexBufferHandle GetVertexBuffer() const { return m_vertexBuffer; }
	bgfx::IndexBufferHandle GetIndexBuffer() const { return m_indexBuffer; }
	uint32_t GetIndexCount() const { return m_indexCount; }

	// Get tile info
	eqg::TerrainTile* GetTile() const { return m_tile; }
	eqg::TerrainSystem* GetTerrainSystem() const { return m_terrainSystem; }
	const glm::vec3& GetPosition() const;

	void SetLayers(std::vector<MGTerrainTileLayer> layers) { m_layers = std::move(layers); }
	const std::vector<MGTerrainTileLayer>& GetLayers() const { return m_layers; }

private:
	eqg::TerrainSystem* m_terrainSystem = nullptr;
	eqg::TerrainTile* m_tile = nullptr;

	bgfx::VertexBufferHandle m_vertexBuffer = BGFX_INVALID_HANDLE;
	bgfx::IndexBufferHandle m_indexBuffer = BGFX_INVALID_HANDLE;
	uint32_t m_indexCount = 0;
	bool m_gpuBuffersBuilt = false;
	std::vector<MGTerrainTileLayer> m_layers;
};

using MGTerrainTilePtr = std::shared_ptr<MGTerrainTile>;

// Builds the ecosystem colour and detail-mask textures for every tile of EQG terrain.
void GenerateTerrainTileLayers(
	eqg::ResourceManager* resourceMgr,
	eqg::TerrainSystem* terrainSystem,
	const std::vector<MGTerrainTilePtr>& tiles);

// Terrain-space (EQ, Z-up) vertex normal from the height field, continuing across tile borders.
glm::vec3 GetTerrainVertexNormal(
	const eqg::TerrainSystem* terrainSystem,
	const eqg::TerrainTile* tile,
	int x, int y);
