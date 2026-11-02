
#include "pch.h"
#include "eqg_terrain_loader.h"

#include "archive.h"
#include "buffer_reader.h"
#include "eqg_material.h"
#include "eqg_math.h"
#include "eqg_resource_manager.h"
#include "eqg_structs.h"
#include "log_internal.h"

#include "glm/gtx/matrix_decompose.hpp"

namespace eqg {

TerrainSystem::TerrainSystem(Archive* archive)
	: m_archive(archive)
{
	// Init the default light.
	m_defaultLightDefinition = GetLightDefinition("defaultLight");
}

TerrainSystem::~TerrainSystem()
{
}

// Given x and y, Interpolate z across a quad defined by 4 points.
static float HeightWithinQuad(glm::vec3 p1, glm::vec3 p2, glm::vec3 p3, glm::vec3 p4, float x, float y)
{
	int inTriangle = 0;

	glm::vec3 a, b, c;
	glm::vec3 n;

	float fAB = (y - p1.y) * (p2.x - p1.x) - (x - p1.x) * (p2.y - p1.y);
	float fBC = (y - p2.y) * (p3.x - p2.x) - (x - p2.x) * (p3.y - p2.y);
	float fCA = (y - p3.y) * (p1.x - p3.x) - (x - p3.x) * (p1.y - p3.y);

	if ((fAB * fBC >= 0) && (fBC * fCA >= 0))
	{
		inTriangle = 1;
		a = p1;
		b = p2;
		c = p3;
	}

	fAB = (y - p1.y) * (p3.x - p1.x) - (x - p1.x) * (p3.y - p1.y);
	fBC = (y - p3.y) * (p4.x - p3.x) - (x - p3.x) * (p4.y - p3.y);
	fCA = (y - p4.y) * (p1.x - p4.x) - (x - p4.x) * (p1.y - p4.y);


	if ((fAB * fBC >= 0) && (fBC * fCA >= 0))
	{
		inTriangle = 2;
		a = p1;
		b = p3;
		c = p4;
	}

	n.x = (b.y - a.y) * (c.z - a.z) - (b.z - a.z) * (c.y - a.y);
	n.y = (b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z);
	n.z = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);

	float len = sqrt(n.x * n.x + n.y * n.y + n.z * n.z);

	n.x /= len;
	n.y /= len;
	n.z /= len;

	return (((n.x) * (x - a.x) + (n.y) * (y - a.y)) / -n.z) + a.z;
}

bool TerrainSystem::Load(const char* zonBuffer, size_t size)
{
	if (size < 5)
		return false;

	if (strncmp(zonBuffer, "EQTZP", 5) != 0)
	{
		EQG_LOG_ERROR("Input .zon buffer is not an EQTZP file");
		return false;
	}

	SEQZoneParameters params;
	LoadZoneParameters(zonBuffer, size, params);

	return Load(params);
}

bool TerrainSystem::Load(const SEQZoneParameters& params)
{
	m_params = params;

	EQG_LOG_DEBUG("Parsing zone data from terrain for {}.", m_params.name);

	// Start with water sheets so that we have the data ready when tiles reference it.
	EQG_LOG_DEBUG("Parsing water data file.");
	LoadWaterSheets();

	EQG_LOG_DEBUG("Parsing invisible walls file.");
	LoadInvisibleWalls();

	if (!LoadTiles())
	{
		EQG_LOG_ERROR("Failed to load terrain tiles.");
		return false;
	}

	return true;
}

static std::vector<std::string> ParseConfigFile(const char* buffer, size_t size)
{
	std::vector<std::string> tokens;

	std::string cur;
	for (size_t i = 0; i < size; ++i)
	{
		char c = buffer[i];

		if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f')
		{
			if (cur.size() > 0)
			{
				tokens.push_back(cur);
				cur.clear();
			}
		}
		else
		{
			cur.push_back(c);
		}
	}

	return tokens;
}


void TerrainSystem::LoadZoneParameters(const char* buffer, size_t size, SEQZoneParameters& params)
{
	params.min_lng = -1000000;
	params.min_lat = -1000000;
	params.max_lng = 1000000;
	params.max_lat = 1000000;
	params.units_per_vert = 12.0f;
	params.quads_per_tile = 16;
	params.layer_map_input_size = 1024;
	params.cover_map_input_size = 256;
	params.version = 1;

	std::vector<std::string> tokens = ParseConfigFile(buffer, size);

	for (size_t i = 1; i < tokens.size();)
	{
		std::string_view token = tokens[i];

		if (token.compare("*NAME") == 0)
		{
			if (i + 1 >= tokens.size())
			{
				break;
			}

			params.name = tokens[i + 1];
			i += 2;
		}
		else if (token.compare("*MINLNG") == 0)
		{
			if (i + 1 >= tokens.size())
			{
				break;
			}

			params.min_lng = std::stoi(tokens[i + 1]);
			i += 2;
		}
		else if (token.compare("*MAXLNG") == 0)
		{
			if (i + 1 >= tokens.size())
			{
				break;
			}

			params.max_lng = std::stoi(tokens[i + 1]);
			i += 2;
		}
		else if (token.compare("*MINLAT") == 0)
		{
			if (i + 1 >= tokens.size())
			{
				break;
			}

			params.min_lat = std::stoi(tokens[i + 1]);
			i += 2;
		}
		else if (token.compare("*MAXLAT") == 0)
		{
			if (i + 1 >= tokens.size())
			{
				break;
			}

			params.max_lat = std::stoi(tokens[i + 1]);
			i += 2;
		}
		else if (token.compare("*MIN_EXTENTS") == 0)
		{
			if (i + 3 >= tokens.size())
			{
				break;
			}

			params.min_extents[0] = std::stof(tokens[i + 1]);
			params.min_extents[1] = std::stof(tokens[i + 2]);
			params.min_extents[2] = std::stof(tokens[i + 3]);
			i += 4;
		}
		else if (token.compare("*MAX_EXTENTS") == 0)
		{
			if (i + 3 >= tokens.size())
			{
				break;
			}

			params.max_extents[0] = std::stof(tokens[i + 1]);
			params.max_extents[1] = std::stof(tokens[i + 2]);
			params.max_extents[2] = std::stof(tokens[i + 3]);
			i += 4;
		}
		else if (token.compare("*UNITSPERVERT") == 0)
		{
			if (i + 1 >= tokens.size())
			{
				break;
			}

			params.units_per_vert = std::stof(tokens[i + 1]);
			i += 2;
		}
		else if (token.compare("*QUADSPERTILE") == 0)
		{
			if (i + 1 >= tokens.size())
			{
				break;
			}

			params.quads_per_tile = std::stoi(tokens[i + 1]);
			i += 2;
		}
		else if (token.compare("*COVERMAPINPUTSIZE") == 0)
		{
			if (i + 1 >= tokens.size())
			{
				break;
			}

			params.cover_map_input_size = std::stoi(tokens[i + 1]);
			i += 2;
		}
		else if (token.compare("*LAYERINGMAPINPUTSIZE") == 0)
		{
			if (i + 1 >= tokens.size())
			{
				break;
			}

			params.layer_map_input_size = std::stoi(tokens[i + 1]);
			i += 2;
		}
		else if (token.compare("*VERSION") == 0)
		{
			if (i + 1 >= tokens.size())
			{
				break;
			}

			params.version = std::stoi(tokens[i + 1]);
			i += 2;
		}
		else
		{
			++i;
		}
	}

	params.units_per_tile = params.units_per_vert * params.quads_per_tile;
	params.tiles_per_chunk = 16;
	params.units_per_chunk = params.units_per_tile * params.tiles_per_chunk;
	params.verts_per_tile = params.quads_per_tile + 1;
}

