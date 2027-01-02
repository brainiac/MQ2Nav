//
// MGTerrain.cpp
//

#include "pch.h"
#include "meshgen/MGTerrain.h"

#include "eqglib/eqg_material.h"
#include "mq/base/Color.h"

#include "spdlog/spdlog.h"

MGTerrain::MGTerrain()
{
}

// The detail palette texture is an 8-bit BMP where each pixel picks a detail texture.
struct DetailPaletteImage
{
	const uint8_t* pixels = nullptr;
	int width = 0;
	int height = 0;
	int stride = 0;
};

static DetailPaletteImage ReadDetailPalette(const eqg::DetailPaletteInfo& palette)
{
	const uint8_t* data = reinterpret_cast<const uint8_t*>(palette.paletteData);
	const size_t size = palette.paletteDataSize;

	if (!data || size < 54 || data[0] != 'B' || data[1] != 'M')
		return {};

	uint32_t offBits;
	int32_t width, height;
	uint16_t bitCount;
	memcpy(&offBits, data + 10, sizeof(offBits));
	memcpy(&width, data + 18, sizeof(width));
	memcpy(&height, data + 22, sizeof(height));
	memcpy(&bitCount, data + 28, sizeof(bitCount));

	DetailPaletteImage image;
	image.width = width;
	image.height = std::abs(height);
	image.stride = (width + 3) & ~3;

	if (bitCount != 8 || width <= 0 || image.height == 0
		|| offBits + static_cast<size_t>(image.stride) * image.height > size)
	{
		SPDLOG_WARN("Detail palette {} is not a usable 8-bit bitmap", palette.paletteFileName);
		return {};
	}

	image.pixels = data + offBits;
	return image;
}

static int SampleDetailPalette(const DetailPaletteImage& image, const glm::vec2& uv)
{
	int u = static_cast<int>(uv.x * image.width) % image.width;
	int v = static_cast<int>(uv.y * image.height) % image.height;
	if (u < 0) u += image.width;
	if (v < 0) v += image.height;

	return image.pixels[v * image.stride + u];
}

struct DetailCellKeyHash
{
	size_t operator()(const std::tuple<eqg::Material*, int, int>& key) const noexcept
	{
		uint64_t cell = (static_cast<uint64_t>(static_cast<uint32_t>(std::get<1>(key))) << 32)
			| static_cast<uint32_t>(std::get<2>(key));

		size_t seed = std::hash<eqg::Material*>{}(std::get<0>(key));
		seed ^= std::hash<uint64_t>{}(cell) + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
		return seed;
	}
};

