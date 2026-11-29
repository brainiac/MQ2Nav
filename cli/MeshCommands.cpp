//
// MeshCommands.cpp
//
// Implementation of the MeshTool commands.
//

#include "MeshCommands.h"

#include "common/NavMesh.h"
#include "common/NavMeshData.h"

#include "DetourNavMesh.h"
#include "fmt/format.h"
#include "rapidjson/prettywriter.h"
#include "rapidjson/reader.h"
#include "rapidjson/stringbuffer.h"
#include "rapidjson/writer.h"
#include "spdlog/spdlog.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <concepts>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

using JsonWriter = rapidjson::Writer<rapidjson::StringBuffer>;

struct MeshSetting
{
	const std::string_view name;
	const float NavMeshConfig::* field;
};

static constexpr MeshSetting s_settings[] =
{
	{ .name = "tileSize", .field = &NavMeshConfig::tileSize },
	{ .name = "cellSize", .field = &NavMeshConfig::cellSize },
	{ .name = "cellHeight", .field = &NavMeshConfig::cellHeight },
	{ .name = "agentHeight", .field = &NavMeshConfig::agentHeight },
	{ .name = "agentRadius", .field = &NavMeshConfig::agentRadius },
	{ .name = "agentMaxClimb", .field = &NavMeshConfig::agentMaxClimb },
	{ .name = "agentMaxSlope", .field = &NavMeshConfig::agentMaxSlope },
	{ .name = "regionMinSize", .field = &NavMeshConfig::regionMinSize },
	{ .name = "regionMergeSize", .field = &NavMeshConfig::regionMergeSize },
	{ .name = "edgeMaxLen", .field = &NavMeshConfig::edgeMaxLen },
	{ .name = "edgeMaxError", .field = &NavMeshConfig::edgeMaxError },
	{ .name = "vertsPerPoly", .field = &NavMeshConfig::vertsPerPoly },
	{ .name = "detailSampleDist", .field = &NavMeshConfig::detailSampleDist },
	{ .name = "detailSampleMaxError", .field = &NavMeshConfig::detailSampleMaxError },
};

// By default, rounds to the nearest 1/scale.
template <std::floating_point T>
static T Round(T value, std::type_identity_t<T> scale = 10)
{
	return std::round(value * scale) / scale;
}

// Mesh coordinates are (x, y, z) with y up. /loc prints (y, x, z), which is mesh (z, x, y).
static std::string LocText(const glm::vec3& p)
{
	return fmt::format("{:.1f}, {:.1f}, {:.1f}", p.z, p.x, p.y);
}

// Everything is written compact with JsonWriter, so the helpers below only need one writer type.
// This re-indents a finished document when pretty output is wanted.
static std::string FormatJson(const rapidjson::StringBuffer& buffer, bool pretty)
{
	if (!pretty)
		return buffer.GetString();

	rapidjson::StringBuffer out;
	rapidjson::PrettyWriter<rapidjson::StringBuffer> writer(out);
	rapidjson::StringStream in(buffer.GetString());
	rapidjson::Reader reader;
	reader.Parse<rapidjson::kParseFullPrecisionFlag>(in, writer);
	return out.GetString();
}

static void WritePos(JsonWriter& w, const glm::vec3& p)
{
	w.StartArray();
	w.Double(Round<double>(p.z));
	w.Double(Round<double>(p.x));
	w.Double(Round<double>(p.y));
	w.EndArray();
}

static void WriteVec(JsonWriter& w, const glm::vec3& p)
{
	w.StartArray();
	w.Double(p.x);
	w.Double(p.y);
	w.Double(p.z);
	w.EndArray();
}

static void WriteSettings(JsonWriter& w, const NavMeshConfig& config)
{
	w.StartObject();
	{
		for (const MeshSetting& setting : s_settings)
		{
			w.Key(setting.name.data(), static_cast<uint32_t>(setting.name.length()));
			w.Double(Round<double>(config.*setting.field, 10000));
		}

		w.Key("partitionType");
		w.Int(static_cast<int>(config.partitionType));
	}
	w.EndObject();
}

