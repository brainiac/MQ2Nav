#pragma once

#include "mq/base/Signal.h"

#include "bgfx/bgfx.h"
#include "entt/entity/fwd.hpp"
#include "glm/glm.hpp"
#include "recast/DebugUtils/Include/DebugDraw.h"
#include "recast/Detour/Include/DetourNavMesh.h"

#include "meshgen/RenderBatchManager.h"

#include <unordered_map>

namespace eqg
{
	struct AreaEnvironment;
	struct SWorldTreeWLDData;
}

class dtNavMesh;
class dtNavMeshQuery;
class NavMesh;
class NavMeshProject;

class RenderDebugDraw;
class SelectionManager;
class ZoneInputGeometryRender;
class ZoneNavMeshRender;
class ZoneProject;
class ZoneRenderDebugDraw;
struct dtMeshTile;
struct NavMeshConfig;

class AreaVolumeRenderSystem;
class InvisibleWallRenderSystem;
class PointLightRenderSystem;
class StaticMeshRenderSystem;
class SkeletalMeshRenderSystem;

// Geometry render mode - switch between model rendering and collision-only view
enum class GeometryRenderMode
{
	Models,     // Render full static mesh geometry
	Collision,  // Render collision mesh only (legacy view)
};

struct ZoneRenderShared
{
	bool m_initialized = false;

	bgfx::TextureHandle m_gridTexture = BGFX_INVALID_HANDLE;
	bgfx::UniformHandle m_texSampler = BGFX_INVALID_HANDLE;

	bgfx::ProgramHandle m_inputGeoProgram = BGFX_INVALID_HANDLE;
	bgfx::ProgramHandle m_meshTileProgram = BGFX_INVALID_HANDLE;


	void init();
	void shutdown();
};

struct SimpleColoredTexturedVertex
{
	glm::vec3 pos;
	glm::vec2 uv;
	uint32_t  color;

	static void init()
	{
		ms_layout
			.begin()
				.add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
				.add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
				.add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
			.end();
	}

	inline static bgfx::VertexLayout ms_layout;
};

class ZoneRenderManager
{
	friend ZoneRenderDebugDraw;

public:
	ZoneRenderManager(ZoneProject* project);
	~ZoneRenderManager();

	static void InitShared();
	static void ShutdownShared();

	void SetRegistry(entt::registry* registry);

	void DestroyObjects();
	void Render(float timeStep);

	void Rebuild();

	ZoneRenderShared* GetShared();
	RenderDebugDraw* GetDebugDraw() const;

	void OnNavMeshChanged(const std::shared_ptr<NavMeshProject>& navMesh);

	std::shared_ptr<NavMeshProject> GetNavMesh() const { return m_navMeshProj; }

	ZoneNavMeshRender* GetNavMeshRender() { return m_navMeshRender.get(); }
	ZoneInputGeometryRender* GetInputGeoRender() { return m_zoneInputGeometry.get(); }
	ZoneProject* GetZone() const { return m_project; }

	RenderBatchManager* GetRenderBatchManager() const { return m_renderBatchManager.get(); }

	float GetPointSize() const;
	void SetPointSize(float pointSize);

	bool GetDrawCollisionMesh() const { return m_drawCollisionMesh; }
	void SetDrawCollisionMesh(bool draw) { m_drawCollisionMesh = draw; }

	bool GetDrawGrid() const { return m_drawGrid; }
	void SetDrawGrid(bool draw) { m_drawGrid = draw; }

	uint32_t GetSubmittedTileCount() const;
	GeometryRenderMode GetGeometryRenderMode() const { return m_geometryRenderMode; }
	void SetGeometryRenderMode(GeometryRenderMode mode) { m_geometryRenderMode = mode; }

	bool GetDrawAreaVolumes() const;
	void SetDrawAreaVolumes(bool draw);

	//void GetAreaVolumeFilter() const;
	//void SetAreaVolumeFilter();

	bool GetDrawInvisibleWalls() const;
	void SetDrawInvisibleWalls(bool draw);

