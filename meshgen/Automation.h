#pragma once

#include "EQComponents.h"
#include <mutex>
#include <string>
#include <thread>

class Editor;

// Lets tools/automation/meshgen.py drive the editor in --automation mode to load zones,
// inspect scene objects and capture the viewport for regression tests.
// Serve handles named pipe I/O. Update runs one command at a time on the editor
// thread so the pipe thread never accesses the scene or renderer.
class Automation
{
public:
	Automation();
	~Automation();

	void Start();
	bool Update(Editor& editor, bool minimized);

private:
	void Serve(std::stop_token stop);
	std::string Execute(Editor& editor, bool minimized);

	std::mutex m_mutex;
	std::string m_request;
	std::string m_reply;
	std::string m_capture;
	uint64_t m_frame = 0;
	uint64_t m_captureFrame = 0;
	uint32_t m_generation = 1;
	ObjectDiagnostics m_captureStats;
	bool m_quit = false;
	std::jthread m_worker;
};
