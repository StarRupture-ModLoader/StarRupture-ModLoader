#pragma once
#include <functional>
#include <string>
#include <vector>

// The DLL file names the plugin updater would check in this Plugins folder.
std::vector<std::string> UpdaterSidecars(const std::wstring& pluginsDir);

// Stands in for the network in the updater's sidecar pass: gets each address it asks for and
// returns the body, or "" for a fetch that failed. With none set, nothing answers.
void SetUpdateFetch(std::function<std::string(const std::string& url)> fetch);

// Runs the updater's sidecar pass over a Plugins folder with that many fetch workers, and the
// number it uses.
void UpdaterRunSidecarPass(const std::wstring& pluginsDir, size_t workers);
size_t UpdaterSidecarWorkers();

// The values the sidecar pass gave the splash's progress bar since the last reset, in call order.
std::vector<float> SplashProgressTaken();
void SplashProgressReset();

// The cut query the plugin manager gave the hook broker, or null.
const void* RegisteredCutQuery();

// Copies the test and its plugin into a folder under root and runs the manager
// steps there, one process per game start. Adds every start's checks to the
// totals; a start that fails or reports no checks adds at least one failure.
void RunManagerTests(const std::wstring& root, int& checks, int& failures);

// One game start, in the copied exe. Returns 0 when every check passed.
int RunManagerStart(const std::string& step);
