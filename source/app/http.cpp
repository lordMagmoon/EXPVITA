#include "http.hpp"

#include "fs_util.hpp"
#include "tls.hpp"

#include <curl/curl.h>

#include <cstdio>

namespace http {

namespace {

struct Memory {
    std::string *body;
    size_t max;
};

size_t toMemory(char *data, size_t size, size_t count, void *user)
{
    Memory &memory = *static_cast<Memory *>(user);
    if (memory.body->size() + size * count > memory.max) {
        return 0;
    }
    memory.body->append(data, size * count);
    return size * count;
}

struct File {
    FILE *file;
    const std::atomic<bool> *cancel;
    const std::function<void(uint64_t, uint64_t)> *progress;
};

size_t toFile(char *data, size_t size, size_t count, void *user)
{
    File &out = *static_cast<File *>(user);
    return std::fwrite(data, size, count, out.file) * size;
}

int onProgress(void *user, curl_off_t total, curl_off_t done, curl_off_t, curl_off_t)
{
    File &out = *static_cast<File *>(user);
    if (out.progress != nullptr && *out.progress) {
        (*out.progress)(static_cast<uint64_t>(done), static_cast<uint64_t>(total));
    }
    return out.cancel->load() ? 1 : 0; // non-zero stops the transfer
}

void common(CURL *curl, const std::string &url, const net::Trust &trust)
{
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L); // GitHub sends assets elsewhere
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "EXPVITA");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 64L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    trust.use(curl);
}

bool finish(CURL *curl, CURLcode code, std::string &error)
{
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    if (code != CURLE_OK) {
        error = curl_easy_strerror(code);
        return false;
    }
    if (status != 200) {
        error = "HTTP " + std::to_string(status);
        return false;
    }
    return true;
}

} // namespace

bool getToString(const std::string &url, std::string &body, const std::string &caFile,
                 size_t maxBytes, std::string &error)
{
    CURL *curl = curl_easy_init();
    if (curl == nullptr) {
        error = "curl";
        return false;
    }
    const net::Trust trust(caFile);
    body.clear();
    Memory memory{&body, maxBytes};
    common(curl, url, trust);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, toMemory);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &memory);
    return finish(curl, curl_easy_perform(curl), error);
}

bool getToFile(const std::string &url, const std::string &path, const std::string &caFile,
               const std::atomic<bool> &cancel,
               const std::function<void(uint64_t, uint64_t)> &progress, std::string &error)
{
    const std::string part = path + ".part";
    FILE *file = std::fopen(part.c_str(), "wb");
    if (file == nullptr) {
        error = "cannot write " + part;
        return false;
    }
    CURL *curl = curl_easy_init();
    if (curl == nullptr) {
        std::fclose(file);
        fs::removeFile(part);
        error = "curl";
        return false;
    }
    const net::Trust trust(caFile);
    File out{file, &cancel, &progress};
    common(curl, url, trust);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, toFile);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &out);
    const CURLcode code = curl_easy_perform(curl);
    const bool closed = std::fclose(file) == 0;
    if (!finish(curl, code, error) || !closed) {
        if (cancel) error = "cancelled";
        fs::removeFile(part);
        return false;
    }
    fs::removeFile(path);
    if (!fs::renameFile(part, path)) {
        fs::removeFile(part);
        error = "cannot write " + path;
        return false;
    }
    return true;
}

} // namespace http
