#pragma once

// Plain HTTPS GETs for EXP VITA's own needs (the homebrew catalog, data
// packs), outside the download queue the person sees.

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace http {

// The whole answer in memory, at most maxBytes. False, with error, on a
// failed connection or an HTTP status other than 200.
bool getToString(const std::string &url, std::string &body, const std::string &caFile,
                 size_t maxBytes, std::string &error);

// The answer saved to path (through path + ".part", so a stopped download
// never leaves a half file under the real name). progress(done, total), with
// total 0 when the server does not say.
bool getToFile(const std::string &url, const std::string &path, const std::string &caFile,
               const std::atomic<bool> &cancel,
               const std::function<void(uint64_t, uint64_t)> &progress, std::string &error);

} // namespace http