	float GetInvisibleWallAlpha() const;
	void SetInvisibleWallAlpha(float alpha);

	// When true, invisible walls skip all lighting/vertex shading (flat texture or white).
	bool GetInvisibleWallsUnlit() const { return m_invisibleWallsUnlit; }
	void SetInvisibleWallsUnlit(bool unlit) { m_invisibleWallsUnlit = unlit; }

	bool GetDrawPointLights() const;
	void SetDrawPointLights(bool draw);

	void InvalidateScene();

	void SetSelectionManager(SelectionManager* selMgr);

	bool GetUseVertexColors() const;
	void SetUseVertexColors(bool use);

	bool GetUseVertexTints() const;
	void SetUseVertexTints(bool use);

	bool UsePointLightShading() const { return m_usePointLightShading; }
	void SetUsePointLightShading(bool value) { m_usePointLightShading = value; }

	glm::vec4 GetConstantAmbientColor() const { return m_constantAmbientColor; }
	void SetConstantAmbientColor(const glm::vec4& color) { m_constantAmbientColor = color; }

private:
	void DrawCollisionMesh();
	void DrawGrid();
	void RenderEntities();

private:
	ZoneProject* m_project;
	int m_textureStatsFrames = 0;
	std::shared_ptr<NavMeshProject> m_navMeshProj;

	bool m_drawCollisionMesh = false;
	bool m_drawGrid = true;
	bool m_useVertexColors = true;
	bool m_invisibleWallsUnlit = false;
	bool m_useVertexTints = true;
	bool m_usePointLightShading = true;

	std::unique_ptr<RenderDebugDraw> m_debugDraw;
	std::unique_ptr<ZoneInputGeometryRender> m_zoneInputGeometry;
	std::unique_ptr<ZoneNavMeshRender> m_navMeshRender;
	std::unique_ptr<AreaVolumeRenderSystem> m_areaVolumeSystem;
	std::unique_ptr<InvisibleWallRenderSystem> m_invisibleWallSystem;
	std::unique_ptr<PointLightRenderSystem> m_pointLightSystem;
	std::unique_ptr<StaticMeshRenderSystem> m_staticMeshSystem;
	std::unique_ptr<SkeletalMeshRenderSystem> m_skeletalMeshSystem;
	std::unique_ptr<RenderBatchManager> m_renderBatchManager;
	GeometryRenderMode m_geometryRenderMode = GeometryRenderMode::Models;

	glm::vec4 m_constantAmbientColor;
};

extern ZoneRenderManager* g_zoneRenderManager;

class ZoneRenderDebugDraw : public duDebugDraw
{
public:
	ZoneRenderDebugDraw(ZoneRenderManager* renderMgr);
	virtual ~ZoneRenderDebugDraw() override;

	virtual void depthMask(bool) override {}
	virtual void texture(bool) override {}

	virtual void begin(duDebugDrawPrimitives type, float size = 1.0f) override;
	virtual void end() override;

	virtual void vertex(const float* pos_, unsigned int color) override;
	virtual void vertex(const float x, const float y, const float z, unsigned int color) override;

	virtual void vertex(const float* pos, unsigned int color, const float* uv) override {}
	virtual void vertex(const float x, const float y, const float z, unsigned int color, const float u, const float v) override {}

	void vertex(const float* pos, float width, uint32_t color);

	virtual unsigned int polyToCol(const dtPoly* poly) override;

private:
	ZoneRenderManager* m_renderMgr;
	RenderDebugDraw* m_render;

	// last pos and color
	duDebugDrawPrimitives m_type = DU_DRAW_POINTS;
	unsigned int m_lastColor = 0;
	float m_width = 1.0f;

};

// This is basically just a simple mesh without textures.
class ZoneInputGeometryRender
{
public:
	explicit ZoneInputGeometryRender(ZoneRenderManager* manager);
	~ZoneInputGeometryRender();

	void Rebuild();

	void Render();
	void DestroyObjects();

private:
	void CreateObjects();

	ZoneRenderManager* m_mgr;