bool TerrainSystem::LoadTiles()
{
	std::string filename = m_params.name + ".dat";
	std::vector<char> buffer;

	if (!m_archive->Get(filename, buffer))
	{
		EQG_LOG_ERROR("Failed to open {}.", filename);
		return false;
	}

	BufferReader reader(buffer);

	std::string fallback_detail_map_name;
	uint32_t flags, fallback_detail_repeat, tile_count;

	if (!reader.read_multiple(m_version, flags, fallback_detail_repeat, fallback_detail_map_name, tile_count))
		return false;

	EQG_LOG_DEBUG("Loading zone terrain {} version {}", filename, m_version);

	m_zoneMin = {
		m_params.min_lng * m_params.quads_per_tile * m_params.units_per_vert,
		m_params.min_lat * m_params.quads_per_tile * m_params.units_per_vert
	};
	m_quadCount = m_params.quads_per_tile * m_params.quads_per_tile;
	m_vertCount = (m_params.quads_per_tile + 1) * (m_params.quads_per_tile + 1);

	EQG_LOG_TRACE("Parsing zone terrain tiles.");
	for (uint32_t i = 0; i < tile_count; ++i)
	{
		std::shared_ptr<TerrainTile> tile = std::make_shared<TerrainTile>(this);

		if (!tile->Load(reader, m_version))
		{
			EQG_LOG_ERROR("Failed to parse zone terrain tile {}: {}, {}", i, tile->GetTileLocX(), tile->GetTileLocY());
			return false;
		}

		// Add areas and objects from the tile to our collection.
		for (const auto& area : tile->m_areas)
		{
			m_areas.push_back(area);
		}

		for (const auto& light : tile->m_lights)
		{
			m_lights.push_back(light);
		}

		for (const auto& object_group : tile->m_groups)
		{
			for (const auto& area : object_group->m_areas)
			{
				m_areas.push_back(area);
			}
		}

		m_tilesByLoc[{ tile->m_tileLoc.x, tile->m_tileLoc.y }] = tile.get();
		m_tiles.push_back(tile);
	}

	for (const auto& area : m_areas)
	{
		ResourceManager::Get()->GetOrCreateTerrain()->AddArea(area);
	}

	return true;
}

bool InvisibleWall::Load(BufferReader& reader)
{
	reader.read(m_wallTopHeight);

	uint32_t vert_count;
	reader.read(vert_count);

	m_vertices.resize(vert_count);

	if (!reader.read(m_vertices.data(), m_vertices.size()))
		return false;

	// Convert coordinate system
	for (glm::vec3& vert : m_vertices)
		vert = vert.yxz;

	return true;
}

bool TerrainSystem::LoadInvisibleWalls()
{
	std::vector<char> buffer;
	if (!m_archive->Get("InvW.dat", buffer))
	{
		return false;
	}

	BufferReader reader(buffer);

	uint32_t count = reader.read<uint32_t>();

	for (uint32_t i = 0; i < count; ++i)
	{
		const char* name = reader.read_cstr();
		std::shared_ptr<InvisibleWall> invisWall = std::make_shared<InvisibleWall>(name);

		if (!invisWall->Load(reader))
			return false;

		m_invisWalls.push_back(invisWall);
	}

	return true;
}

TerrainTile* TerrainSystem::GetTile(int lng, int lat) const
{
	auto iter = m_tilesByLoc.find({ lng, lat });
	return iter != m_tilesByLoc.end() ? iter->second : nullptr;
}

TerrainEcosystemPtr TerrainSystem::GetEcosystem(std::string_view name)
{
	if (auto iter = m_ecosystems.find(name); iter != m_ecosystems.end())
		return iter->second;

	std::string key(name);
	TerrainEcosystemPtr& result = m_ecosystems[key];

	std::vector<char> buffer;
	if (key.empty() || !m_archive->Get(key + ".eco", buffer))
	{
		EQG_LOG_WARN("Terrain ecosystem '{}' not found.", name);
		return nullptr;
	}

	auto ecosystem = std::make_shared<TerrainEcosystem>();
	ecosystem->name = key;

	// Only the texture part is needed for rendering; object and flora parts are ignored.
	std::vector<std::string> tokens = ParseConfigFile(buffer.data(), buffer.size());
	bool inTexturePart = false;
	TerrainEcosystemLayer* layer = nullptr;

	auto next = [&](size_t& i) -> const std::string&
	{
		static const std::string empty;
		return ++i < tokens.size() ? tokens[i] : empty;
	};
	auto nextFloat = [&](size_t& i)
	{
		const std::string& s = next(i);
		return s.empty() ? 0.0f : std::stof(s);
	};
	auto nextInt = [&](size_t& i)
	{
		const std::string& s = next(i);
		return s.empty() ? 0 : std::stoi(s);
	};

	try
	{
		for (size_t i = 0; i < tokens.size(); ++i)
		{
			const std::string& token = tokens[i];

			if (token == "*TEXTUREPART")
			{
				inTexturePart = true;
				continue;
			}

			if (token == "*END_TEXTUREPART")
				break;

			if (!inTexturePart)
				continue;

			if (token == "*LAYER")
			{
				layer = &ecosystem->layers.emplace_back();
				layer->name = next(i);
			}
			else if (token == "*END_LAYER")
				layer = nullptr;
			else if (!layer)
				continue;
			else if (token == "*MINHEIGHT")
				layer->minHeight = nextFloat(i);
			else if (token == "*MAXHEIGHT")
				layer->maxHeight = nextFloat(i);
			else if (token == "*HEIGHTTOL")
				layer->heightTol = nextFloat(i);
			else if (token == "*MINSLOPE")
				layer->minSlope = nextFloat(i);
			else if (token == "*MAXSLOPE")
				layer->maxSlope = nextFloat(i);
			else if (token == "*SLOPETOL")
				layer->slopeTol = nextFloat(i);
			else if (token == "*COVERMAP" || token == "*COLORMAP")
				layer->coverMap = next(i);
			else if (token == "*BLENDMAP")
				layer->blendMap = next(i);
			else if (token == "*BLENDSOFTNESS")
				layer->blendSoftness = nextInt(i);
			else if (token == "*LAYERINGMAP" || token == "*COVERAGEMAP")
				layer->layeringMap = next(i);
			else if (token == "*DETAILMAP")
				layer->detailMap = next(i);
			else if (token == "*NORMALMAP")
				layer->normalMap = next(i);
			else if (token == "*DETAILREPEAT")
				layer->detailRepeat = static_cast<uint32_t>(nextInt(i));
			else if (token == "*NORMALREPEAT")
				layer->normalRepeat = static_cast<uint32_t>(nextInt(i));
		}
	}
	catch (const std::exception& e)
	{
		EQG_LOG_ERROR("Failed to parse terrain ecosystem '{}': {}", key, e.what());
		return nullptr;
	}

	if (ecosystem->layers.empty())
	{
		EQG_LOG_WARN("Terrain ecosystem '{}' has no texture layers.", key);
		return nullptr;
	}

	result = ecosystem;
	return result;
}

