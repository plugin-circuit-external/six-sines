/*
 * Six Sines
 *
 * A synth with audio rate modulation.
 *
 * Copyright 2024-2025, Paul Walker and Various authors, as described in the github
 * transaction log.
 *
 * This source repo is released under the MIT license, but has
 * GPL3 dependencies, as such the combined work will be
 * released under GPL3.
 *
 * The source code and license are at https://github.com/baconpaul/six-sines
 */

/*
 * WASI replacements for sst-plugininfra's paths_linux.cpp and misc_linux.cpp.
 *
 * The Linux versions use dladdr, backtrace and $HOME, none of which exist (or are set) in a
 * WCLAP sandbox, and homePath() throws std::runtime_error when $HOME is unset. A WCLAP host
 * preopens the bundle read-only at /plugin.wclap/ and a writable /presets/ directory, so map
 * the user folders there.
 */

#include "filesystem/import.h"
#include "sst/plugininfra/paths.h"
#include "sst/plugininfra/misc_platform.h"

#include <cerrno>
#include <cstring>
#include <string>

namespace sst::plugininfra
{
namespace paths
{
fs::path homePath() { return fs::path{"/presets"}; }

fs::path sharedLibraryBinaryPath() { return fs::path{"/plugin.wclap/module.wasm"}; }

fs::path bestDocumentsVendorFolderPathFor(const std::string &vendorName,
                                          const std::string &productName)
{
    auto res = homePath();
    if (!vendorName.empty())
        res = res / vendorName;
    return res / productName;
}

fs::path bestLibrarySharedVendorFolderPathFor(const std::string &, const std::string &, bool)
{
    return fs::path{"/plugin.wclap"};
}
} // namespace paths

namespace misc_platform
{
bool isDarkMode() { return true; }
void allocateConsole() {}
std::string toOSCase(const std::string &text) { return text; }
std::string stackTraceToString(int) { return "-------- No stack trace in wasm --------\n"; }
std::string getLastSystemError() { return std::string(strerror(errno)); }
} // namespace misc_platform
} // namespace sst::plugininfra