static std::unique_ptr<NavMesh> LoadMesh(const std::string& path, std::string& error)
{
	std::error_code ec;
	if (!fs::is_regular_file(path, ec))
	{
		error = fmt::format("Missing navmesh file: {}", path);
		return nullptr;
	}

	std::unique_ptr<NavMesh> navMesh = std::make_unique<NavMesh>();
	switch (navMesh->LoadNavMeshFile(path))
	{
	case NavMesh::LoadResult::Success:
		break;
	case NavMesh::LoadResult::Corrupt:
		error = fmt::format("Navmesh is corrupt: {}", path);
		return nullptr;
	case NavMesh::LoadResult::VersionMismatch:
		error = fmt::format("Navmesh has an incompatible version: {}", path);
		return nullptr;
	case NavMesh::LoadResult::OutOfMemory:
		error = fmt::format("Out of memory loading: {}", path);
		return nullptr;

	case NavMesh::LoadResult::None:
	case NavMesh::LoadResult::MissingFile:
	case NavMesh::LoadResult::ZoneMismatch:
	default:
		error = fmt::format("Navmesh could not be loaded: {}", path);
		return nullptr;
	}

	if (!navMesh->GetNavMesh())
	{
		error = fmt::format("Navmesh has no tiles: {}", path);
		return nullptr;
	}

	return navMesh;
}

template <typename Fn>
static void ForEachTile(const dtNavMesh* mesh, const Fn& fn)
{
	for (int i = 0; i < mesh->getMaxTiles(); ++i)
	{
		const dtMeshTile* tile = mesh->getTile(i);
	
		if (tile && tile->header)
		{
			fn(tile);
		}
	}
}

struct MeshCounts
{
	int tiles = 0;
	int polys = 0;
	double walkableArea = 0;
};

static MeshCounts CountMesh(const dtNavMesh* mesh)
{
	MeshCounts counts;

	ForEachTile(mesh, [&](const dtMeshTile* tile)
	{
		++counts.tiles;
		counts.polys += tile->header->polyCount;
		for (int p = 0; p < tile->header->polyCount; ++p)
		{
			const dtPoly& poly = tile->polys[p];
			if (poly.getType() == DT_POLYTYPE_OFFMESH_CONNECTION || (poly.flags & +PolyFlags::Disabled))
				continue;

			float sum = 0;
			for (int v = 0; v < poly.vertCount; ++v)
			{
				const float* a = &tile->verts[poly.verts[v] * 3];
				const float* b = &tile->verts[poly.verts[(v + 1) % poly.vertCount] * 3];
				sum += a[0] * b[2] - b[0] * a[2];
			}

			counts.walkableArea += std::fabs(sum) * 0.5;
		}
	});

	return counts;
}

//----------------------------------------------------------------------------

int ValidateMesh(const std::string& meshPath, bool json, bool pretty)
{
	std::string error;
	auto navMesh = LoadMesh(meshPath, error);
	if (!navMesh)
	{
		SPDLOG_ERROR("{}", error);
		return 1;
	}

	const MeshCounts counts = CountMesh(navMesh->GetNavMesh().get());
	if (counts.tiles == 0)
	{
		SPDLOG_ERROR("Navmesh has no tiles: {}", meshPath);
		return 1;
	}
	if (!navMesh->GetNavMeshQuery())
	{
		SPDLOG_ERROR("Failed to create navmesh query: {}", meshPath);
		return 1;
	}

	if (json)
	{
		rapidjson::StringBuffer buffer;
		JsonWriter w(buffer);
		w.StartObject();
		{
			w.Key("ok");
			w.Bool(true);

			w.Key("mesh");
			w.String(meshPath.c_str());

			w.Key("headerVersion");
			w.Int(navMesh->GetHeaderVersion());

			w.Key("tiles");
			w.Int(counts.tiles);

			w.Key("polys");
			w.Int(counts.polys);

			w.Key("walkableArea");
			w.Double(std::round(counts.walkableArea));

			w.Key("connections");
			w.Uint64(navMesh->GetConnectionCount());

			w.Key("volumes");
			w.Uint64(navMesh->GetConvexVolumeCount());

			w.Key("settings");
			WriteSettings(w, navMesh->GetNavMeshConfig());
		}
		w.EndObject();

		fmt::print("{}\n", FormatJson(buffer, pretty));
	}
	else
	{
		fmt::print("{}: valid\n", meshPath);
		fmt::print("  version {}, {} tiles, {} polygons, walkable area {:.0f}\n",
			navMesh->GetHeaderVersion(), counts.tiles, counts.polys, counts.walkableArea);
		fmt::print("  {} off-mesh connections, {} convex volumes\n",
			navMesh->GetConnectionCount(), navMesh->GetConvexVolumeCount());
	}
	return 0;
}

