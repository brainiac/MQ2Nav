//
// MGSimpleModel.cpp
//

#include "pch.h"
#include "MGSimpleModel.h"

#include "eqglib/eqg_material.h"
#include "mq/base/Color.h"

#include "spdlog/spdlog.h"

#include <map>

MGSimpleModelDefinition::MGSimpleModelDefinition()
{
}

MGSimpleModelDefinition::~MGSimpleModelDefinition()
{
}

struct MaterialNode
{
	uint32_t materialIndex;
	std::vector<eqg::SFace*> faces;
	std::vector<int> vertexRemap;
	uint32_t numVerts = 0;
};

void MGSimpleModelDefinition::CreateBuffers()
{
	if (m_vertices.empty() || m_faces.empty())
	{
		return;
	}

	std::unordered_map<uint32_t, MaterialNode> materialNodes;

	for (size_t nFace = 0; nFace < m_faces.size(); ++nFace)
	{
		eqg::SFace& face = m_faces[nFace];

		auto [iter, inserted] = materialNodes.try_emplace(face.materialIndex);
		MaterialNode* matNode = &iter->second;
		if (inserted)
		{
			matNode->materialIndex = face.materialIndex;
			matNode->vertexRemap = std::vector<int>(m_vertices.size(), -1);
		}

		matNode->faces.push_back(&face);

		for (int i = 0; i < 3; ++i)
		{
			int index = face.indices[i];

			if (matNode->vertexRemap[index] == -1)
			{
				matNode->vertexRemap[index] = matNode->numVerts++;
			}
		}
	}

	for (auto& [matIndex, matNode] : materialNodes)
	{
		if (matIndex == 0xffff || matIndex == 0xffffffff)
			continue;

		eqg::Material* material = m_materialPalette->GetMaterial(matIndex);
		if (!material)
			continue;

		eqg::STextureSet* textureSet = material->GetTextureSet();
		bool twoSided = material->IsTwoSided();
		eqg::EMaterialType matType = material->GetType();
		eqg::ERenderMaterial renderMat = static_cast<eqg::ERenderMaterial>(material->GetRenderMaterial());
		bool hasBumpMap = material->HasBumpMap();
		bool hasVertexTint = material->HasVertexTint();
		bool has2UV = false;

		switch (material->GetType())
		{
		case eqg::MaterialType_OpaqueC1_2UV:
		case eqg::MaterialType_OpaqueCB1_2UV:
		case eqg::MaterialType_OpaqueCBSG1_2UV:
		case eqg::MaterialType_OpaqueBlend:
		case eqg::MaterialType_OpaqueBlendNoBump:
		case eqg::MaterialType_OpaqueFull_2UV:
		case eqg::MaterialType_OpaqueBump_2UV:
		case eqg::MaterialType_OpaqueSB_2UV:
		case eqg::MaterialType_OpaqueGB_2UV:
		case eqg::MaterialType_OpaqueRB_2UV:
			has2UV = true;
			break;

		case eqg::MaterialType_Normal:
			if (material->IsTransparent())
				continue;

		default: break;
		}


	}

	std::vector<StaticMeshVertex> vertices;
	std::vector<uint32_t> indices;
	std::vector<MaterialBatch> materialBatches;


	// Build vertex buffer
	vertices.reserve(m_vertices.size());

	bool hasUVs = !m_uvs.empty();
	bool hasNormals = !m_normals.empty();
	bool hasTint = !m_colorTint.empty();

	for (size_t i = 0; i < m_vertices.size(); ++i)
	{
		StaticMeshVertex v;
		v.position = m_vertices[i];
		v.normal = hasNormals ? m_normals[i] : glm::vec3(0.0f, 1.0f, 0.0f);
		v.uv = hasUVs ? m_uvs[i] : glm::vec2(0.0f, 0.0f);

		if (i < m_uv2s.size())
		{
			v.uv2 = m_uv2s[i];
		}

		if (i < m_tangents.size())
		{
			v.SetTangents(m_tangents[i], m_binormals[i]);
		}

		v.colorDiffuse = 0xFF000000;

		if (hasTint)
		{
			v.colorTint = mq::MQColor(m_colorTint[i]).ToABGR();
		}
		else
		{
			v.colorTint = 0xFFFFFFFF;
		}

		vertices.push_back(v);
	}

	// Group faces by material index for batched rendering
	std::map<int16_t, std::vector<uint32_t>> facesByMaterial;
	for (const auto& face : m_faces)
	{
		facesByMaterial[face.materialIndex].push_back(face.indices.x);
		facesByMaterial[face.materialIndex].push_back(face.indices.y);
		facesByMaterial[face.materialIndex].push_back(face.indices.z);
	}

	// Build index buffer in material order and create batches
	indices.reserve(m_faces.size() * 3);

	eqg::MaterialPalette* palette = m_materialPalette.get();

	for (auto& [matIndex, matIndices] : facesByMaterial)
	{
		MaterialBatch batch;
		batch.startIndex = static_cast<uint32_t>(indices.size());
		batch.indexCount = static_cast<uint32_t>(matIndices.size());

		if (palette && matIndex >= 0 && matIndex < static_cast<int16_t>(palette->GetNumMaterials()))
		{
			batch.material = palette->GetMaterial(matIndex);
			if (batch.material)
			{
				batch.isAlphaBlend = batch.material->IsAlphaBlend()
					|| batch.material->IsAdditiveAlpha();
				batch.isTint = batch.material->m_hasVertexTint;
			}
		}

		indices.insert(indices.end(), matIndices.begin(), matIndices.end());
		materialBatches.push_back(batch);
	}

	if (vertices.empty() || indices.empty())
	{
		SPDLOG_DEBUG("StaticMeshData::Build: No valid geometry for '{}'", m_tag);
		return;
	}

	SPDLOG_TRACE("StaticMeshData::Build: Built data for '{}' ({} verts, {} indices, {} batches)",
		m_tag, m_vertices.size(), indices.size(), materialBatches.size());
}