bool TerrainSystem::LoadWaterSheets()
{
	std::vector<char> dat_buffer;
	if (!m_archive->Get("water.dat", dat_buffer))
	{
		return false;
	}

	std::vector<std::string> tokens = ParseConfigFile(dat_buffer.data(), dat_buffer.size());
	if (tokens.empty())
	{
		return true;
	}

	size_t k = 0;

	std::string_view token = tokens[k++];

	if (token == "*BEGIN_WATERSHEETS")
	{
		while (k < tokens.size())
		{
			token = tokens[k++];

			if (token == "*END_WATERSHEETS")
				break;

			if (token == "*WATERSHEET")
			{
				auto ws = std::make_shared<WaterSheet>(this, tokens[k++]);
				ws->Init(tokens, k);

				m_waterSheets.push_back(ws);
			}
		}
	}

	while (k < tokens.size())
	{
		token = tokens[k++];

		if (token == "*END_WATERSHEETDATA")
			break;

		if (token == "*WATERSHEETDATA")
		{
			auto ws = std::make_shared<WaterSheetData>();
			ws->Init(tokens, k);

			m_waterSheetData.push_back(ws);
		}
	}

	return true;
}

TerrainObjectGroupDefinition* TerrainSystem::GetObjectGroupDefinition(const std::string& name)
{
	for (auto& group : m_groupDefinitions)
	{
		if (group->name == name)
			return group.get();
	}

	auto groupDefinition = std::make_shared<TerrainObjectGroupDefinition>();
	groupDefinition->Load(m_archive, name);

	m_groupDefinitions.push_back(groupDefinition);
	return groupDefinition.get();
}

std::shared_ptr<WaterSheetData> TerrainSystem::GetWaterSheetData(uint32_t index) const
{
	for (const auto& pData : m_waterSheetData)
	{
		if (pData->GetIndex() == index)
			return pData;
	}

	return nullptr;
}

glm::vec3 TerrainTile::GetPosInTile(const glm::vec3& pos) const
{
	float adjusted_x = pos.x;
	float adjusted_y = pos.y;
	auto& params = m_terrain->GetParams();

	if (adjusted_x < 0)
		adjusted_x = adjusted_x + (-(int)(adjusted_x / (params.units_per_vert * params.quads_per_tile)) + 1) * (params.units_per_vert * params.quads_per_tile);
	else
		adjusted_x = fmod(adjusted_x, params.units_per_vert * params.quads_per_tile);

	if (adjusted_y < 0)
		adjusted_y = adjusted_y + (-(int)(adjusted_y / (params.units_per_vert * params.quads_per_tile)) + 1) * (params.units_per_vert * params.quads_per_tile);
	else
		adjusted_y = fmod(adjusted_y, params.units_per_vert * params.quads_per_tile);

	int row_number = (int)(adjusted_y / params.units_per_vert);
	int column = (int)(adjusted_x / params.units_per_vert);
	int quad = row_number * params.quads_per_tile + column;

	float quad_vertex1Z = m_heightField[quad + row_number];
	float quad_vertex2Z = m_heightField[quad + row_number + params.quads_per_tile + 1];
	float quad_vertex3Z = m_heightField[quad + row_number + params.quads_per_tile + 2];
	float quad_vertex4Z = m_heightField[quad + row_number + 1];

	glm::vec3 p1(row_number * params.units_per_vert, (quad % params.quads_per_tile) * params.units_per_vert, quad_vertex1Z);
	glm::vec3 p2(p1.x + params.units_per_vert, p1.y, quad_vertex2Z);
	glm::vec3 p3(p1.x + params.units_per_vert, p1.y + params.units_per_vert, quad_vertex3Z);
	glm::vec3 p4(p1.x, p1.y + params.units_per_vert, quad_vertex4Z);

	float terrain_height = HeightWithinQuad(p1, p2, p3, p4, adjusted_y, adjusted_x);

	return glm::vec3{ pos.x + m_tilePos.x, pos.y + m_tilePos.y, pos.z + terrain_height };
}

glm::vec3 TerrainTile::GetWorldPos(const glm::vec3& pos) const
{
	return glm::vec3{ m_tilePos.x + pos.x, m_tilePos.y + pos.y, pos.z };
}

TerrainLightDefinitionPtr TerrainSystem::GetLightDefinition(std::string_view tag)
{
	for (const auto& lightDef : m_lightDefinitions)
	{
		if (lightDef->GetTag() == tag)
		{
			return lightDef;
		}
	}

	auto lightDef = std::make_shared<TerrainLightDefinition>(tag);
	if (!lightDef->Load(m_archive))
	{
		lightDef->AddFrame(1.0f, 0xffffffff);
		lightDef->Init();
	}

	m_lightDefinitions.push_back(lightDef);
	return lightDef;
}

TerrainObjectPtr TerrainSystem::CreateTerrainObject(std::string_view name, int objectID)
{
	ResourceManager* resourceMgr = ResourceManager::Get();
	ActorDefinitionPtr pActorDef = resourceMgr->Get<ActorDefinition>(to_upper_copy(name) + "_ACTORDEF");

	if (objectID <= 0)
		objectID = GetNextObjectID();

	if (!pActorDef)
	{
		EQG_LOG_ERROR("Failed to create actor definition for terrain from '{}'", name);

		if (name != "DEFAULT")
		{
			return CreateTerrainObject("DEFAULT", 0);
		}

		return nullptr;
	}

	std::string tag = fmt::format("ZoneActor_{:05}", objectID);
	std::string instName = fmt::format("{}_{}", to_upper_copy(name), objectID);

	ActorPtr actor;

	if (pActorDef->GetHierarchicalModelDefinition())
	{
		actor = resourceMgr->CreateHierarchicalActor(tag, pActorDef, objectID, true, true, false, nullptr, instName);

		resourceMgr->AddActor(std::move(actor));
	}
	else if (pActorDef->GetSimpleModelDefinition())
	{
		actor = resourceMgr->CreateSimpleActor(tag, pActorDef, objectID, true, instName);

		resourceMgr->AddActor(std::move(actor));
	}

	auto terrainObject = std::make_shared<TerrainObject>(name, actor, objectID);
	actor->SetTerrainObject(terrainObject.get());

	if (!m_usedObjectIDs.contains(objectID))
	{
		m_usedObjectIDs.emplace(objectID);
		m_maxObjectID = std::max(m_maxObjectID, objectID);
	}

	return terrainObject;
}