//----------------------------------------------------------------------------

int ExportMesh(const std::string& meshPath, const std::string& outPath, bool json, bool pretty)
{
	std::string error;
	auto navMesh = LoadMesh(meshPath, error);
	if (!navMesh)
	{
		SPDLOG_ERROR("{}", error);
		return 1;
	}

	std::vector<const PolyAreaType*> areas(navMesh->GetPolyAreas().begin(), navMesh->GetPolyAreas().end());
	std::ranges::sort(areas, [](const PolyAreaType* a, const PolyAreaType* b) { return a->id < b->id; });

	rapidjson::StringBuffer fileBuffer;
	JsonWriter w(fileBuffer);

	w.StartObject();
	{
		w.Key("schemaVersion");
		w.Int(1);

		w.Key("sourceMesh");
		w.String(meshPath.c_str());

		w.Key("headerVersion");
		w.Int(navMesh->GetHeaderVersion());

		w.Key("settings");
		WriteSettings(w, navMesh->GetNavMeshConfig());


		w.Key("connections");
		w.StartArray();
		for (const auto& c : navMesh->GetConnections())
		{
			w.StartObject();
			{
				w.Key("name");
				w.String(c->name.c_str());

				w.Key("start");
				WriteVec(w, c->start);

				w.Key("end");
				WriteVec(w, c->end);

				w.Key("bidirectional");
				w.Bool(c->bidirectional);

				w.Key("area");
				w.Uint(c->areaType);

				w.Key("type");
				w.Uint(static_cast<uint32_t>(c->type));
			}
			w.EndObject();
		}
		w.EndArray();

		w.Key("volumes");
		w.StartArray();
		for (const auto& v : navMesh->GetConvexVolumes())
		{
			w.StartObject();
			{
				w.Key("name");
				w.String(v->name.c_str());

				w.Key("verts");
				w.StartArray();
				for (const glm::vec3& p : v->verts)
					WriteVec(w, p);

				w.EndArray();

				w.Key("hmin");
				w.Double(v->hmin);

				w.Key("hmax");
				w.Double(v->hmax);

				w.Key("area");
				w.Uint(v->areaType);
			}
			w.EndObject();
		}
		w.EndArray();

		w.Key("areas");
		w.StartArray();
		for (const PolyAreaType* a : areas)
		{
			w.StartObject();
			{
				w.Key("id");
				w.Uint(a->id);

				w.Key("name");
				w.String(a->name.c_str());

				w.Key("cost");
				w.Double(a->cost);

				w.Key("flags");
				w.Uint(a->flags);

				w.Key("color");
				w.Uint(a->color);

				w.Key("selectable");
				w.Bool(a->selectable);
			}
			w.EndObject();
		}
		w.EndArray();
	}
	w.EndObject();

	try
	{
		const fs::path out = fs::absolute(outPath);
		if (out.has_parent_path())
		{
			fs::create_directories(out.parent_path());
		}

		// Close explicitly so a failure to flush the buffered data is reported.
		std::ofstream file(out, std::ios::binary);
		file << FormatJson(fileBuffer, true) << "\n";
		file.close();

		if (file.fail())
		{
			SPDLOG_ERROR("Could not write: {}", outPath);
			return 1;
		}
	}
	catch (const std::exception& e)
	{
		SPDLOG_ERROR("Failed to open file: {}: {}", outPath, e.what());
		return 1;
	}

	if (json)
	{
		rapidjson::StringBuffer buffer;
		JsonWriter j(buffer);
		j.StartObject();
		j.Key("ok"); j.Bool(true);
		j.Key("out"); j.String(outPath.c_str());
		j.Key("connections"); j.Uint64(navMesh->GetConnectionCount());
		j.Key("volumes"); j.Uint64(navMesh->GetConvexVolumeCount());
		j.Key("areas"); j.Uint64(areas.size());
		j.EndObject();
		fmt::print("{}\n", FormatJson(buffer, pretty));
	}
	else
	{
		fmt::print("Exported {} off-mesh connections, {} convex volumes and {} area types to {}\n",
			navMesh->GetConnectionCount(), navMesh->GetConvexVolumeCount(), areas.size(), outPath);
	}
	return 0;
}

