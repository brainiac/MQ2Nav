//
// MeshCommands.h
//

#pragma once

#include <string>

/**
 * @brief Implements `MeshTool validate`: checks that a navmesh is usable and prints its stats.
 *
 * Loads the navmesh and verifies that it has at least one tile and that a navmesh query can be
 * created for it. On success, prints the header version, tile and polygon counts, walkable area,
 * build settings (JSON only), and the number of off-mesh connections and convex volumes.
 *
 * @param meshPath Path to the .navmesh file.
 * @param json     If true, print the result as a single JSON object on stdout.
 * @param pretty   If true, indent the JSON. Only used when @p json is set.
 * @return Process exit code: 0 if the mesh is valid, 1 if it is missing, can't be loaded, has no
 *         tiles, or can't be queried.
 */
int ValidateMesh(
	const std::string& meshPath,
	bool json = false,
	bool pretty = false);

/**
 * @brief Implements `MeshTool export`: writes a navmesh's hand-edited data to a JSON file.
 *
 * Exports the off-mesh connections, convex volumes, area types (sorted by id) and build settings.
 * Coordinates are written in mesh space, `[x, y, z]` with y up. Missing parent directories of
 * @p outPath are created, and an existing file is overwritten.
 *
 * @param meshPath Path to the .navmesh file to read.
 * @param outPath  Path of the JSON file to write.
 * @param json     If true, print a JSON summary (output path and item counts) on stdout instead of
 *                 text.
 * @param pretty   If true, indent the JSON. Only used when @p json is set.
 * @return Process exit code: 0 on success, 1 if the mesh can't be loaded or the file can't be written.
 */
int ExportMesh(
	const std::string& meshPath,
	const std::string& outPath,
	bool json = false,
	bool pretty = false);

/**
 * @brief Implements `MeshTool diff`: compares two navmeshes and reports what was removed or changed.
 *
 * Intended for checking a rebuilt mesh against the previous one. Compares:
 *  - off-mesh connections, matched by endpoints (if either is bidirectional, swapped endpoints also
 *    match);
 *  - convex volumes, matched by outline and height range, regardless of starting vertex or winding;
 *  - area types, matched by id;
 *  - build settings;
 *  - tile and polygon counts, and per-tile geometry (vertex positions and polygons).
 *
 * When several items are within tolerance of each other, the closest pairs are matched first.
 *
 * Hand-edited tiles always show as changed after a full rebuild, even if no connections or volumes
 * were removed.
 *
 * @param oldPath   Path to the original .navmesh file.
 * @param newPath   Path to the new .navmesh file.
 * @param tolerance Maximum distance between two points, and between volume heights, for them to be
 *                  considered the same. Must be zero or positive.
 * @param strict    If true, a change in build settings or tile geometry also counts as a failure.
 * @param json      If true, print the full report as a single JSON object on stdout. Locations in
 *                  the report are in /loc order (y, x, z).
 * @param pretty    If true, indent the JSON. Only used when @p json is set.
 * @return Process exit code: 0 if nothing was removed, 1 if the tolerance is invalid or either mesh
 *         can't be loaded, 2 if any connections, volumes or area types were removed (or, with
 *         @p strict, if settings or tile geometry changed).
 */
int DiffMeshes(
	const std::string& oldPath,
	const std::string& newPath,
	float tolerance = 0.5f,
	bool strict = false,
	bool json = false,
	bool pretty = false);