TerrainObjectPtr TerrainSystem::CreateTerrainObject(
	TerrainObjectGroupDefinitionObjectElement* groupElement,
	TerrainObjectGroup* group)
{
	ResourceManager* resourceMgr = ResourceManager::Get();
	ActorDefinitionPtr pActorDef = resourceMgr->Get<ActorDefinition>(to_upper_copy(groupElement->name) + "_ACTORDEF");

	int objectID = groupElement->object_id;
	if (objectID <= 0)
		objectID = GetNextObjectID();

	if (!pActorDef)
	{
		EQG_LOG_ERROR("Failed to create actor definition for terrain from '{}'", groupElement->name);

		if (groupElement->name != "DEFAULT")
		{
			return CreateTerrainObject("DEFAULT", 0);
		}

		return nullptr;
	}

	std::string tag = fmt::format("ZoneActor_{:05}", objectID);
	std::string instName = fmt::format("{}_{}", to_upper_copy(groupElement->name), objectID);

	ActorPtr actor;

	if (pActorDef->GetHierarchicalModelDefinition())
	{
		actor = resourceMgr->CreateHierarchicalActor(tag, pActorDef, objectID, true, true, false, nullptr, instName);
	}
	else if (pActorDef->GetSimpleModelDefinition())
	{
		if (!groupElement->files.empty())
		{
			if (groupElement->litData.empty())
			{
				std::string_view fileName = groupElement->files[0].fileName;
				std::vector<char> buffer;

				if (!m_archive->Get(fileName, buffer))
				{
					EQG_LOG_ERROR("Failed to open {} from TerrainObjectGroupDefinition element {}.", fileName, groupElement->name);
				}
				else
				{
					BufferReader reader(buffer);
					
					uint32_t numRGBs = 0;
					if (!reader.read(numRGBs))
					{
						EQG_LOG_ERROR("Failed to read RGB data from {}.", fileName);
					}
					else
					{
						groupElement->litData.resize(numRGBs);
						if (!reader.read(groupElement->litData.data(), numRGBs))
						{
							EQG_LOG_ERROR("Failed to read RGB data from {}.", fileName);
						}
					}
				}
			}

			actor = resourceMgr->CreateSimpleActor(
				tag,
				pActorDef,
				groupElement->position.yzx,
				groupElement->orientation.yzx,
				groupElement->scale,
				pActorDef->GetSimpleModelDefinition()->GetDefaultCollisionType(),
				pActorDef->GetSimpleModelDefinition()->GetDefaultBoundingRadius(),
				objectID,
				nullptr,
				{ groupElement->litData.data(), groupElement->litData.size() },
				instName);
		}
		else
		{
			actor = resourceMgr->CreateSimpleActor(tag, pActorDef, objectID, true, instName);
		}
	}

	auto terrainObject = std::make_shared<TerrainObject>(groupElement->name, actor, objectID);
	terrainObject->group = group;

	actor->SetTerrainObject(terrainObject.get());
	resourceMgr->AddActor(actor);

	if (!m_usedObjectIDs.contains(objectID))
	{
		m_usedObjectIDs.insert(objectID);
		m_maxObjectID = std::max(m_maxObjectID, objectID);
	}

	return terrainObject;
}

int TerrainSystem::GetNextObjectID()
{
	// Search for an empty ID???
	for (int i = 1; i < m_maxObjectID; ++i)
	{
		if (!m_usedObjectIDs.contains(i))
			return i;
	}

	return ++m_maxObjectID;
}

//============================================================================
//============================================================================

TerrainObject::TerrainObject(std::string_view name, const ActorPtr& pActor, int objectID)
	: m_name(name)
	, m_objectID(objectID)
	, m_actor(pActor)
{
}

void TerrainObject::Update()
{
	
}

//============================================================================

