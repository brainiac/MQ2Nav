//
// MGTerrainTile.cpp
//

#include "pch.h"
#include "meshgen/MGTerrainTile.h"
#include "meshgen/MGBitmap.h"

#include "eqglib/archive.h"
#include "eqglib/eqg_resource_manager.h"
#include "eqglib/eqg_terrain_loader.h"
#include "mq/base/Color.h"

#include "bimg/decode.h"
#include "spdlog/spdlog.h"

extern bx::AllocatorI* g_allocator;

//============================================================================

bgfx::VertexLayout& TerrainTileVertex::GetLayout()
{
	static bgfx::VertexLayout s_layout = []
	{
		bgfx::VertexLayout layout;
		layout.begin()
			.add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
			.add(bgfx::Attrib::Normal, 3, bgfx::AttribType::Float)
			.add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
			.add(bgfx::Attrib::TexCoord1, 2, bgfx::AttribType::Float)
			.add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
			.add(bgfx::Attrib::Color1, 4, bgfx::AttribType::Uint8, true)
			.end();
		return layout;
	}();
	return s_layout;
}

//============================================================================
// Height field sampling across tile borders.
// Tile vertex (x, y) is heightField[x + y * vertsPerTile], x along longitude, y along latitude.
// Neighbouring tiles share their edge vertices, so stepping past an edge continues at index 1 of the neighbour.

static float SampleHeight(const eqg::TerrainSystem* terrainSystem, const eqg::TerrainTile* tile, int x, int y)
{
	const int quadsPerTile = static_cast<int>(terrainSystem->GetQuadsPerTile());
	const int vertsPerTile = quadsPerTile + 1;

	int dx = x >= vertsPerTile ? 1 : x < 0 ? -1 : 0;
	int dy = y >= vertsPerTile ? 1 : y < 0 ? -1 : 0;

	if (dx != 0 || dy != 0)
	{
		if (const eqg::TerrainTile* neighbor = terrainSystem->GetTile(tile->m_tileLoc.x + dx, tile->m_tileLoc.y + dy))
		{
			tile = neighbor;
			x -= dx * quadsPerTile;
			y -= dy * quadsPerTile;
		}
		else
		{
			// No neighbour: mirror back into this tile.
			if (dx > 0) x = 2 * (vertsPerTile - 1) - x; else if (dx < 0) x = -x;
			if (dy > 0) y = 2 * (vertsPerTile - 1) - y; else if (dy < 0) y = -y;
		}
	}

	x = std::clamp(x, 0, vertsPerTile - 1);
	y = std::clamp(y, 0, vertsPerTile - 1);
	return tile->m_heightField[x + y * vertsPerTile];
}

glm::vec3 GetTerrainVertexNormal(const eqg::TerrainSystem* terrainSystem, const eqg::TerrainTile* tile, int x, int y)
{
	float spacing = 2.0f * terrainSystem->GetUnitsPerVertex();
	float dhdx = SampleHeight(terrainSystem, tile, x + 1, y) - SampleHeight(terrainSystem, tile, x - 1, y);
	float dhdy = SampleHeight(terrainSystem, tile, x, y + 1) - SampleHeight(terrainSystem, tile, x, y - 1);

	return glm::normalize(glm::vec3(-dhdx, -dhdy, spacing));
}

//============================================================================

MGTerrainTile::MGTerrainTile(eqg::TerrainSystem* terrainSystem, eqg::TerrainTile* tile)
	: m_terrainSystem(terrainSystem)
	, m_tile(tile)
{
}

MGTerrainTile::~MGTerrainTile()
{
	DestroyGPUBuffers();
}

const glm::vec3& MGTerrainTile::GetPosition() const
{
	return m_tile->m_tilePos;
}

void MGTerrainTile::DestroyGPUBuffers()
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

	for (MGTerrainTileLayer& layer : m_layers)
	{
		if (bgfx::isValid(layer.colorTexture))
			bgfx::destroy(layer.colorTexture);
		if (bgfx::isValid(layer.detailMaskTexture))
			bgfx::destroy(layer.detailMaskTexture);
		layer.colorTexture = BGFX_INVALID_HANDLE;
		layer.detailMaskTexture = BGFX_INVALID_HANDLE;
	}

	m_indexCount = 0;
	m_gpuBuffersBuilt = false;
}

