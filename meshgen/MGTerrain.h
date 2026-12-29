//
// MGTerrain.h
//

#pragma once

#include "meshgen/MGSimpleModel.h"
#include "eqglib/eqg_terrain.h"

#include "bgfx/bgfx.h"

class MGTerrain : public eqg::Terrain
{
public:
	MGTerrain();
	~MGTerrain() override;

	bool BuildGPUBuffers();
	void DestroyGPUBuffers();

	bool HasGPUBuffers() const { return m_gpuBuffersBuilt; }

	bgfx::VertexBufferHandle GetVertexBuffer() const { return m_vertexBuffer; }
	bgfx::IndexBufferHandle GetIndexBuffer() const { return m_indexBuffer; }
	uint32_t GetIndexCount() const { return m_indexCount; }

	const std::vector<MaterialBatch>& GetMaterialBatches() const { return m_materialBatches; }

private:
	void AppendDetailPaletteBatches(
		std::vector<StaticMeshVertex>& vertices,
		std::vector<uint32_t>& indices,
		std::vector<MaterialBatch>& batches) const;

	bgfx::VertexBufferHandle m_vertexBuffer = BGFX_INVALID_HANDLE;
	bgfx::IndexBufferHandle m_indexBuffer = BGFX_INVALID_HANDLE;
	uint32_t m_indexCount = 0;
	bool m_gpuBuffersBuilt = false;
	std::vector<MaterialBatch> m_materialBatches;
};

using MGTerrainPtr = std::shared_ptr<MGTerrain>;