	bgfx::VertexBufferHandle m_vbh = BGFX_INVALID_HANDLE;
	bgfx::IndexBufferHandle m_ibh = BGFX_INVALID_HANDLE;
	int m_numIndices = 0;
};

struct ThickLineVertex;
struct SimpleColoredVertex;

class ZoneNavMeshRender
{
public:
	explicit ZoneNavMeshRender(ZoneRenderManager* manager);
	~ZoneNavMeshRender();

	enum Flags
	{
		DRAW_TILES = 0x0001,
		DRAW_TILE_BOUNDARIES = 0x0002,
		DRAW_POLY_BOUNDARIES = 0x0004,

		DRAW_CLOSED_LIST = 0x0008,
		DRAW_COLORED_TILES = 0x0010,
		DRAW_POLY_VERTICES = 0x0020,

		DRAW_BOUNDARIES = DRAW_TILE_BOUNDARIES | DRAW_POLY_BOUNDARIES,

		DRAW_BV_TREE = 0x0040,
		DRAW_NODES = 0x0080,
		DRAW_PORTALS = 0x0100,

		DRAW_DEBUG = DRAW_BV_TREE | DRAW_NODES | DRAW_PORTALS,

		DRAW_VOLUMES = 0x0200,
		DRAW_OFFMESH_CONNS = 0x0400,

		DEFAULT_DRAW_FLAGS = DRAW_TILES | DRAW_TILE_BOUNDARIES | DRAW_VOLUMES | DRAW_OFFMESH_CONNS,
	};

	enum PolyColor
	{
		OuterBoundary = 1,
		InnerBoundary = 2,
		Border = 3,
		TileGrid = 4,
	};

	void SetDirty() { m_dirty = true; }

	void SetNavMesh(const std::shared_ptr<NavMeshProject>& navMesh);
	NavMeshProject* GetNavMesh() const { return m_navMeshProject.get(); }

	void SetNavMeshQuery(const dtNavMeshQuery* query);

	void SetVisible(bool visible) { m_visible = visible; }
	bool IsVisible() const { return m_visible; }

	void SetFlags(uint32_t flags);
	uint32_t GetFlags() const { return m_flags; }

	void Build();
	void UpdateQuery();

	void Render();
	void DrawConvexVolumes(ZoneRenderDebugDraw* dd);
	void DrawOffmeshConnections(ZoneRenderDebugDraw* dd);

	void DestroyObjects();

	float GetPointSize() const {
		return m_pointSize;
	}
	void SetPointSize(float pointSize) {
		m_pointSize = pointSize;
		m_dirty = true;
	}

	// Note: Need to do equivalent behavior to duDebugDrawNavMeshPoly
	uint32_t PolyToCol(const dtPoly* poly);

private:
	void BuildMeshTile(std::vector<SimpleColoredVertex>& vertices, std::vector<uint32_t>& indices,
		dtPolyRef base, const dtNavMesh& mesh, const dtNavMeshQuery* query, const dtMeshTile* tile, uint8_t flags);
	
	void BuildPolyBoundaries(std::vector<ThickLineVertex>& vertices,
		const dtMeshTile* tile, uint32_t color, float width, bool inner);

	ZoneRenderManager* m_mgr;

	std::shared_ptr<NavMeshProject> m_navMeshProject;
	const dtNavMeshQuery* m_query = nullptr;
	uint32_t m_flags = DEFAULT_DRAW_FLAGS;
	bool m_dirty = false;
	bool m_visible = true;
	float m_pointSize = 0.5f;
	mq::Signal<>::ScopedConnection m_navMeshConn;

	bgfx::VertexBufferHandle m_tilePolysVB = BGFX_INVALID_HANDLE;
	bgfx::IndexBufferHandle m_indexBuffer = BGFX_INVALID_HANDLE;
	std::pair<int, int> m_tileIndices;
	bgfx::VertexBufferHandle m_lineInstances = BGFX_INVALID_HANDLE;
	int m_lineIndices = 0;
	bgfx::VertexBufferHandle m_pointsInstances = BGFX_INVALID_HANDLE;
	int m_pointsIndices = 0;
};