bool TerrainTile::Load(BufferReader& reader, int version)
{
	if (!reader.read(m_tileLoc))
		return false;
	m_tileLoc -= glm::ivec2{ 100000, 100000 };
	if (!reader.read(m_floraSeed))
		return false;

	ResourceManager* resourceMgr = ResourceManager::Get();
	const auto& params = m_terrain->GetParams();

	float tile_start_x = m_terrain->GetZoneMin().x + (m_tileLoc.x - params.min_lng) * params.units_per_vert * params.quads_per_tile;
	float tile_start_y = m_terrain->GetZoneMin().y + (m_tileLoc.y - params.min_lat) * params.units_per_vert * params.quads_per_tile;
	m_tilePos = { tile_start_x, tile_start_y, 0 };
	m_tileTransform = glm::translate(glm::identity<glm::mat4x4>(), m_tilePos);

	m_heightField.resize(m_terrain->GetVertCount());
	m_vertexColor.resize(m_terrain->GetVertCount());
	m_bakedLighting.resize(m_terrain->GetVertCount());
	m_quadFlags.resize(m_terrain->GetQuadCount());

	if (!reader.read(m_heightField.data(), m_terrain->GetVertCount()))
		return false;
	if (!reader.read(m_vertexColor.data(), m_terrain->GetVertCount()))
		return false;
	if (!reader.read(m_bakedLighting.data(), m_terrain->GetVertCount()))
		return false;
	if (!reader.read(m_quadFlags.data(), m_terrain->GetQuadCount()))
		return false;

	bool tile_is_flat = true;
	for (size_t idx = 1; idx < m_heightField.size(); ++idx)
	{
		if (m_heightField[idx] != m_heightField[0])
		{
			tile_is_flat = false;
			break;
		}
	}
	if (tile_is_flat)
	{
		for (size_t idx = 0; idx < m_quadFlags.size(); ++idx)
		{
			if (m_quadFlags[idx] & 0x01) // bmQuadExcluded
				tile_is_flat = false;
		}
	}

	this->m_flat = tile_is_flat;

	if (!reader.read(m_baseWaterLevel))
		return false;

	if (version >= 21)
	{
		if (!reader.read(m_waterDataIndex))
			return false;

		if (!reader.read(m_hasWaterSheet))
			return false;

		if (m_hasWaterSheet)
		{
			if (!reader.read_multiple(m_waterSheetMinX, m_waterSheetMaxX, m_waterSheetMinY, m_waterSheetMaxY))
				return false;

			std::string name = fmt::format("WS_{}_{}", m_tileLoc.x + 100000, m_tileLoc.y + 100000);

			auto p_water_sheet = std::make_shared<WaterSheet>(m_terrain, name, m_terrain->GetWaterSheetData(m_waterDataIndex));
			p_water_sheet->m_minX = tile_start_x + m_waterSheetMinX;
			p_water_sheet->m_maxX = tile_start_x + m_waterSheetMaxX;
			p_water_sheet->m_minY = tile_start_y + m_waterSheetMinY;
			p_water_sheet->m_maxY = tile_start_y + m_waterSheetMaxY;
			p_water_sheet->m_zHeight = m_baseWaterLevel;

			m_terrain->m_waterSheets.push_back(p_water_sheet);

			m_waterSheet = p_water_sheet.get();
		}
	}

	if (!reader.read(m_lavaLevel))
		return false;

	// Ecosystems (texture layers). The first is the base; the rest carry a coverage mask.
	uint32_t layer_count = 0;
	if (!reader.read(layer_count))
		return false;

	for (uint32_t layer = 0; layer < layer_count; ++layer)
	{
		const char* eco_name = reader.read_cstr();

		TerrainTileEcosystem tileEco;
		if (layer > 0)
		{
			tileEco.maskSize = reader.read<uint32_t>();
			const uint32_t maskBytes = tileEco.maskSize * tileEco.maskSize;
			const uint8_t* mask_bytes = reader.read_array<uint8_t>(maskBytes);
			if (maskBytes > 0 && !mask_bytes)
				return false;
			if (maskBytes > 0)
				tileEco.mask.assign(mask_bytes, mask_bytes + maskBytes);
		}

		// Unknown or layerless ecosystems are dropped; the first remaining one acts as the base.
		tileEco.ecosystem = m_terrain->GetEcosystem(eco_name ? eco_name : "");
		if (tileEco.ecosystem)
			m_ecosystems.push_back(std::move(tileEco));
	}

	// Load object instances
	if (version >= 3)
	{
		int num_objects;
		if (!reader.read(num_objects))
			return false;

		for (int j = 0; j < num_objects; ++j)
		{
			std::string model_name;
			if (!reader.read(model_name))
				return false;

			std::string eco_name;
			if (version >= 6)
			{
				if (!reader.read(eco_name))
					return false;
			}

			glm::ivec2 loc;
			glm::vec3 pos, rot, scale;
			if (!reader.read_multiple(loc, pos, rot, scale))
				return false;
			loc -= glm::ivec2{ 100000, 100000 };

			uint8_t shade_factor = 255;
			if (version >= 16)
			{
				if (!reader.read(shade_factor))
					return false;
			}

			int object_id = -1;
			if (version >= 22)
			{
				if (!reader.read(object_id))
					return false;
			}

			if (auto obj = m_terrain->CreateTerrainObject(model_name, object_id))
			{
				obj->ecosystem = eco_name;
				obj->shadeFactor = shade_factor;
				obj->position = GetPosInTile(pos);
				obj->orientation = glm::radians(rot);
				obj->scale = scale;

				obj->m_actor->SetPosition(obj->position.yzx);
				obj->m_actor->SetOrientation(obj->orientation.yzx);
				obj->m_actor->SetScale(obj->scale.x);

				m_objects.push_back(obj);
			}
		}
	}

	// Load areas
	if (version >= 4)
	{
		uint32_t areas_count = 0;
		if (!reader.read(areas_count))
			return false;

		for (uint32_t j = 0; j < areas_count; ++j)
		{
			std::string name, shape;
			uint32_t type = 0;
			glm::ivec2 loc;
			glm::vec3 pos, rot, scale, size;

			if (!reader.read_multiple(name, type, shape))
				return false;

			if (!reader.read_multiple(loc, pos, rot, scale, size))
				return false;
			loc -= glm::ivec2{ 100000, 100000 };

			std::shared_ptr<TerrainArea> area = std::make_shared<TerrainArea>(name,
				GetPosInTile(pos).yzx, glm::radians(rot).yzx, size.yzx, type);

			// Is scale always 1?
			if (scale != glm::vec3(1.0f, 1.0f, 1.0f))
			{
				EQG_LOG_WARN("Area with scale not handled");
			}

			m_areas.push_back(area);
		}
	}

	if (version >= 7)
	{
		uint32_t numLights;
		if (!reader.read(numLights))
			return false;

		for (uint32_t j = 0; j < numLights; ++j)
		{
			std::string name, definitionName;
			bool isStatic;
			glm::ivec2 loc;
			glm::vec3 pos, rot, scale;
			float radius;

			if (!reader.read_multiple(name, definitionName, isStatic, loc, pos, rot, scale, radius))
				return false;
			loc -= glm::ivec2{ 100000, 100000 };

			TerrainLightDefinitionPtr pLightDef = m_terrain->GetLightDefinition(definitionName);

			TerrainLightPtr newLight = std::make_shared<TerrainLight>(name, pLightDef);
			newLight->SetRadius(radius);
			newLight->SetStatic(isStatic);
			newLight->SetPosition(GetPosInTile(pos));
			newLight->SetOrientation(glm::radians(rot));
			newLight->SetScale(scale);

			m_lights.push_back(newLight);
		}
	}

	// Load object groups
	if (version >= 15)
	{
		uint32_t numGroups;
		if (!reader.read(numGroups))
			return false;

		for (uint32_t groupInndex = 0; groupInndex < numGroups; ++groupInndex)
		{
			std::string groupName;
			TerrainLoc loc;
			float zOffset;

			if (!reader.read_multiple(groupName, loc, zOffset))
				return false;

			TerrainObjectGroupPtr group = std::make_shared<TerrainObjectGroup>(this, loc, zOffset);
			//group->name = groupName;
			//group->position = m_tilePos + glm::vec3(pos.x, pos.y, pos.z + (scale.z * zOffset));
			//group->orientation = glm::radians(rot);
			//group->scale = scale;

			//group->transform = glm::scale(glm::translate(glm::identity<glm::mat4x4>(), group->position), group->scale);
			//group->transform *= glm::mat4_cast(glm::quat{ group->orientation });

			if (auto pGroupDef = m_terrain->GetObjectGroupDefinition(groupName))
			{
				group->Initialize(pGroupDef);
			}

			// Keep the group even if we lack a definition. At least this way we can show a marker or something.
			m_groups.push_back(group);
		}
	}

	return true;
}

//============================================================================

TerrainObjectGroup::TerrainObjectGroup(TerrainTile* tile, const TerrainLoc& loc, float zOffset)
	: m_position(glm::vec3(loc.position.x, loc.position.y, loc.position.z))
	, m_orientation(glm::radians(loc.orientation))
	, m_scale(loc.scale)
	, m_tile(tile)
	, m_zOffset(zOffset)
{
}

void TerrainObjectGroup::Initialize(TerrainObjectGroupDefinition* definition)
{
	m_definition = definition;

	if (!m_definition)
		return;

	glm::mat4x4 tileRotation = glm::toMat4(glm::quat{ m_orientation });
	glm::vec3 tileWorldPos = m_tile->GetWorldPos(m_position);

	m_objects.reserve(definition->objects.size());
	for (const auto& object : definition->objects)
	{
		if (auto newObject = m_tile->m_terrain->CreateTerrainObject(object.get(), this))
		{
			newObject->m_name = to_upper_copy(object->name) + "_ACTORDEF";
			newObject->m_objectID = object->object_id;
			newObject->group = this;
			newObject->position = object->position;
			newObject->orientation = object->orientation;
			newObject->scale = glm::vec3(object->scale);

			glm::vec3 rotatedPosition = tileRotation * glm::vec4(object->position, 1.0f);
			glm::vec3 worldPos = tileWorldPos + rotatedPosition * m_scale.x;
			worldPos.z += m_zOffset * m_scale.x;

			glm::vec3 position = worldPos; /*groupTransform * glm::vec4(newObject->position.yzx, 1.0f);*/
			glm::vec3 orientation = (newObject->orientation + m_orientation) * glm::vec3(1.0f, 1.0f, 1.0f);
			glm::vec3 scale = newObject->scale * m_scale;

			glm::vec3 orientation_degrees = glm::degrees(orientation);

			newObject->m_actor->SetPosition(position.yzx);
			newObject->m_actor->SetOrientation(orientation.yzx);
			newObject->m_actor->SetScale(scale.x);

			m_objects.push_back(newObject);
		}
		else
		{
			EQG_LOG_ERROR("Failed to load terrain object {}", object->name);
		}
	}

	m_areas.reserve(definition->areas.size());
	for (const auto& area : definition->areas)
	{
		glm::vec3 rotatedPosition = tileRotation * glm::vec4(area->position, 1.0f);
		glm::vec3 worldPos = tileWorldPos + rotatedPosition * m_scale.x;
		worldPos.z += m_zOffset * m_scale.x;

		auto newArea = std::make_shared<TerrainArea>(area->name, worldPos.yzx,
			glm::radians(m_orientation + area->orientation).yzx, area->extents.yzx * m_scale);
		newArea->group = this;

		m_areas.push_back(newArea);
	}
}