//----------------------------------------------------------------------------

// boost::hash_combine
inline std::size_t combine(std::size_t seed, std::size_t h) noexcept
{
	seed ^= h + 0x9e3779b9 + (seed << 6U) + (seed >> 2U);
	return seed;
}

struct TileKey
{
	int x;
	int y;
	int layer;

	auto operator<=>(const TileKey&) const = default;
};

struct TileKeyHash
{
	std::size_t operator()(const TileKey& k) const noexcept
	{
		const std::hash<int> h;
		return combine(combine(h(k.x), h(k.y)), h(k.layer));
	}
};

struct TileInfo
{
	size_t signature;
	std::array<float, 4> bounds; // min x, min z, max x, max z
};

using TileMap = std::unordered_map<TileKey, TileInfo, TileKeyHash>;

// Hashes each tile's vertex positions (rounded to 0.1) and its polygons: vertex indices, area and
// flags. Vertices that move only slightly can still change the hash if they cross a rounding step.
static TileMap TileSignatures(const dtNavMesh& mesh)
{
	TileMap out;

	ForEachTile(&mesh, [&](const dtMeshTile* tile)
	{
		std::size_t hash = std::hash<int>{}(tile->header->polyCount);

		for (int v = 0; v < tile->header->vertCount * 3; ++v)
		{
			hash = combine(hash, std::hash<float>{}(Round(tile->verts[v])));
		}

		for (int p = 0; p < tile->header->polyCount; ++p)
		{
			const dtPoly& poly = tile->polys[p];

			hash = combine(hash, std::hash<int>{}(poly.getArea()));
			hash = combine(hash, std::hash<int>{}(poly.flags));
			hash = combine(hash, std::hash<int>{}(poly.vertCount));

			for (int v = 0; v < poly.vertCount; ++v)
			{
				hash = combine(hash, std::hash<int>{}(poly.verts[v]));
			}
		}

		out[{ .x = tile->header->x, .y = tile->header->y, .layer = tile->header->layer }] =
		{
			.signature = hash,
			.bounds = { tile->header->bmin[0], tile->header->bmin[2], tile->header->bmax[0], tile->header->bmax[2] }
		};
	});
	return out;
}

// How far apart two volume outlines are: the largest distance between corresponding vertices, using
// whichever starting vertex and winding order lines them up best. Empty if the vertex counts differ.
static std::optional<float> OutlineDistance(const ConvexVolume& a, const ConvexVolume& b)
{
	const size_t count = a.verts.size();
	if (count != b.verts.size())
		return std::nullopt;

	if (count == 0)
		return 0.0f;

	float best = std::numeric_limits<float>::max();

	for (size_t shift = 0; shift < count; ++shift)
	{
		for (int dir : { 1, -1 })
		{
			float worst = 0.0f;
			for (size_t v = 0; v < count; ++v)
			{
				const size_t k = (shift + count + dir * static_cast<long long>(v)) % count;
				worst = std::max(worst, glm::distance(a.verts[v], b.verts[k]));
			}

			best = std::min(best, worst);
		}
	}

	return best;
}