bool MGTerrainTile::BuildGPUBuffers()
{
	if (m_gpuBuffersBuilt)
		return true;

	if (!m_terrainSystem || !m_tile)
		return false;

	const int quadsPerTile = static_cast<int>(m_terrainSystem->GetQuadsPerTile());
	const int vertsPerTile = quadsPerTile + 1;
	const float unitsPerVertex = m_terrainSystem->GetUnitsPerVertex();

	// Shared vertex grid. Render space is Y-up: (eqY, height, eqX).
	const float halfTexel = 0.5f / TextureSize;
	const glm::vec3& tilePos = m_tile->m_tilePos;

	std::vector<TerrainTileVertex> vertices(vertsPerTile * vertsPerTile);
	for (int y = 0; y < vertsPerTile; ++y)
	{
		for (int x = 0; x < vertsPerTile; ++x)
		{
			int index = x + y * vertsPerTile;
			TerrainTileVertex& v = vertices[index];

			glm::vec3 normal = GetTerrainVertexNormal(m_terrainSystem, m_tile, x, y);
			glm::vec2 t = glm::vec2(x, y) / static_cast<float>(vertsPerTile - 1);

			v.position = glm::vec3(tilePos.y + y * unitsPerVertex, m_tile->m_heightField[index], tilePos.x + x * unitsPerVertex);
			v.normal = normal.yzx;
			v.uv = glm::vec2(halfTexel) + t * (1.0f - 2.0f * halfTexel);
			v.detailUv = t;
			v.colorDiffuse = mq::MQColor(m_tile->m_bakedLighting[index]).ToABGR();
			v.colorTint = mq::MQColor(m_tile->m_vertexColor[index]).ToABGR();
		}
	}

	std::vector<uint16_t> indices;
	indices.reserve(quadsPerTile * quadsPerTile * 6);

	for (int y = 0; y < quadsPerTile; ++y)
	{
		for (int x = 0; x < quadsPerTile; ++x)
		{
			// Skip quads marked as holes
			if (m_tile->m_quadFlags[x + y * quadsPerTile] & 0x01)
				continue;

			uint16_t i1 = static_cast<uint16_t>(x + y * vertsPerTile);
			uint16_t i2 = static_cast<uint16_t>(x + (y + 1) * vertsPerTile);
			uint16_t i3 = static_cast<uint16_t>(x + 1 + (y + 1) * vertsPerTile);
			uint16_t i4 = static_cast<uint16_t>(x + 1 + y * vertsPerTile);

			indices.insert(indices.end(), { i1, i3, i2, i3, i1, i4 });
		}
	}

	m_gpuBuffersBuilt = true;

	if (indices.empty())
		return false;

	m_vertexBuffer = bgfx::createVertexBuffer(
		bgfx::copy(vertices.data(), static_cast<uint32_t>(vertices.size() * sizeof(TerrainTileVertex))),
		TerrainTileVertex::GetLayout());

	m_indexBuffer = bgfx::createIndexBuffer(
		bgfx::copy(indices.data(), static_cast<uint32_t>(indices.size() * sizeof(uint16_t))));

	m_indexCount = static_cast<uint32_t>(indices.size());

	const uint64_t textureFlags = BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;
	const uint32_t textureBytes = TextureSize * TextureSize * 4;

	for (MGTerrainTileLayer& layer : m_layers)
	{
		layer.colorTexture = bgfx::createTexture2D(TextureSize, TextureSize, false, 1, bgfx::TextureFormat::RGBA8,
			textureFlags, bgfx::copy(layer.colorData.data(), textureBytes));
		layer.detailMaskTexture = bgfx::createTexture2D(TextureSize, TextureSize, false, 1, bgfx::TextureFormat::RGBA8,
			textureFlags, bgfx::copy(layer.detailMaskData.data(), textureBytes));
	}

	return true;
}

//============================================================================
// Tile texture generation

static constexpr int TerrainTexSize = MGTerrainTile::TextureSize;
static constexpr int TerrainTexelCount = TerrainTexSize * TerrainTexSize;

// Detail textures of an ecosystem: only layers whose detail map loads get a detail-mask channel.
struct TerrainEcosystemDetails
{
	std::array<int, 3> layerIndex{ -1, -1, -1 };
	std::array<std::shared_ptr<eqg::Bitmap>, 3> maps;
	std::array<float, 3> repeat{ 1.0f, 1.0f, 1.0f };
	uint32_t count = 0;
};

// Per tile, per ecosystem working data.
struct TerrainEcosystemWork
{
	const eqg::TerrainEcosystem* ecosystem = nullptr;
	std::vector<std::vector<uint8_t>> layerMasks;  // per ecosystem layer, TerrainTexelCount
	std::vector<uint8_t> color;                    // TerrainTexelCount RGBA
};