void MGSimpleModelDefinition::DestroyBuffers()
{
}

MGSimpleModel::MGSimpleModel()
{
}

MGSimpleModel::~MGSimpleModel()
{
	DestroyGPUBuffers();
}

bool MGSimpleModel::InitBatchInstances()
{
	return true;
}

bool MGSimpleModel::BuildGPUBuffers()
{
	if (m_gpuBuffersBuilt)
		return true;

	m_gpuBuffersBuilt = true;

	if (!m_definition)
	{
		SPDLOG_WARN("MGSimpleModel::BuildGPUBuffers: No definition set");
		return false;
	}

	const auto& def = m_definition;

	if (def->m_vertices.empty() || def->m_faces.empty())
	{
		//SPDLOG_DEBUG("MGSimpleModel::BuildGPUBuffers: Empty geometry for '{}'", def->m_tag);
		return false;
	}

	// Build vertex buffer
	std::vector<StaticMeshVertex> vertices;
	vertices.reserve(def->m_vertices.size());

	bool hasUVs = !def->m_uvs.empty();
	bool hasNormals = !def->m_normals.empty();
	bool hasTint = !def->m_colorTint.empty();

	for (size_t i = 0; i < def->m_vertices.size(); ++i)
	{
		StaticMeshVertex v;
		v.position = def->m_vertices[i];
		v.normal = hasNormals ? def->m_normals[i] : glm::vec3(0.0f, 1.0f, 0.0f);
		v.uv = hasUVs ? def->m_uvs[i] : glm::vec2(0.0f, 0.0f);

		if (i < def->m_uv2s.size())
		{
			v.uv2 = def->m_uv2s[i];
		}

		if (i < def->m_tangents.size())
		{
			v.SetTangents(def->m_tangents[i], def->m_binormals[i]);
		}

		// Default to full outdoor lighting for vertices without a baked shade factor.
		v.colorDiffuse = 0xFF000000;

		if (hasTint)
		{
			v.colorTint = mq::MQColor(def->m_colorTint[i]).ToABGR();
		}
		else
		{
			v.colorTint = 0xFFFFFFFF;
		}

		vertices.push_back(v);
	}

	// Group faces by material index for batched rendering
	std::map<int16_t, std::vector<uint32_t>> facesByMaterial;
	for (const auto& face : def->m_faces)
	{
		facesByMaterial[face.materialIndex].push_back(face.indices.x);
		facesByMaterial[face.materialIndex].push_back(face.indices.y);
		facesByMaterial[face.materialIndex].push_back(face.indices.z);
	}

	// Build index buffer in material order and create batches
	std::vector<uint32_t> indices;
	indices.reserve(def->m_faces.size() * 3);
	m_materialBatches.clear();

	eqg::MaterialPalette* palette = def->m_materialPalette.get();

	for (auto& [matIndex, matIndices] : facesByMaterial)
	{
		MaterialBatch batch;
		batch.startIndex = static_cast<uint32_t>(indices.size());
		batch.indexCount = static_cast<uint32_t>(matIndices.size());
		
		if (palette && matIndex >= 0 && matIndex < static_cast<int16_t>(palette->GetNumMaterials()))
		{
			batch.material = palette->GetMaterial(matIndex);
			if (batch.material)
			{
				batch.isAlphaBlend = batch.material->IsAlphaBlend()
					|| batch.material->IsAdditiveAlpha();
				batch.isTint = batch.material->m_hasVertexTint;
			}
		}

		// Water uses the instance's baked RGB and sky exposure (alpha), not the model's tint.
		if (batch.material && batch.material->GetType() == eqg::MaterialType_AlphaWater
			&& m_bakedDiffuseLighting.size() == vertices.size())
		{
			for (uint32_t index : matIndices)
			{
				if (index < vertices.size())
					vertices[index].colorDiffuse = mq::MQColor(m_bakedDiffuseLighting[index]).ToABGR();
			}
		}

		indices.insert(indices.end(), matIndices.begin(), matIndices.end());
		m_materialBatches.push_back(batch);
	}

	if (vertices.empty() || indices.empty())
	{
		SPDLOG_DEBUG("MGSimpleModel::BuildGPUBuffers: No valid geometry for '{}'", def->m_tag);
		return false;
	}

	// Create bgfx buffers
	m_vertexBuffer = bgfx::createVertexBuffer(
		bgfx::copy(vertices.data(), static_cast<uint32_t>(vertices.size() * sizeof(StaticMeshVertex))),
		StaticMeshVertex::GetLayout());

	m_indexBuffer = bgfx::createIndexBuffer(
		bgfx::copy(indices.data(), static_cast<uint32_t>(indices.size() * sizeof(uint32_t))),
		BGFX_BUFFER_INDEX32);

	m_indexCount = static_cast<uint32_t>(indices.size());
	m_gpuBuffersBuilt = true;

	SPDLOG_TRACE("MGSimpleModel::BuildGPUBuffers: Built buffers for '{}' ({} verts, {} indices, {} batches)",
		def->m_tag, vertices.size(), indices.size(), m_materialBatches.size());

	return true;
}

void MGSimpleModel::DestroyGPUBuffers()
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

