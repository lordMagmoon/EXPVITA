#include "covers.hpp"

#include "file_ops.hpp"
#include "fs_util.hpp"
#include "tls.hpp"

#include <curl/curl.h>

namespace covers {

namespace {

size_t collect(char *data, size_t size, size_t count, void *out)
{
    std::string &body = *static_cast<std::string *>(out);
    // A cover is a few hundred KB at most; anything far bigger is not one.
    if (body.size() + size * count > 16u * 1024 * 1024) {
        return 0;
    }
    body.append(data, size * count);
    return size * count;
}

bool isPng(const std::string &data)
{
    // RetroFlow drops anything under 1 KB as "not found"; a real PNG also
    // starts with its signature, which an error page never does.
    return data.size() >= 1024 && data.compare(0, 8, "\x89PNG\r\n\x1a\n", 8) == 0;
}

std::string folderOf(const std::string &path)
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? "" : path.substr(0, slash);
}

} // namespace

std::vector<Wanted> missing(const std::vector<library::System> &systems)
{
    std::vector<Wanted> wanted;
    for (const library::System &system : systems) {
        for (const library::Game &game : system.games) {
            if (!game.coverUrl.empty() && !game.coverFile.empty() &&
                !fileops::exists(game.coverFile)) {
                wanted.push_back({game.title, game.coverUrl, game.coverFile});
            }
        }
    }
    return wanted;
}

Summary download(const std::vector<Wanted> &wanted, const std::string &caFile,
                 const std::atomic<bool> &cancel,
                 const std::function<void(size_t, size_t, const std::string &)> &progress)
{
    Summary summary;
    CURL *curl = curl_easy_init();
    if (curl == nullptr) {
        summary.offline = true;
        summary.lastError = "curl";
        return summary;
    }
    const net::Trust trust(caFile);
    int failedInARow = 0;
    for (size_t i = 0; i < wanted.size() && !cancel; ++i) {
        const Wanted &item = wanted[i];
        if (progress) {
            progress(i, wanted.size(), item.title);
        }
        std::string body;
        // One handle for every cover: the connection to GitHub stays open,
        // which saves a TLS handshake (slow on the Vita) for each one.
        curl_easy_setopt(curl, CURLOPT_URL, item.url.c_str());
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, collect);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "EXPVITA");
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 64L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 20L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        trust.use(curl);
        const CURLcode code = curl_easy_perform(curl);
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        if (code != CURLE_OK) {
            ++summary.failed;
            summary.lastError = curl_easy_strerror(code);
            // Several in a row with no answer at all: no network, stop.
            if (++failedInARow >= 3) {
                summary.offline = true;
                break;
            }
            continue;
        }
        failedInARow = 0;
        if (status != 200 || !isPng(body)) {
            ++summary.notFound;
            continue;
        }
        fs::makeDirectories(folderOf(item.file));
        const std::string part = item.file + ".part";
        if (fs::writeFile(part, body) && fs::renameFile(part, item.file)) {
            ++summary.saved;
        } else {
            fs::removeFile(part);
            ++summary.failed;
            summary.lastError = "write " + item.file;
        }
    }
    curl_easy_cleanup(curl);
    if (progress) {
        progress(wanted.size(), wanted.size(), "");
    }
    return summary;
}

} // namespace covers