struct TerrainTextureContext
{
	eqg::TerrainSystem* terrain = nullptr;
	eqg::ResourceManager* resourceMgr = nullptr;

	// Decoded maps, box-filtered to TerrainTexSize RGBA8. Empty = missing.
	std::unordered_map<std::string, std::vector<uint8_t>> maps;
	std::unordered_map<const eqg::TerrainTile*, std::vector<TerrainEcosystemWork>> work;
	std::unordered_map<const eqg::TerrainEcosystem*, TerrainEcosystemDetails> details;

	// Scratch for the tile currently being processed.
	std::array<float, TerrainTexelCount> height{};
	std::array<float, TerrainTexelCount> slope{};
};

static std::string ToLower(std::string_view str)
{
	std::string result(str);
	std::ranges::transform(result, result.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return result;
}

static std::vector<uint8_t> DecodeTerrainMap(eqg::Archive* archive, const std::string& name)
{
	std::vector<char> buffer;
	if (!archive->Get(name, buffer))
	{
		SPDLOG_WARN("Terrain map {} not found", name);
		return {};
	}

	bimg::ImageContainer* image = bimg::imageParse(g_allocator, buffer.data(),
		static_cast<uint32_t>(buffer.size()), bimg::TextureFormat::RGBA8);
	if (!image)
	{
		SPDLOG_WARN("Failed to decode terrain map {}", name);
		return {};
	}

	const uint8_t* src = static_cast<const uint8_t*>(image->m_data);
	const int width = static_cast<int>(image->m_width);
	const int height = static_cast<int>(image->m_height);

	std::vector<uint8_t> result(TerrainTexelCount * 4);
	for (int oy = 0; oy < TerrainTexSize; ++oy)
	{
		int y0 = oy * height / TerrainTexSize, y1 = std::max(y0 + 1, (oy + 1) * height / TerrainTexSize);
		for (int ox = 0; ox < TerrainTexSize; ++ox)
		{
			int x0 = ox * width / TerrainTexSize, x1 = std::max(x0 + 1, (ox + 1) * width / TerrainTexSize);

			uint32_t sum[4] = {};
			for (int sy = y0; sy < y1; ++sy)
				for (int sx = x0; sx < x1; ++sx)
					for (int c = 0; c < 4; ++c)
						sum[c] += src[(sx + sy * width) * 4 + c];

			uint32_t count = (x1 - x0) * (y1 - y0);
			for (int c = 0; c < 4; ++c)
				result[(ox + oy * TerrainTexSize) * 4 + c] = static_cast<uint8_t>(sum[c] / count);
		}
	}

	bimg::imageFree(image);
	return result;
}

// Returns nullptr for "default.bmp" (meaning none) or maps that can't be loaded.
static const uint8_t* GetTerrainMap(TerrainTextureContext& ctx, std::string_view name)
{
	std::string key = ToLower(name);
	if (key.empty() || key == "default.bmp")
		return nullptr;

	auto [iter, inserted] = ctx.maps.try_emplace(key);
	if (inserted)
		iter->second = DecodeTerrainMap(ctx.terrain->GetArchive(), key);

	return iter->second.empty() ? nullptr : iter->second.data();
}

// Edge-blend modulation shared by layer masks and ecosystem coverage.
// Returns the adjusted brightness; the caller decides how out-of-range values apply.
static int EdgeBlend(uint8_t blendValue, float alpha, int softness)
{
	float hardness = (100 - softness) / 1000.0f;
	uint8_t distance = static_cast<uint8_t>((1.0f - alpha) * 255);
	int b = blendValue + static_cast<int>(255 - 0.01f * distance * distance);
	b *= static_cast<int>(1 + distance * hardness);
	return b;
}

// Interpolated height and slope (degrees) per texel.
static void BuildHeightAndSlope(TerrainTextureContext& ctx, const eqg::TerrainTile* tile)
{
	const int vertsPerTile = static_cast<int>(ctx.terrain->GetQuadsPerTile()) + 1;
	const float vertsPerPixel = (vertsPerTile - 1) / static_cast<float>(TerrainTexSize - 1);

	for (int py = 0; py < TerrainTexSize; ++py)
	{
		int vy = static_cast<int>(vertsPerPixel * py);
		float fy = vertsPerPixel * py - vy;

		for (int px = 0; px < TerrainTexSize; ++px)
		{
			int vx = static_cast<int>(vertsPerPixel * px);
			float fx = vertsPerPixel * px - vx;

			auto bilerp = [&](auto sample)
			{
				float s = glm::mix(sample(vx, vy), sample(vx + 1, vy), fx);
				float n = glm::mix(sample(vx, vy + 1), sample(vx + 1, vy + 1), fx);
				return glm::mix(s, n, fy);
			};

			int i = px + py * TerrainTexSize;
			ctx.height[i] = bilerp([&](int x, int y) { return SampleHeight(ctx.terrain, tile, x, y); });
			float slopeCos = bilerp([&](int x, int y) { return GetTerrainVertexNormal(ctx.terrain, tile, x, y).z; });
			ctx.slope[i] = glm::degrees(std::acos(std::clamp(slopeCos, -1.0f, 1.0f)));
		}
	}
}

// Layers claim coverage from last to first; the base layer gets whatever is left.
static void BuildLayerMasks(TerrainTextureContext& ctx, TerrainEcosystemWork& eco)
{
	const auto& layers = eco.ecosystem->layers;
	eco.layerMasks.assign(layers.size(), std::vector<uint8_t>(TerrainTexelCount, 0));

	std::vector<uint8_t>& total = eco.layerMasks[0];

	for (size_t l = layers.size() - 1; l >= 1; --l)
	{
		const eqg::TerrainEcosystemLayer& layer = layers[l];
		const uint8_t* blendMap = GetTerrainMap(ctx, layer.blendMap);
		std::vector<uint8_t>& mask = eco.layerMasks[l];

		for (int i = 0; i < TerrainTexelCount; ++i)
		{
			float alpha = 1.0f;

			float height = ctx.height[i];
			if (height > layer.maxHeight + layer.heightTol || height < layer.minHeight - layer.heightTol)
				continue;
			if (height > layer.maxHeight)
				alpha *= 1 - (height - layer.maxHeight) / layer.heightTol;
			else if (height < layer.minHeight)
				alpha *= 1 - (layer.minHeight - height) / layer.heightTol;

			float slope = ctx.slope[i];
			if (slope < layer.minSlope - layer.slopeTol || slope > layer.maxSlope + layer.slopeTol)
				continue;
			if (slope < layer.minSlope)
				alpha *= 1 - (layer.minSlope - slope) / layer.slopeTol;
			else if (slope > layer.maxSlope)
				alpha *= 1 - (slope - layer.maxSlope) / layer.slopeTol;

			if (blendMap && alpha < 0.98f && alpha > 0.02f)
			{
				int b = EdgeBlend(blendMap[i * 4], alpha, layer.blendSoftness);
				if (b < 0)
					continue;
				alpha = b > 255 ? 1.0f : b / 255.0f;
			}

			mask[i] = static_cast<uint8_t>(alpha * (255 - total[i]));
			total[i] += mask[i];  // uint8 accumulation, as the client does
		}
	}

	for (int i = 0; i < TerrainTexelCount; ++i)
		total[i] = 255 - total[i];
}

// Composite the layers' cover maps by their masks into the ecosystem colour.
static void BuildColor(TerrainTextureContext& ctx, TerrainEcosystemWork& eco)
{
	const auto& layers = eco.ecosystem->layers;
	eco.color.assign(TerrainTexelCount * 4, 255);

	const uint8_t* baseCover = GetTerrainMap(ctx, layers[0].coverMap);
	if (!baseCover)
		SPDLOG_WARN("Terrain ecosystem {} base layer has no cover map; using white", eco.ecosystem->name);

	for (int i = 0; i < TerrainTexelCount; ++i)
	{
		uint8_t m = eco.layerMasks[0][i];
		for (int c = 0; c < 3; ++c)
		{
			uint8_t cover = baseCover ? baseCover[i * 4 + c] : 255;
			eco.color[i * 4 + c] = m < 3 ? 0 : m > 252 ? cover : static_cast<uint8_t>(m / 255.0f * cover);
		}
	}

	for (size_t l = 1; l < layers.size(); ++l)
	{
		const uint8_t* cover = GetTerrainMap(ctx, layers[l].coverMap);
		if (!cover)
			continue;

		for (int i = 0; i < TerrainTexelCount; ++i)
		{
			uint8_t m = eco.layerMasks[l][i];
			for (int c = 0; c < 3; ++c)
			{
				if (m > 252)
					eco.color[i * 4 + c] = cover[i * 4 + c];
				else if (m > 2)
					eco.color[i * 4 + c] += static_cast<uint8_t>(m / 255.0f * cover[i * 4 + c]);  // uint8 add, as the client does
			}
		}
	}
}

// Ecosystem coverage (colour alpha) from the tile's stored masks. Later ecosystems claim first;
// the base gets the remainder.
static void BuildCoverage(TerrainTextureContext& ctx, const eqg::TerrainTile* tile, std::vector<TerrainEcosystemWork>& work)
{
	if (work.empty())
		return;

	std::vector<uint8_t> total(TerrainTexelCount, 0);
	const bool fixedScale = ctx.terrain->GetParams().version > 1;

	for (size_t e = work.size() - 1; e >= 1; --e)
	{
		TerrainEcosystemWork& eco = work[e];
		const eqg::TerrainTileEcosystem& tileEco = tile->m_ecosystems[e];
		const auto& layers = eco.ecosystem->layers;

		std::vector<uint8_t> coverage(TerrainTexelCount, 0);

		if (tileEco.maskSize > 0)
		{
			const float scale = fixedScale
				? (tileEco.maskSize - 1) / static_cast<float>(TerrainTexSize - 1)
				: tileEco.maskSize / static_cast<float>(TerrainTexSize);

			for (size_t l = 0; l < layers.size(); ++l)
			{
				const uint8_t* blendMap = GetTerrainMap(ctx, layers[l].blendMap);

				for (int y = 0; y < TerrainTexSize; ++y)
				{
					for (int x = 0; x < TerrainTexSize; ++x)
					{
						int i = x + y * TerrainTexSize;
						int maskIndex = static_cast<int>(x * scale + 0.5f) + static_cast<int>(y * scale + 0.5f) * tileEco.maskSize;
						uint8_t maskValue = tileEco.mask[maskIndex];
						float alpha = maskValue * eco.layerMasks[l][i] / 65535.0f;

						if (blendMap && maskValue < 250)
						{
							int b = EdgeBlend(blendMap[i * 4], alpha, layers[l].blendSoftness);
							if (b < 0 && l != 0)
								continue;
							if (b >= 0 && b <= 255)
								alpha *= b / 255.0f;
						}

						uint8_t value = static_cast<uint8_t>(alpha * 255);
						coverage[i] = l == 0 ? value : static_cast<uint8_t>(coverage[i] + value);
					}
				}
			}
		}

		for (int i = 0; i < TerrainTexelCount; ++i)
		{
			uint8_t a = static_cast<uint8_t>(coverage[i] * ((255 - total[i]) / 255.0f));
			a = a > 252 ? 255 : a < 3 ? 0 : a;
			eco.color[i * 4 + 3] = a;
			total[i] += a;
		}
	}

	for (int i = 0; i < TerrainTexelCount; ++i)
		work[0].color[i * 4 + 3] = 255 - total[i];
}

static const TerrainEcosystemDetails& GetEcosystemDetails(TerrainTextureContext& ctx, const eqg::TerrainEcosystem* ecosystem)
{
	auto [iter, inserted] = ctx.details.try_emplace(ecosystem);
	TerrainEcosystemDetails& details = iter->second;
	if (!inserted)
		return details;

	for (size_t l = 0; l < ecosystem->layers.size() && details.count < 3; ++l)
	{
		const eqg::TerrainEcosystemLayer& layer = ecosystem->layers[l];
		if (layer.detailMap.empty())
			continue;

		auto bitmap = ctx.resourceMgr->CreateBitmap(ToLower(layer.detailMap), ctx.terrain->GetArchive());
		auto mgBitmap = std::static_pointer_cast<MGBitmap>(bitmap);
		if (!mgBitmap || !mgBitmap->HasValidTexture())
		{
			SPDLOG_WARN("Terrain detail map {} could not be loaded", layer.detailMap);
			continue;
		}

		details.layerIndex[details.count] = static_cast<int>(l);
		details.maps[details.count] = bitmap;
		details.repeat[details.count] = static_cast<float>(layer.detailRepeat);
		++details.count;
	}

	return details;
}

static const TerrainEcosystemWork* FindNeighborEcosystem(const TerrainTextureContext& ctx, const eqg::TerrainTile* tile,
	int dx, int dy, const eqg::TerrainEcosystem* ecosystem)
{
	const eqg::TerrainTile* neighbor = ctx.terrain->GetTile(tile->m_tileLoc.x + dx, tile->m_tileLoc.y + dy);
	if (!neighbor)
		return nullptr;

	auto iter = ctx.work.find(neighbor);
	if (iter == ctx.work.end())
		return nullptr;

	for (const TerrainEcosystemWork& eco : iter->second)
	{
		if (eco.ecosystem == ecosystem)
			return &eco;
	}
	return nullptr;
}

// rgb = masks of the layers with detail maps (in order), a = ecosystem coverage.
static std::vector<uint8_t> BuildDetailMask(const TerrainTextureContext& ctx, const eqg::TerrainTile* tile,
	const TerrainEcosystemWork& eco, const TerrainEcosystemDetails& details)
{
	std::vector<uint8_t> result(TerrainTexelCount * 4, 0);

	for (int i = 0; i < TerrainTexelCount; ++i)
		result[i * 4 + 3] = eco.color[i * 4 + 3];

	const TerrainEcosystemWork* lngPrev = FindNeighborEcosystem(ctx, tile, -1, 0, eco.ecosystem);
	const TerrainEcosystemWork* lngNext = FindNeighborEcosystem(ctx, tile, 1, 0, eco.ecosystem);
	const TerrainEcosystemWork* latPrev = FindNeighborEcosystem(ctx, tile, 0, -1, eco.ecosystem);
	const TerrainEcosystemWork* latNext = FindNeighborEcosystem(ctx, tile, 0, 1, eco.ecosystem);

	const int last = TerrainTexSize - 1;

	for (uint32_t d = 0; d < details.count; ++d)
	{
		const int l = details.layerIndex[d];
		const std::vector<uint8_t>& mask = eco.layerMasks[l];

		for (int y = 0; y < TerrainTexSize; ++y)
		{
			for (int x = 0; x < TerrainTexSize; ++x)
			{
				int i = x + y * TerrainTexSize;
				int value = mask[i];

				// Average shared edges with the neighbour's opposite edge (first matching edge wins).
				if (x == 0 && lngPrev)
					value = (value + lngPrev->layerMasks[l][last + y * TerrainTexSize]) / 2;
				else if (x == last && lngNext)
					value = (value + lngNext->layerMasks[l][y * TerrainTexSize]) / 2;
				else if (y == 0 && latPrev)
					value = (value + latPrev->layerMasks[l][x + last * TerrainTexSize]) / 2;
				else if (y == last && latNext)
					value = (value + latNext->layerMasks[l][x]) / 2;

				result[i * 4 + d] = static_cast<uint8_t>(value);
			}
		}
	}

	return result;
}

void GenerateTerrainTileLayers(eqg::ResourceManager* resourceMgr, eqg::TerrainSystem* terrainSystem,
	const std::vector<MGTerrainTilePtr>& tiles)
{
	eqg::ScopedUseResourceManager useResourceMgr(resourceMgr);

	TerrainTextureContext ctx;
	ctx.terrain = terrainSystem;
	ctx.resourceMgr = resourceMgr;

	// Pass 1: layer masks, colour and coverage for each tile on its own.
	for (const MGTerrainTilePtr& mgTile : tiles)
	{
		eqg::TerrainTile* tile = mgTile->GetTile();
		std::vector<TerrainEcosystemWork>& work = ctx.work[tile];

		BuildHeightAndSlope(ctx, tile);

		for (const eqg::TerrainTileEcosystem& tileEco : tile->m_ecosystems)
		{
			TerrainEcosystemWork& eco = work.emplace_back();
			eco.ecosystem = tileEco.ecosystem.get();
			BuildLayerMasks(ctx, eco);
			BuildColor(ctx, eco);
		}

		BuildCoverage(ctx, tile, work);
	}

	// Pass 2: detail masks, averaged with neighbouring tiles at the edges so seams match.
	for (const MGTerrainTilePtr& mgTile : tiles)
	{
		eqg::TerrainTile* tile = mgTile->GetTile();
		std::vector<MGTerrainTileLayer> layers;

		for (const TerrainEcosystemWork& eco : ctx.work[tile])
		{
			const TerrainEcosystemDetails& details = GetEcosystemDetails(ctx, eco.ecosystem);

			MGTerrainTileLayer& layer = layers.emplace_back();
			layer.colorData = eco.color;
			layer.detailMaskData = BuildDetailMask(ctx, tile, eco, details);
			layer.detailMaps = details.maps;
			layer.detailRepeat = details.repeat;
			layer.numDetailMaps = details.count;
		}

		mgTile->SetLayers(std::move(layers));
	}
}