template <typename T>
struct ItemDiff
{
	std::vector<const T*> removed;
	std::vector<const T*> changed;
	std::vector<const T*> added;
};

// Matches old items to new items and sorts them into removed, changed and added. Two items can match
// if distance() returns a value within tolerance. The closest pairs are matched first, so an item that
// didn't move keeps its match even if a nearby item is also within tolerance. Each item is matched at
// most once. Old items with no match are removed, new items with no match are added, and matched
// items are changed if isChanged() returns true.
template <typename T, typename DistanceFn, typename ChangedFn>
static ItemDiff<T> DiffItems(
	const std::vector<std::unique_ptr<T>>& oldItems,
	const std::vector<std::unique_ptr<T>>& newItems,
	float tolerance,
	const DistanceFn& distance,
	const ChangedFn& isChanged)
{
	struct Candidate
	{
		float distance;
		size_t oldIndex;
		size_t newIndex;
	};

	std::vector<Candidate> candidates;

	for (size_t o = 0; o < oldItems.size(); ++o)
	{
		for (size_t n = 0; n < newItems.size(); ++n)
		{
			const std::optional<float> d = distance(*oldItems[o], *newItems[n]);
			if (d && *d <= tolerance)
			{
				candidates.emplace_back(*d, o, n);
			}
		}
	}

	std::ranges::stable_sort(candidates, {}, &Candidate::distance);

	std::vector<const T*> matchOf(oldItems.size(), nullptr);
	std::vector<bool> newUsed(newItems.size(), false);

	for (const Candidate& c : candidates)
	{
		if (!matchOf[c.oldIndex] && !newUsed[c.newIndex])
		{
			matchOf[c.oldIndex] = newItems[c.newIndex].get();
			newUsed[c.newIndex] = true;
		}
	}

	ItemDiff<T> result;

	for (size_t o = 0; o < oldItems.size(); ++o)
	{
		if (!matchOf[o])
		{
			result.removed.push_back(oldItems[o].get());
		}
		else if (isChanged(*oldItems[o], *matchOf[o]))
		{
			result.changed.push_back(oldItems[o].get());
		}
	}

	for (size_t n = 0; n < newItems.size(); ++n)
	{
		if (!newUsed[n])
		{
			result.added.push_back(newItems[n].get());
		}
	}

	return result;
}

// How far apart two connections are: the larger of the start-to-start and end-to-end distances. A
// two-way connection covers both directions, so if either one is two-way, the ends are also compared
// swapped and the smaller result is used.
static float LinkDistance(const OffMeshConnection& o, const OffMeshConnection& n)
{
	const float d = std::max(glm::distance(o.start, n.start), glm::distance(o.end, n.end));

	if (!o.bidirectional && !n.bidirectional)
	{
		return d;
	}

	const float swapped = std::max(glm::distance(o.start, n.end), glm::distance(o.end, n.start));
	return std::min(d, swapped);
}

static bool LinkChanged(const OffMeshConnection& o, const OffMeshConnection& n)
{
	return o.bidirectional != n.bidirectional
		|| o.areaType != n.areaType
		|| o.name != n.name
		|| o.type != n.type;
}

// How far apart two volumes are: the largest of the outline distance (see OutlineDistance) and the
// differences in hmin and hmax. Empty if the vertex counts differ.
static std::optional<float> VolumeDistance(const ConvexVolume& o, const ConvexVolume& n)
{
	const std::optional<float> outline = OutlineDistance(o, n);
	if (!outline)
	{
		return std::nullopt;
	}

	return std::max({ *outline, std::fabs(n.hmin - o.hmin), std::fabs(n.hmax - o.hmax) });
}

static bool VolumeChanged(const ConvexVolume& o, const ConvexVolume& n)
{
	return o.areaType != n.areaType || o.name != n.name;
}