TerrainTile::TerrainTile(TerrainSystem* terrain_)
	: m_terrain(terrain_)
{
}

TerrainTile::~TerrainTile()
{
}

//============================================================================

bool TerrainObjectGroupDefinitionObjectElement::Load(const std::vector<std::string>& tokens, size_t& k)
{
	while (k < tokens.size())
	{
		const auto& token = tokens[k++];

		if (token == "*END_OBJECT")
		{
			return true;
		}

		if (token == "*NAME")
		{
			if (k + 1 >= tokens.size())
				break;

			name = tokens[k++];
		}
		else if (token == "*POSITION")
		{
			if (k + 2 >= tokens.size())
				break;

			position = { std::stof(tokens[k]), std::stof(tokens[k + 1]), std::stof(tokens[k + 2]) };
			k += 3;
		}
		else if (token == "*ROTATION")
		{
			if (k + 2 >= tokens.size())
				break;

			orientation = glm::radians(glm::vec3{ std::stof(tokens[k]), std::stof(tokens[k + 1]), std::stof(tokens[k + 2]) });
			k += 3;
		}
		else if (token == "*SCALE")
		{
			if (k >= tokens.size())
				break;

			scale = std::stof(tokens[k++]);
		}
		else if (token == "*FILE")
		{
			if (k + 1 >= tokens.size())
				break;

			ElementFile file;
			file.tag = tokens[k++];
			file.fileName = tokens[k++];

			files.push_back(file);
		}
	}

	return false;
}

bool TerrainObjectGroupDefinitionAreaElement::Load(const std::vector<std::string>& tokens, size_t& k)
{
	while (k < tokens.size())
	{
		const auto& token = tokens[k++];

		if (token == "*END_AREA")
		{
			return true;
		}

		if (token == "*NAME")
		{
			if (k + 1 >= tokens.size())
				break;

			name = tokens[k++];
		}
		else if (token == "*POSITION")
		{
			if (k + 3 >= tokens.size())
				break;

			position = { std::stof(tokens[k]), std::stof(tokens[k + 1]), std::stof(tokens[k + 2]) };
			k += 3;
		}
		else if (token == "*ROTATION")
		{
			if (k + 3 >= tokens.size())
				break;

			orientation = glm::radians(glm::vec3{ std::stof(tokens[k]), std::stof(tokens[k + 1]), std::stof(tokens[k + 2]) });
			k += 3;
		}
		else if (token == "*EXTENTS")
		{
			if (k + 1 >= tokens.size())
				break;

			extents = { std::stof(tokens[k]), std::stof(tokens[k + 1]), std::stof(tokens[k + 2]) };
			k += 3;
		}
	}

	return false;
}

bool TerrainObjectGroupDefinition::Load(Archive* archive, const std::string& group_name)
{
	this->name = group_name;
	std::string fileName = group_name + ".tog";

	std::vector<char> tog_buffer;
	if (!archive->Get(fileName, tog_buffer))
	{
		return false;
	}
	
	EQG_LOG_TRACE("Loading terrain object group {}.tog.", group_name);

	std::vector<std::string> tokens = ParseConfigFile(tog_buffer.data(), tog_buffer.size());

	for (size_t k = 0; k < tokens.size();)
	{
		const auto& token = tokens[k++];

		if (token == "*BEGIN_OBJECT")
		{
			auto object = std::make_shared<TerrainObjectGroupDefinitionObjectElement>();

			if (object->Load(tokens, k))
				objects.push_back(object);
		}
		else if (token == "*BEGIN_AREA")
		{
			auto area = std::make_shared<TerrainObjectGroupDefinitionAreaElement>();

			if (area->Load(tokens, k))
				areas.push_back(area);
		}
	}

	return true;

}

//============================================================================

TerrainLightDefinition::TerrainLightDefinition(std::string_view tag)
	: m_tag(tag)
{
}

bool TerrainLightDefinition::Init()
{
	m_definition = ResourceManager::Get()->CreateLightDefinition();

	UpdateLightDefinition();

	return true;
}

bool TerrainLightDefinition::Load(Archive* archive)
{
	std::string fileName = m_tag + ".def";

	std::vector<char> dat_buffer;
	if (!archive->Get(fileName, dat_buffer))
	{
		return false;
	}

	std::vector<std::string> tokens = ParseConfigFile(dat_buffer.data(), dat_buffer.size());
	size_t k = 0;

	while (k < tokens.size())
	{
		const auto* token = &tokens[k++];

		if (*token == "*SKIPFRAMES")
		{
			if (k < tokens.size())
			{
				m_skipFrames = std::stoul(tokens[k++]) != 0;
			}
		}
		else if (*token == "*UPDATEINTERVAL")
		{
			if (k < tokens.size())
			{
				m_updateInterval = std::stoul(tokens[k++]);
			}
		}
		else if (*token == "*FRAME" && k < tokens.size())
		{
			uint32_t color = 0;
			float intensity = 0.0f;

			do
			{
				token = &tokens[k++];

				if (*token == "*COLOR")
				{
					if (k < tokens.size())
					{
						color = (uint32_t)std::stol(tokens[k++]);
					}
				}
				else if (*token == "*INTENSITY")
				{
					if (k < tokens.size())
					{
						intensity = std::stof(tokens[k++]);
					}
				}
			} while (*token != "*END_FRAME" && k < tokens.size());

			if (*token == "*END_FRAME")
			{
				AddFrame(intensity, color);
			}
		}
	}

	m_definition = ResourceManager::Get()->CreateLightDefinition();
	UpdateLightDefinition();

	return true;
}

void TerrainLightDefinition::AddFrame(float intensity, uint32_t color)
{
	m_frames.emplace_back(color, intensity);
}

void TerrainLightDefinition::UpdateLightDefinition()
{
	std::vector<glm::vec3> colors;
	std::vector<float> intensities;

	if (m_frames.empty())
	{
		colors.emplace_back(1.0f, 1.0f, 1.0f);
		intensities.emplace_back(1.0f);
	}
	else
	{
		colors.resize(m_frames.size());
		intensities.resize(m_frames.size());

		for (const TerrainLightFrame& frame : m_frames)
		{
			colors.push_back(glm::vec3{ (frame.color >> 16) & 0xFF, (frame.color >> 8) & 0xFF, frame.color & 0xFF });
			intensities.push_back(frame.intensity);
		}
	}

	m_definition->Init(m_tag, (uint32_t)m_frames.size(), intensities.data(), colors.data(),
		m_currentFrame, m_updateInterval, m_skipFrames);
}

void TerrainLight::UpdateLightInstance()
{
	if (m_light)
	{
		EQG_LOG_ERROR("Already created a light instance for {}!", m_name);
	}
	else
	{
		m_light = ResourceManager::Get()->CreatePointLight(m_name, m_definition->GetDefinition(), m_position.yzx, m_radius);
		ResourceManager::Get()->AddLight(m_light);
	}
}

//============================================================================

