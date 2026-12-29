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
// later ones are alpha blended over it using the color texture's alpha.
struct MGTerrainTileLayer
{
	std::vector<uint8_t> colorData;       // TextureSize^2 RGBA8: rgb = ecosystem color, a = coverage
	std::vector<uint8_t> detailMaskData;  // TextureSize^2 RGBA8: rgb = weights of detail maps 0..2
	std::array<std::shared_ptr<eqg::Bitmap>, 3> detailMaps;
	std::array<float, 3> detailRepeat{ 1.0f, 1.0f, 1.0f };
	uint32_t numDetailMaps = 0;

	uint32_t page = 0;
	glm::vec4 atlasUV{ 1, 1, 0, 0 }; // scale.xy, offset.zw
};

struct TerrainTileVertex
{
	glm::vec3 position;
	glm::vec3 normal;
	glm::vec2 uv;            // tile-relative, inset by half a texel of the tile textures
	glm::vec2 detailUv;      // 0..1 across the tile, scaled by detail repeat in the shader
	uint32_t  colorDiffuse;  // ABGR baked lighting
	uint32_t  colorTint;     // ABGR vertex color

	static bgfx::VertexLayout& GetLayout();
};

class MGTerrainTile
{
public:
	MGTerrainTile(eqg::TerrainSystem* terrainSystem, eqg::TerrainTile* tile);

	uint32_t GetVertexOffset() const { return m_vertexOffset; }
	uint32_t GetIndexOffset() const { return m_indexOffset; }
	uint32_t GetIndexCount() const { return m_indexCount; }

	// Get tile info
	eqg::TerrainTile* GetTile() const { return m_tile; }
	eqg::TerrainSystem* GetTerrainSystem() const { return m_terrainSystem; }
	const glm::vec3& GetPosition() const;

	void SetLayers(std::vector<MGTerrainTileLayer> layers) { m_layers = std::move(layers); }
	const std::vector<MGTerrainTileLayer>& GetLayers() const { return m_layers; }

	bool IntersectsFrustum(const std::array<glm::vec4, 6>& planes) const;

private:
	eqg::TerrainSystem* m_terrainSystem = nullptr;
	eqg::TerrainTile* m_tile = nullptr;

	friend class TerrainBuffers;
	void BuildVertices(TerrainTileVertex* vertices, uint32_t textureSize);
	glm::vec3 m_boundsMin, m_boundsMax;
	void AppendIndices(std::vector<uint16_t>& indices) const;
	uint32_t m_vertexOffset = 0;
	uint32_t m_indexOffset = 0;
	uint32_t m_indexCount = 0;
	std::vector<MGTerrainTileLayer> m_layers;
};

using MGTerrainTilePtr = std::shared_ptr<MGTerrainTile>;

class TerrainBuffers
{
public:
	TerrainBuffers() = default;
	TerrainBuffers(const TerrainBuffers&) = delete;
	TerrainBuffers& operator=(const TerrainBuffers&) = delete;
	~TerrainBuffers();

	bool Build(const std::vector<MGTerrainTilePtr>& tiles, uint32_t size);

	struct Page
	{
		bgfx::TextureHandle color = BGFX_INVALID_HANDLE;
		bgfx::TextureHandle mask = BGFX_INVALID_HANDLE;
	};
	std::vector<Page> pages;
	bgfx::VertexBufferHandle vertices = BGFX_INVALID_HANDLE;
	bgfx::IndexBufferHandle indices = BGFX_INVALID_HANDLE;
	uint32_t tileCount = 0, verticesPerTile = 0, indexCount = 0;
	uint32_t layerCount = 0, columns = 0, rows = 0, textureSize = 0;
};

// Builds the ecosystem color and detail-mask textures for every tile of EQG terrain.
void GenerateTerrainTileLayers(
	eqg::ResourceManager* resourceMgr,
	eqg::TerrainSystem* terrainSystem,
	const std::vector<MGTerrainTilePtr>& tiles, int textureSize);

// Terrain-space vertex normal from the height field, continuing across tile borders.
glm::vec3 GetTerrainVertexNormal(
	const eqg::TerrainSystem* terrainSystem,
	const eqg::TerrainTile* tile,
	int x, int y);