static void WriteLinks(JsonWriter& w, const char* key, const std::vector<const OffMeshConnection*>& list)
{
	w.Key(key);
	w.StartArray();

	for (const OffMeshConnection* c : list)
	{
		w.StartObject();

		w.Key("name");
		w.String(c->name.c_str());

		w.Key("startPos");
		WritePos(w, c->start);

		w.Key("endPos");
		WritePos(w, c->end);

		w.EndObject();
	}

	w.EndArray();
}

static void WriteVolumes(JsonWriter& w, const char* key, const std::vector<const ConvexVolume*>& list)
{
	w.Key(key);
	w.StartArray();

	for (const ConvexVolume* v : list)
	{
		w.StartObject();

		w.Key("name");
		w.String(v->name.c_str());

		w.Key("area");
		w.Uint(v->areaType);

		w.Key("firstVertPos");
		if (v->verts.empty())
			w.Null();
		else
			WritePos(w, v->verts.front());

		w.EndObject();
	}

	w.EndArray();
}

static void WriteIds(JsonWriter& w, const char* key, const std::vector<int>& ids)
{
	w.Key(key);
	w.StartArray();

	for (int id : ids)
		w.Int(id);

	w.EndArray();
}

int DiffMeshes(const std::string& oldPath, const std::string& newPath, float tolerance,
	bool strict, bool json, bool pretty)
{
	if (!std::isfinite(tolerance) || tolerance < 0)
	{
		SPDLOG_ERROR("Tolerance must be zero or a positive number, got {}", tolerance);
		return 1;
	}

	std::string error;

	std::unique_ptr<NavMesh> oldMesh = LoadMesh(oldPath, error);
	if (!oldMesh)
	{
		SPDLOG_ERROR("{}", error);
		return 1;
	}

	std::unique_ptr<NavMesh> newMesh = LoadMesh(newPath, error);
	if (!newMesh)
	{
		SPDLOG_ERROR("{}", error);
		return 1;
	}

	const std::vector<std::unique_ptr<OffMeshConnection>>& oldLinks = oldMesh->GetConnections();
	const std::vector<std::unique_ptr<OffMeshConnection>>& newLinks = newMesh->GetConnections();

	const ItemDiff<OffMeshConnection> links = DiffItems(oldLinks, newLinks, tolerance, LinkDistance, LinkChanged);
	const std::vector<const OffMeshConnection*>& removedLinks = links.removed;
	const std::vector<const OffMeshConnection*>& changedLinks = links.changed;
	const std::vector<const OffMeshConnection*>& addedLinks = links.added;

	const std::vector<std::unique_ptr<ConvexVolume>>& oldVols = oldMesh->GetConvexVolumes();
	const std::vector<std::unique_ptr<ConvexVolume>>& newVols = newMesh->GetConvexVolumes();

	const ItemDiff<ConvexVolume> volumes = DiffItems(oldVols, newVols, tolerance, VolumeDistance, VolumeChanged);
	const std::vector<const ConvexVolume*>& removedVols = volumes.removed;
	const std::vector<const ConvexVolume*>& changedVols = volumes.changed;
	const std::vector<const ConvexVolume*>& addedVols = volumes.added;

	// Match area types by id.
	std::map<int, const PolyAreaType*> oldAreas;
	std::map<int, const PolyAreaType*> newAreas;

	for (const PolyAreaType* type : oldMesh->GetPolyAreas())
	{
		oldAreas[type->id] = type;
	}
	for (const PolyAreaType* type : newMesh->GetPolyAreas())
	{
		newAreas[type->id] = type;
	}

	std::vector<int> removedAreas;
	std::vector<int> addedAreas;
	std::vector<int> changedAreas;

	for (const auto& [id, a] : oldAreas)
	{
		const auto it = newAreas.find(id);

		if (it == newAreas.end())
		{
			removedAreas.push_back(id);
		}
		else if (*a != *it->second)
		{
			changedAreas.push_back(id);
		}
	}

	for (const auto& id : newAreas | std::views::keys)
	{
		if (!oldAreas.contains(id))
		{
			addedAreas.push_back(id);
		}
	}

	static constexpr float EPSILON = 1e-4f;

	// Compare build settings.
	std::vector<std::tuple<std::string_view, float, float>> settingsChanged;
	for (const MeshSetting& s : s_settings)
	{
		const float a = oldMesh->GetNavMeshConfig().*s.field;
		const float b = newMesh->GetNavMeshConfig().*s.field;

		if (std::fabs(a - b) > EPSILON)
		{
			settingsChanged.emplace_back(s.name, a, b);
		}
	}

	const PartitionType oldPartition = oldMesh->GetNavMeshConfig().partitionType;
	const PartitionType newPartition = newMesh->GetNavMeshConfig().partitionType;

	if (oldPartition != newPartition)
	{
		settingsChanged.emplace_back("partitionType", static_cast<float>(oldPartition), static_cast<float>(newPartition));
	}

	// Compare tile geometry.
	const TileMap oldTiles = TileSignatures(*oldMesh->GetNavMesh());
	const TileMap newTiles = TileSignatures(*newMesh->GetNavMesh());

	size_t tilesOnlyOld = 0;
	size_t tilesOnlyNew = 0;
	std::vector<std::pair<TileKey, TileInfo>> changedTiles;

	for (const auto& [key, info] : oldTiles)
	{
		const auto it = newTiles.find(key);

		if (it == newTiles.end())
		{
			++tilesOnlyOld;
		}
		else if (it->second.signature != info.signature)
		{
			changedTiles.emplace_back(key, info);
		}
	}

	for (const auto& key : newTiles | std::views::keys)
	{
		if (!oldTiles.contains(key))
		{
			++tilesOnlyNew;
		}
	}

	// The report only lists the first 50 changed tiles, so sort them to keep the output stable.
	std::ranges::sort(changedTiles, {}, &std::pair<TileKey, TileInfo>::first);

	const MeshCounts oldCounts = CountMesh(oldMesh->GetNavMesh().get());
	const MeshCounts newCounts = CountMesh(newMesh->GetNavMesh().get());

	const size_t removedItems = removedLinks.size() + removedVols.size() + removedAreas.size();
	const bool geometryChanged = !changedTiles.empty() || tilesOnlyOld > 0 || tilesOnlyNew > 0;
	const bool failed = removedItems > 0 || (strict && (geometryChanged || !settingsChanged.empty()));

	if (json)
	{
		rapidjson::StringBuffer buffer;
		JsonWriter w(buffer);

		w.StartObject();
		{
			w.Key("ok");
			w.Bool(true);

			w.Key("removed");
			w.Uint64(removedItems);

			w.Key("tolerance");
			w.Double(tolerance);

			w.Key("tiles");
			w.StartObject();
			{
				w.Key("old");
				w.Int(oldCounts.tiles);

				w.Key("new");
				w.Int(newCounts.tiles);
			}
			w.EndObject();

			w.Key("polys");
			w.StartObject();
			{
				w.Key("old");
				w.Int(oldCounts.polys);

				w.Key("new");
				w.Int(newCounts.polys);
			}
			w.EndObject();

			w.Key("version");
			w.StartObject();
			{
				w.Key("old");
				w.Int(oldMesh->GetHeaderVersion());

				w.Key("new");
				w.Int(newMesh->GetHeaderVersion());
			}
			w.EndObject();

			w.Key("settingsChanged");
			w.StartArray();
			for (const auto& [name, a, b] : settingsChanged)
			{
				w.StartObject();
				w.Key("setting"); w.String(name.data(), static_cast<uint32_t>(name.length()));
				w.Key("old"); w.Double(a);
				w.Key("new"); w.Double(b);
				w.EndObject();
			}
			w.EndArray();

			w.Key("tileGeometry");
			w.StartObject();
			{
				w.Key("changed");
				w.Uint64(changedTiles.size());

				w.Key("onlyOld");
				w.Uint64(tilesOnlyOld);

				w.Key("onlyNew");
				w.Uint64(tilesOnlyNew);

				w.Key("changedTiles");
				w.StartArray();
				for (size_t i = 0; i < changedTiles.size() && i < 50; ++i)
				{
					const auto& [key, info] = changedTiles[i];
					w.StartObject();
					{
						w.Key("tile");
						w.StartArray();
						{
							w.Int(key.x);
							w.Int(key.y);
						}
						w.EndArray();

						w.Key("layer");
						w.Int(key.layer);
					}
					w.EndObject();
				}
				w.EndArray();
			}
			w.EndObject();

			w.Key("connections");
			w.StartObject();
			{
				w.Key("old");
				w.Uint64(oldLinks.size());

				w.Key("new");
				w.Uint64(newLinks.size());

				WriteLinks(w, "removed", removedLinks);
				WriteLinks(w, "added", addedLinks);
				WriteLinks(w, "changed", changedLinks);
			}
			w.EndObject();

			w.Key("volumes");
			w.StartObject();
			{
				w.Key("old");
				w.Uint64(oldVols.size());

				w.Key("new");
				w.Uint64(newVols.size());

				WriteVolumes(w, "removed", removedVols);
				WriteVolumes(w, "added", addedVols);
				WriteVolumes(w, "changed", changedVols);
			}
			w.EndObject();

			w.Key("areas");
			w.StartObject();
			{
				WriteIds(w, "removed", removedAreas);
				WriteIds(w, "added", addedAreas);
				WriteIds(w, "changed", changedAreas);
			}
			w.EndObject();
		}
		w.EndObject();

		fmt::print("{}\n", FormatJson(buffer, pretty));
	}
	else
	{
		fmt::print(
			"Comparing {}\n"
			"       to {}\n", oldPath, newPath);

		// Off-mesh connections
		fmt::print(
			"Off-mesh connections: {} -> {} ({} removed, {} added, {} changed)\n",
			oldLinks.size(), newLinks.size(),
			removedLinks.size(), addedLinks.size(), changedLinks.size());

		for (const OffMeshConnection* c : removedLinks)
		{
			fmt::print("  removed connection \"{}\" from {} to {}\n",
				c->name, LocText(c->start), LocText(c->end));
		}

		// Convex volumes
		fmt::print("Convex volumes: {} -> {} ({} removed, {} added, {} changed)\n",
			oldVols.size(), newVols.size(),
			removedVols.size(), addedVols.size(), changedVols.size());

		for (const ConvexVolume* v : removedVols)
		{
			fmt::print("  removed volume \"{}\" (area {}) at {}\n",
				v->name, v->areaType, v->verts.empty() ? std::string("(no vertices)") : LocText(v->verts.front()));
		}

		// Area types
		fmt::print("Area types: {} removed, {} added, {} changed\n",
			removedAreas.size(), addedAreas.size(), changedAreas.size());

		// Settings
		if (settingsChanged.empty())
		{
			fmt::print("Settings: unchanged\n");
		}
		else
		{
			fmt::print("Settings:\n");

			for (const auto& [name, a, b] : settingsChanged)
			{
				fmt::print("  {} {} -> {}\n", name, a, b);
			}
		}

		// Tiles
		fmt::print("Tiles: {} -> {}, polygons {} -> {}, {} tiles with changed geometry\n",
			oldCounts.tiles, newCounts.tiles,
			oldCounts.polys, newCounts.polys,
			changedTiles.size() + tilesOnlyOld + tilesOnlyNew);

		if (removedItems > 0)
		{
			fmt::print("Result: {} items removed\n", removedItems);
		}
		else if (failed)
		{
			fmt::print("Result: nothing removed, but settings or tile geometry changed\n");
		}
		else
		{
			fmt::print("Result: nothing removed\n");
		}
	}

	return failed ? 2 : 0;
}