WaterSheet::WaterSheet(TerrainSystem* terrain, const std::string& name, const std::shared_ptr<WaterSheetData>& data)
	: m_name(name)
	, m_data(data)
	, m_terrain(terrain)
{
	if (m_data == nullptr)
	{
		m_data = std::make_shared<WaterSheetData>();
	}
}

bool WaterSheet::Init(const std::vector<std::string>& tokens, size_t& k)
{
	while (k < tokens.size())
	{
		const auto& token = tokens[k++];

		if (token == "*END_SHEET")
		{
			break;
		}

		if (!ParseToken(token, tokens, k))
		{
			m_data->ParseToken(token, tokens, k);
		}
	}

	int units_per_tile = static_cast<int>(m_terrain->GetParams().units_per_tile + 0.5f);
	int sheet_start_x = static_cast<int>(m_minX + 0.5f) % units_per_tile;
	int sheet_start_y = static_cast<int>(m_minY + 0.5f) % units_per_tile;

	if (sheet_start_x < 0)
		sheet_start_x += units_per_tile;
	if (sheet_start_y < 0)
		sheet_start_y += units_per_tile;

	m_definitionName = fmt::format("WS_{}_{}_{}_{}_{}_ACTORDEF", m_data->GetIndex(), sheet_start_x, sheet_start_y,
		static_cast<int>(sheet_start_x + m_maxX - m_minX), static_cast<int>(sheet_start_y + m_maxY - m_minY));

	ResourceManager* resourceMgr = ResourceManager::Get();
	ActorDefinitionPtr pActorDef = resourceMgr->Get<ActorDefinition>(m_definitionName);
	if (!pActorDef)
	{
		pActorDef = CreateActorDefinition();
	}

	// Create a simple actor to represent the placement of the model. Place its center in the center of the tile.
	glm::vec2 center = (glm::vec2(m_maxX, m_maxY) - glm::vec2(m_minX, m_minY)) / 2.0f;
	glm::vec3 orientation(0.0f);
	glm::vec3 position = glm::vec3(glm::vec2(m_minX, m_minY) + center, m_zHeight);

	m_actor = resourceMgr->CreateSimpleActor(m_name, pActorDef, position.yzx, orientation.yzx, 1.0f, eCollisionVolumeNone, 1.0f, -1, nullptr, {}, m_name);
	m_actor->GetSimpleModel()->InitBatchInstances();

	resourceMgr->AddActor(m_actor);

	return true;
}

bool WaterSheet::ParseToken(const std::string& token, const std::vector<std::string>& tokens, size_t& k)
{
	if (token == "*MINX")
	{
		if (k < tokens.size())
		{
			m_minX = std::stof(tokens[k++]);
		}

		return true;
	}

	if (token == "*MINY")
	{
		if (k < tokens.size())
		{
			m_minY = std::stof(tokens[k++]);
		}

		return true;
	}
	
	if (token == "*MAXX")
	{
		if (k < tokens.size())
		{
			m_maxX = std::stof(tokens[k++]);
		}

		return true;
	}
	
	if (token == "*MAXY")
	{
		if (k < tokens.size())
		{
			m_maxY = std::stof(tokens[k++]);
		}

		return true;
	}

	if (token == "*ZHEIGHT")
	{
		if (k < tokens.size())
		{
			m_zHeight = std::stof(tokens[k++]);
		}

		return true;
	}

	return false;
}

ActorDefinitionPtr WaterSheet::CreateActorDefinition()
{
	glm::vec2 span = glm::vec2(m_maxX - m_minX, m_maxY - m_minY);
	glm::vec2 half = span * 0.5f;
	glm::ivec2 numQuads;
	int numVertsPerPlane;
	std::vector<SEQMVertex> vertices;
	ResourceManager* resourceMgr = ResourceManager::Get();

	// Generate geometry for the water sheet
	if (m_data->GetIndex() > 0 && m_data->GetIndex() < 10000)
	{
		numQuads = {
			std::max(static_cast<uint32_t>(span.x / m_terrain->GetParams().units_per_vert), 1u),
			std::max(static_cast<uint32_t>(span.y / m_terrain->GetParams().units_per_vert), 1u)
		};
		numVertsPerPlane = (numQuads.x + 1) * (numQuads.y + 1);

		// Vertices are doubled because we create double-sided water quads.
		vertices.resize(numVertsPerPlane * 2);

		glm::vec2 start = {
			fmodf(m_minX, m_terrain->GetParams().units_per_tile),
			fmodf(m_minY, m_terrain->GetParams().units_per_tile)
		};
		if (start.x < 0) start.x += m_terrain->GetParams().units_per_tile;
		if (start.y < 0) start.y += m_terrain->GetParams().units_per_tile;

		float verts_per_tile_divisor = static_cast<float>(m_terrain->GetParams().verts_per_tile - 1);

		for (int indexX = 0; indexX <= numQuads.x; ++indexX)
		{
			for (int indexY = 0; indexY <= numQuads.y; ++indexY)
			{
				glm::vec2 pos = -half + span * (glm::vec2(indexX, indexY) / glm::vec2(numQuads));

				// Upward facing quad
				uint32_t vertexIndex = indexY * (numQuads.x + 1) + indexX;
				SEQMVertex& vertex = vertices[vertexIndex];
				vertex.pos = glm::vec3(pos, 0.0f);
				vertex.uv = glm::round((pos + half + start) / m_terrain->GetParams().units_per_vert) / verts_per_tile_divisor;
				vertex.uv2 = vertex.uv;
				vertex.normal = glm::vec3(0.0f, 0.0f, 1.0f);
				vertex.color = 0xffffffff;

				// Downward facing quad
				SEQMVertex& vertex2 = vertices[numVertsPerPlane + vertexIndex];
				vertex2 = vertex;
				vertex2.normal.z = -1.0f;
			}
		}
	}
	else
	{
		int numQuads_ = std::min<int>(34, static_cast<int>(std::max<float>(half.x, half.y) * 2.0f) / 20) + 1;
		numQuads = glm::vec2(numQuads_, numQuads_);
		numVertsPerPlane = (numQuads.x + 1) * (numQuads.y + 1);

		// Vertices are doubled because we create double-sided water quads.
		vertices.resize(numVertsPerPlane * 2);

		glm::vec2 maxUV = glm::vec2(1.0f);

		if (half.x > half.y)
			maxUV.x = half.y / half.x;
		if (half.y > half.x)
			maxUV.y = half.x / half.y;

		for (int indexX = 0; indexX <= numQuads.x; ++indexX)
		{
			for (int indexY = 0; indexY <= numQuads.y; ++indexY)
			{
				uint32_t vertexIndex = indexY * (numQuads.x + 1) + indexX;
				glm::vec2 ratio = glm::vec2(indexX, indexY) / glm::vec2(numQuads);

				// Upward facing quad
				SEQMVertex& vertex = vertices[vertexIndex];
				vertex.pos = glm::vec3(-half + span * ratio, 0.0f);
				vertex.uv = maxUV * ratio;
				vertex.uv2 = vertex.uv;
				vertex.normal = glm::vec3(0.0f, 0.0f, 1.0f);
				vertex.color = 0xffffffff;

				// Downward facing quad
				SEQMVertex& vertex2 = vertices[numVertsPerPlane + vertexIndex];
				vertex2 = vertex;
				vertex2.normal.z = -1.0f;
			}
		}
	}

	// double the vertices for double-sided quads
	uint32_t numFacesPerPlane = numQuads.x * numQuads.y * 2;
	std::vector<SEQMFace> faces(numFacesPerPlane * 2);

	for (int indexX = 0; indexX < numQuads.x; ++indexX)
	{
		for (int indexY = 0; indexY < numQuads.y; ++indexY)
		{
			uint32_t indices[4];
			indices[0] = indexX + indexY * (numQuads.x + 1);
			indices[1] = indices[0] + 1;
			indices[2] = indices[0] + numQuads.x + 2;
			indices[3] = indices[0] + numQuads.x + 1;

			// Quad 1, Triangle 1: indices 0, 1, 2
			uint32_t faceIndex = 2 * (indexX + indexY * numQuads.x);
			SEQMFace& face = faces[faceIndex];
			face.vertices[0] = indices[0];
			face.vertices[1] = indices[1];
			face.vertices[2] = indices[2];
			face.material = 0;
			face.flags = EQG_FACEFLAG_PASSABLE;

			// Quad 1, Triangle 2: indices 0, 2, 3
			SEQMFace& face2 = faces[faceIndex + 1];
			face2.vertices[0] = indices[0];
			face2.vertices[1] = indices[2];
			face2.vertices[2] = indices[3];
			face2.material = 0;
			face2.flags = EQG_FACEFLAG_PASSABLE;

			// Quad 2, Triangle 1: indices 0, 2, 1
			SEQMFace& face3 = faces[faceIndex + numFacesPerPlane];
			face3.vertices[0] = numVertsPerPlane + indices[0];
			face3.vertices[1] = numVertsPerPlane + indices[2];
			face3.vertices[2] = numVertsPerPlane + indices[1];
			face3.material = 0;
			face3.flags = EQG_FACEFLAG_PASSABLE;

			// Quad 2, Triangle 2: indices 0, 3, 2
			SEQMFace& face4 = faces[faceIndex + numFacesPerPlane + 1];
			face4.vertices[0] = numVertsPerPlane + indices[0];
			face4.vertices[1] = numVertsPerPlane + indices[3];
			face4.vertices[2] = numVertsPerPlane + indices[2];
			face4.material = 0;
			face4.flags = EQG_FACEFLAG_PASSABLE;
		}
	}

	// Generate a simple model definition.
	MaterialPalettePtr palette = std::make_shared<MaterialPalette>("", 1);
	palette->SetMaterial(0, m_data->CreateMaterial());
	std::string tag = fmt::format("{}_SMD", m_name);

	// Create a SimpleModelDefinition from the liquid data
	SimpleModelDefinitionPtr pModelDef = resourceMgr->CreateSimpleModelDefinition();
	if (!pModelDef->InitFromEQMData(tag, std::move(vertices), std::move(faces), {}, {}, palette))
	{
		EQG_LOG_ERROR("Failed to create Simple Model Definition from water sheet. tag={}", tag);
		return nullptr;
	}

	resourceMgr->Add(pModelDef);

	// Create an ActorDefinition to represent the model.
	ActorDefinitionPtr pActorDef = std::make_shared<ActorDefinition>(m_definitionName, pModelDef);
	resourceMgr->Add(pActorDef);

	return pActorDef;
}

