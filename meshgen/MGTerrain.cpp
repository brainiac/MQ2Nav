//
// MGTerrain.cpp
//

#include "pch.h"
#include "meshgen/MGTerrain.h"

#include "eqglib/eqg_material.h"
#include "mq/base/Color.h"

#include "spdlog/spdlog.h"

#include <map>

MGTerrain::MGTerrain()
{
}

MGTerrain::~MGTerrain()
{
	DestroyGPUBuffers();
}

bool MGTerrain::BuildGPUBuffers()
{
	if (m_gpuBuffersBuilt)
		return true;

	m_gpuBuffersBuilt = true;

	if (m_vertices.empty() || m_faces.empty())
	{
		//SPDLOG_DEBUG("MGTerrain::BuildGPUBuffers: Empty geometry");
		return false;
	}

	// Build vertex buffer
	std::vector<StaticMeshVertex> vertices;
	vertices.resize(m_vertices.size());

	for (size_t i = 0; i < m_vertices.size(); ++i)
	{
		StaticMeshVertex& v = vertices[i];
		v.position = m_vertices[i];
		v.normal = m_normals[i];
		v.uv = m_uvs[i];
		if (i < m_uvs2.size())
			v.uv2 = m_uvs2[i];

		// This needs to be updated with inputs from material and global ambient
		v.colorDiffuse = mq::MQColor(m_rgbColors[i]).ToABGR();
	}

	struct FacesByMaterial
	{
		eqg::Material* material = nullptr;
		std::vector<uint32_t> faces;
		glm::vec3 boundsMin{ FLT_MAX };
		glm::vec3 boundsMax{ -FLT_MAX };
	};

	const uint32_t numMaterials = m_materialPalette->GetNumMaterials();

	// Alpha-blended/additive faces are batched per WLD region so they can be
	// distance-sorted; everything else is batched per material across the whole zone.
	auto needsSorting = [](const eqg::Material* material)
	{
		return material && !material->IsTransparent() && (material->IsAlphaBlend() || material->IsAdditiveAlpha());
	};

	// key: material index, region
	std::map<std::pair<uint32_t, uint32_t>, FacesByMaterial> facesByMaterial;

	size_t region = 0;
	for (uint32_t faceIndex = 0; faceIndex < static_cast<uint32_t>(m_faces.size()); ++faceIndex)
	{
		while (region + 1 < m_wldRegionFaceStarts.size() && faceIndex >= m_wldRegionFaceStarts[region + 1])
			++region;

		const eqg::SFace& face = m_faces[faceIndex];
		uint32_t materialIndex = face.materialIndex == 0xffff ? numMaterials : face.materialIndex;
		eqg::Material* material = materialIndex < numMaterials ? m_materialPalette->GetMaterial(materialIndex) : nullptr;

		FacesByMaterial& group = facesByMaterial[{ materialIndex, needsSorting(material) ? static_cast<uint32_t>(region) : UINT32_MAX }];
		group.material = material;

		for (int i = 0; i < 3; ++i)
		{
			group.faces.push_back(face.indices[i]);
			if (face.indices[i] < m_vertices.size())
			{
				group.boundsMin = glm::min(group.boundsMin, m_vertices[face.indices[i]]);
				group.boundsMax = glm::max(group.boundsMax, m_vertices[face.indices[i]]);
			}
		}
	}

	// Build index buffer in material order and create batches
	std::vector<uint32_t> indices;
	indices.reserve(m_faces.size() * 3);

	std::vector<MaterialBatch> materialBatches;
	materialBatches.reserve(facesByMaterial.size());

	for (auto& [key, materialFaces] : facesByMaterial)
	{
		MaterialBatch batch;
		batch.startIndex = static_cast<uint32_t>(indices.size());
		batch.indexCount = static_cast<uint32_t>(materialFaces.faces.size());
		batch.center = (materialFaces.boundsMin + materialFaces.boundsMax) * 0.5f;
		batch.material = materialFaces.material;
		if (batch.material)
		{
			batch.isAlphaBlend = materialFaces.material->IsAlphaBlend()
				|| materialFaces.material->IsAdditiveAlpha();
		}

		indices.insert(indices.end(), materialFaces.faces.begin(), materialFaces.faces.end());
		materialBatches.push_back(batch);
	}

	// draw alpha blended batches after everything else.
	std::sort(materialBatches.begin(), materialBatches.end(),
		[&](const auto& a, const auto& b) { return a.isAlphaBlend < b.isAlphaBlend; });

	// Create bgfx buffers
	m_vertexBuffer = bgfx::createVertexBuffer(
		bgfx::copy(vertices.data(), static_cast<uint32_t>(vertices.size() * sizeof(StaticMeshVertex))),
		StaticMeshVertex::GetLayout());

	m_indexBuffer = bgfx::createIndexBuffer(
		bgfx::copy(indices.data(), static_cast<uint32_t>(indices.size() * sizeof(uint32_t))),
		BGFX_BUFFER_INDEX32);

	m_materialBatches = std::move(materialBatches);
	m_indexCount = static_cast<uint32_t>(indices.size());
	m_gpuBuffersBuilt = true;

	SPDLOG_INFO("MGTerrain::BuildGPUBuffers: Built buffers ({} verts, {} indices, {} batches)",
		vertices.size(), indices.size(), m_materialBatches.size());

	return true;
}

void MGTerrain::DestroyGPUBuffers()
{
	if (bgfx::isValid(m_vertexBuffer))
	{
		bgfx::destroy(m_vertexBuffer);
		m_vertexBuffer = BGFX_INVALID_HANDLE;
	}

	if (bgfx::isValid(m_indexBuffer))
	{
		bgfx::destroy(m_indexBuffer);
		m_indexBuffer = BGFX_INVALID_HANDLE;
	}

	m_indexCount = 0;
	m_gpuBuffersBuilt = false;
}

