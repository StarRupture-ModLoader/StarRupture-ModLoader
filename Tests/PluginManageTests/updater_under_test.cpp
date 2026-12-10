// auto_updater.cpp keeps its sidecar scan file-static, so the test compiles the
// file into this one. The network is the stand-in in manager_stubs.cpp.
#include "auto_update/auto_updater.cpp"

#include "manager_tests.h"

void UpdaterRunSidecarPass(const std::wstring& pluginsDir, size_t workers)
{
	RunPerPluginUpdates(pluginsDir.c_str(), workers);
}

size_t UpdaterSidecarWorkers()
{
	return kSidecarFetchWorkers;
}

std::vector<std::string> UpdaterSidecars(const std::wstring& pluginsDir)
{
	std::vector<std::string> names;
	for (const PluginSidecar& sidecar : ScanForSidecars(pluginsDir.c_str()))
		names.push_back(std::string(sidecar.dllFilename.begin(), sidecar.dllFilename.end()));
	return names;
}