WaterSheetData::WaterSheetData(uint32_t index)
	: m_index(index)
{
}

bool WaterSheetData::Init(const std::vector<std::string>& tokens, size_t& k)
{
	while (k < tokens.size())
	{
		const auto& token = tokens[k++];

		if (token == "*ENDWATERSHEETDATA")
		{
			break;
		}

		ParseToken(token, tokens, k);
	}

	return true;
}

bool WaterSheetData::ParseToken(const std::string& token, const std::vector<std::string>& tokens, size_t& k)
{
	if (token == "*INDEX")
	{
		if (k < tokens.size())
		{
			m_index = (uint32_t)std::stoul(tokens[k++]);
		}

		return true;
	}

	if (token == "*FRESNELBIAS")
	{
		if (k < tokens.size())
		{
			m_fresnelBias = std::stof(tokens[k++]);
		}

		return true;
	}
	
	if (token == "*FRESNELPOWER")
	{
		if (k < tokens.size())
		{
			m_fresnelPower = std::stof(tokens[k++]);
		}

		return true;
	}

	if (token == "*REFLECTIONAMOUNT")
	{
		if (k < tokens.size())
		{
			m_reflectionAmount = std::stof(tokens[k++]);
		}

		return true;
	}

	if (token == "*UVSCALE")
	{
		if (k < tokens.size())
		{
			m_uvScale = std::stof(tokens[k++]);
		}

		return true;
	}

	if (token == "*REFLECTIONCOLOR")
	{
		if (k + 3 < tokens.size())
		{
			m_reflectionColor = glm::vec4(
				std::stof(tokens[k]),
				std::stof(tokens[k+1]),
				std::stof(tokens[k+2]),
				std::stof(tokens[k+3])
			);
			k += 4;
		}

		return true;
	}
	
	if (token == "*WATERCOLOR1")
	{
		if (k + 3 < tokens.size())
		{
			m_waterColor1 = glm::vec4(
				std::stof(tokens[k]),
				std::stof(tokens[k + 1]),
				std::stof(tokens[k + 2]),
				std::stof(tokens[k + 3])
			);
			k += 4;
		}

		return true;
	}
	
	if (token == "*WATERCOLOR2")
	{
		if (k + 3 < tokens.size())
		{
			m_waterColor2 = glm::vec4(
				std::stof(tokens[k]),
				std::stof(tokens[k + 1]),
				std::stof(tokens[k + 2]),
				std::stof(tokens[k + 3])
			);
			k += 4;
		}

		return true;
	}
	
	if (token == "*NORMALMAP")
	{
		if (k < tokens.size())
		{
			m_normalMap = tokens[k++];
		}
		
		return true;
	}

	if (token == "*ENVIRONMENTMAP")
	{
		if (k < tokens.size())
		{
			m_environmentMap = tokens[k++];
		}

		return true;
	}

	return false;
}

MaterialPtr WaterSheetData::CreateMaterial()
{
	if (m_material)
	{
		return m_material;
	}

	m_material = std::make_shared<Material>();

	SMaterialInfo info;
	info.tag = fmt::format("WS{}_MAT", m_index);
	info.type = MaterialType_AlphaWater;

	info.params.emplace_back("e_TextureDiffuse0", "Resources\\WaterSwap\\water_c.bmp");
	info.params.emplace_back("e_TextureNormal0", m_normalMap);
	info.params.emplace_back("e_TextureEnvironment0", m_environmentMap);
	info.params.emplace_back("e_fFresnelBias", m_fresnelBias);
	info.params.emplace_back("e_fFresnelPower", m_fresnelPower);
	info.params.emplace_back("e_fReflectionAmount", m_reflectionAmount);
	info.params.emplace_back("e_fReflectionColor", m_reflectionColor);
	info.params.emplace_back("e_fWaterColor1", m_waterColor1);
	info.params.emplace_back("e_fWaterColor2", m_waterColor2);
	info.params.emplace_back("e_fUVScale", m_uvScale);

	m_material->InitFromMaterialInfo(info);
	ResourceManager::Get()->Add(info.tag, m_material);

	return m_material;
}

} // namespace eqg