// Draw the base terrain first, then blend each detail texture over it in a separate pass.
// A face is included in a detail pass if any of its vertices use that texture. Other
// vertices contribute zero opacity, allowing the texture to fade across the face.
// Group faces into spatial cells so detail textures can fade out with distance.
void MGTerrain::AppendDetailPaletteBatches(
	std::vector<StaticMeshVertex>& vertices,
	std::vector<uint32_t>& indices,
	std::vector<MaterialBatch>& batches) const
{
	static constexpr float CellSize = 150.0f;   // the client's maximum extent of one detail batch
	static constexpr float UVScale = 18.0f;     // detail uv = base uv * 18 * detail scale

	struct DetailCell
	{
		std::vector<uint32_t> indices;
		glm::vec3 boundsMin{ FLT_MAX };
		glm::vec3 boundsMax{ -FLT_MAX };
	};

	// key: (detail material, cell x, cell z)
	std::unordered_map<std::tuple<eqg::Material*, int, int>, DetailCell, DetailCellKeyHash> cells;
	std::unordered_map<const eqg::DetailPaletteInfo*, DetailPaletteImage> images;

	const uint32_t numMaterials = m_materialPalette->GetNumMaterials();
	const uint32_t baseVertexCount = static_cast<uint32_t>(vertices.size());

	for (const eqg::SFace& face : m_faces)
	{
		if (face.materialIndex >= numMaterials)
			continue;

		const eqg::Material* material = m_materialPalette->GetMaterial(face.materialIndex);
		const eqg::DetailPaletteInfo* palette = material ? material->GetDetailPalette() : nullptr;
		if (!palette || palette->numDetails == 0)
			continue;

		auto [imageIter, inserted] = images.try_emplace(palette);
		if (inserted)
			imageIter->second = ReadDetailPalette(*palette);
	
		const DetailPaletteImage& image = imageIter->second;
		if (!image.pixels)
			continue;

		if (face.indices[0] >= baseVertexCount || face.indices[1] >= baseVertexCount || face.indices[2] >= baseVertexCount)
			continue;

		int detail[3];
		for (int i = 0; i < 3; ++i)
			detail[i] = SampleDetailPalette(image, m_uvs[face.indices[i]]);

		glm::vec3 centroid = (m_vertices[face.indices[0]] + m_vertices[face.indices[1]] + m_vertices[face.indices[2]]) / 3.0f;
		int cellX = static_cast<int>(std::floor(centroid.x / CellSize));
		int cellZ = static_cast<int>(std::floor(centroid.z / CellSize));

		for (int i = 0; i < 3; ++i)
		{
			const int index = detail[i];
			if ((i > 0 && index == detail[0]) || (i > 1 && index == detail[1]))
				continue;  // already emitted for this index
			if (index < 0 || static_cast<uint32_t>(index) >= palette->numDetails)
				continue;

			const eqg::DetailInfo& info = palette->detailInfo[index];
			if (!info.material)
				continue;

			const std::tuple key(info.material.get(), cellX, cellZ);
			DetailCell& cell = cells[key];
			const float uvScale = UVScale * static_cast<float>(info.scaleFactor);

			for (int j = 0; j < 3; ++j)
			{
				StaticMeshVertex v = vertices[face.indices[j]];
				v.uv *= uvScale;
				v.colorDiffuse = (v.colorDiffuse & 0x00ffffff) | (detail[j] == index ? 0xff000000 : 0);

				cell.indices.push_back(static_cast<uint32_t>(vertices.size()));
				cell.boundsMin = glm::min(cell.boundsMin, v.position);
				cell.boundsMax = glm::max(cell.boundsMax, v.position);
				vertices.push_back(v);
			}
		}
	}

	for (auto& [key, cell] : cells)
	{
		MaterialBatch batch;
		batch.material = std::get<0>(key);
		batch.startIndex = static_cast<uint32_t>(indices.size());
		batch.indexCount = static_cast<uint32_t>(cell.indices.size());
		batch.center = (cell.boundsMin + cell.boundsMax) * 0.5f;
		batch.isDetailPass = true;
		batch.boundsMin = cell.boundsMin;
		batch.boundsMax = cell.boundsMax;

		indices.insert(indices.end(), cell.indices.begin(), cell.indices.end());
		batches.push_back(batch);
	}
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
		{
			v.uv2 = m_uvs2[i];
		}

		if (i < m_tangents.size())
		{
			v.SetTangents(m_tangents[i], m_binormals[i]);
		}

		// This needs to be updated with inputs from material and global ambient
		v.colorDiffuse = mq::MQColor(m_rgbColors[i]).ToABGR();
		v.colorTint = i < m_rgbTints.size() ? mq::MQColor(m_rgbTints[i]).ToABGR() : 0xffffffff;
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
	auto keyHash = [](const std::pair<uint32_t, uint32_t>& key)
	{
		return std::hash<uint64_t>{}((static_cast<uint64_t>(key.first) << 32) | key.second);
	};
	std::unordered_map<std::pair<uint32_t, uint32_t>, FacesByMaterial, decltype(keyHash)> facesByMaterial;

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
			const auto type = batch.material->GetType();
			batch.isTint = type == eqg::MaterialType_OpaqueFull_2UV
				|| type == eqg::MaterialType_OpaqueSB || type == eqg::MaterialType_OpaqueBump;
			batch.isAlphaBlend = materialFaces.material->IsAlphaBlend()
				|| materialFaces.material->IsAdditiveAlpha();
		}

		indices.insert(indices.end(), materialFaces.faces.begin(), materialFaces.faces.end());
		materialBatches.push_back(batch);
	}

	// draw alpha blended batches after everything else.
	AppendDetailPaletteBatches(vertices, indices, materialBatches);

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

