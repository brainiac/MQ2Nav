//
// Main.cpp
//

#include "cli/MeshCommands.h"
#include "common/NavMesh.h"

#include "args/args.hxx"
#include "fmt/format.h"
#include "spdlog/spdlog.h"
#include "spdlog/sinks/stdout_color_sinks.h"

#include <filesystem>
#include <iostream>

namespace fs = std::filesystem;

int main(int argc, char** argv)
{
	args::ArgumentParser parser("MeshTool", "For help about a command, run MeshTool <command> -h");

	args::Group commands(parser, "commands");
	args::Command convert(commands, "convert", "Convert mesh from one format to another");
		args::Positional<std::string> inputMesh(convert, "input", "Input navmesh file to load", args::Options::Required);
		args::Positional<std::string> outputMesh(convert, "output", "Output navmesh file to save");
		args::ValueFlag<int> meshVersion(convert, "version", "Navmesh version to save (defaults to latest)", { "version" }, (int)NavMeshHeaderVersion::Latest);
	args::Command validate(commands, "validate", "Check that a navmesh loads and print its stats");
		args::Positional<std::string> validateMesh(validate, "mesh", "Navmesh file to validate", args::Options::Required);
		args::Flag validateJson(validate, "json", "Print output as JSON", { "json" });
		args::Flag validatePretty(validate, "pretty", "Indent the JSON output (with --json)", { "pretty" });
	args::Command exportCmd(commands, "export", "Export connections, volumes, area types and settings to a JSON file");
		args::Positional<std::string> exportMesh(exportCmd, "mesh", "Navmesh file to export", args::Options::Required);
		args::Positional<std::string> exportOut(exportCmd, "output", "Output JSON file", args::Options::Required);
		args::Flag exportJson(exportCmd, "json", "Print output as JSON", { "json" });
		args::Flag exportPretty(exportCmd, "pretty", "Indent the JSON output (with --json)", { "pretty" });
	args::Command diff(commands, "diff", "Compare two navmeshes and report what was removed or changed");
		args::Positional<std::string> diffOld(diff, "old", "Original navmesh file", args::Options::Required);
		args::Positional<std::string> diffNew(diff, "new", "New navmesh file", args::Options::Required);
		args::ValueFlag<float> diffTolerance(diff, "distance", "Max distance between matching points (defaults to 0.5)", { "tolerance" }, 0.5f);
		args::Flag diffStrict(diff, "strict", "Also return 2 if settings or tile geometry changed", { "strict" });
		args::Flag diffJson(diff, "json", "Print output as JSON", { "json" });
		args::Flag diffPretty(diff, "pretty", "Indent the JSON output (with --json)", { "pretty" });

	args::Group arguments("arguments");
	args::GlobalOptions globals(parser, arguments);
		args::HelpFlag help(arguments, "help", "Display this help menu", { 'h', "help" });
		args::Flag verbose(arguments, "verbose", "Display verbose output", { 'v', "verbose" });

	try
	{
		parser.ParseCLI(argc, argv);
	}
	catch (args::Help)
	{
		std::cout << parser;
		return 0;
	}
	catch (const args::Error& err)
	{
		std::cerr << err.what() << std::endl << std::endl;
		if (std::string_view{ err.what() } == "Command is required")
			std::cerr << parser;
		return 1;
	}

	// Init logging. With --json, stdout is reserved for the JSON result, so logs (including errors
	// from the commands and from navmesh loading) go to stderr.
	const bool json = validateJson || exportJson || diffJson;
	auto logger = json ? spdlog::stderr_color_mt("Console") : spdlog::stdout_color_mt("Console");
	spdlog::set_default_logger(logger);
	spdlog::set_pattern("%^%l:%$ %v");
	if (verbose)
		spdlog::set_level(spdlog::level::trace);
	else
		spdlog::set_level(spdlog::level::info);

	SPDLOG_DEBUG("Logging Initialized");

	if (convert)
	{
		std::string inputMeshStr = inputMesh.Get();
		std::string outputMeshStr = outputMesh.Get();
		if (outputMeshStr.empty())
			outputMeshStr = inputMeshStr;

		fs::path inputMeshPath = inputMeshStr;
		inputMeshPath = fs::absolute(inputMeshPath);

		std::error_code ec;
		if (!fs::is_regular_file(inputMeshPath, ec))
		{
			SPDLOG_ERROR("Missing input file: {}", inputMeshStr);
			return 1;
		}

		fmt::print("Converting {}...\n", inputMeshStr);

		NavMesh navmesh;
		NavMesh::LoadResult result = navmesh.LoadNavMeshFile(inputMeshStr);

		switch (result)
		{
		case NavMesh::LoadResult::Corrupt:
			SPDLOG_ERROR("Load failed: navmesh is corrupt");
			return 1;

		case NavMesh::LoadResult::MissingFile:
			SPDLOG_ERROR("Load failed: navmesh is missing");
			return 1;

		case NavMesh::LoadResult::OutOfMemory:
			SPDLOG_ERROR("Load failed: out of memory");
			return 1;

		case NavMesh::LoadResult::VersionMismatch:
			SPDLOG_ERROR("Load failed: incompatible version");
			return 1;

		case NavMesh::LoadResult::ZoneMismatch:
			SPDLOG_ERROR("Load failed: wrong zone");
			return 1;

		case NavMesh::LoadResult::Success:
			break;

		case NavMesh::LoadResult::None:
		default:
			SPDLOG_ERROR("Load failed");
			return 1;
		}

		NavMeshHeaderVersion version = static_cast<NavMeshHeaderVersion>(meshVersion.Get());

		fmt::print("Saving to: {0}...", outputMeshStr);

		if (navmesh.SaveNavMeshFile(outputMeshStr, version))
		{
			fmt::print(" Success!\n");
		}
		else
		{
			fmt::print("Failed!\n");
			return 1;
		}
	}
	else if (validate)
	{
		return ValidateMesh(validateMesh.Get(), validateJson, validatePretty);
	}
	else if (exportCmd)
	{
		return ExportMesh(exportMesh.Get(), exportOut.Get(), exportJson, exportPretty);
	}
	else if (diff)
	{
		return DiffMeshes(diffOld.Get(), diffNew.Get(), diffTolerance.Get(), diffStrict, diffJson, diffPretty);
	}
	else
	{
		std::cout << parser;
	}

	return 0;
}
