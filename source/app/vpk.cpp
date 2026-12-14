#include "vpk.hpp"

#include "archives.hpp"
#include "file_ops.hpp"
#include "fs_util.hpp"
#include "head_bin.hpp"
#include "platform.hpp"
#include "sfo.hpp"
#include "sha1.hpp"
#include "zip.hpp"

#include <zlib.h>

#include <cstdio>

#include <cstring>
#include <vector>

namespace vpk {

namespace {

// What a homebrew's eboot.bin asks for in its app info (offset 0x80 of the
// SELF): VitaShell warns before installing anything that asks for more.
constexpr uint64_t HomebrewAuthId = 0x2F00000000000002ULL;

class Quiet : public fileops::Observer {
public:
    bool cancelRequested() override { return false; }
};

void emptyFolder(const std::string &folder)
{
    if (!fileops::exists(folder)) {
        return;
    }
    Quiet quiet;
    uint64_t done = 0;
    fileops::remove(folder, quiet, done, 0);
}

uint32_t be32(const uint8_t *at)
{
    return (uint32_t(at[0]) << 24) | (uint32_t(at[1]) << 16) |
           (uint32_t(at[2]) << 8) | uint32_t(at[3]);
}

// VitaShell's fpkg_hmac: a SHA-1 of the data, shuffled into a key that is
// hashed again; the first 16 bytes are the checksum.
void packageChecksum(const uint8_t *data, size_t size, uint8_t out[16])
{
    uint8_t digest[20];
    sha1::hash(data, size, digest);
    uint8_t key[64];
    std::memset(key, 0, sizeof(key));
    std::memcpy(&key[0], &digest[4], 8);
    std::memcpy(&key[8], &digest[4], 8);
    std::memcpy(&key[16], &digest[12], 4);
    key[20] = digest[16];
    key[21] = digest[1];
    key[22] = digest[2];
    key[23] = digest[3];
    std::memcpy(&key[24], &key[16], 8);
    sha1::hash(key, sizeof(key), digest);
    std::memcpy(out, digest, 16);
}

bool readInfo(const std::string &folder, Info &info, std::string &error)
{
    sfo::Values values;
    if (!sfo::read(folder + "/sce_sys/param.sfo", values, error)) {
        error = "This VPK has no sce_sys/param.sfo, so it is not a Vita app.";
        return false;
    }
    info.title = values.get("TITLE");
    info.titleId = values.get("TITLE_ID");
    info.version = values.get("APP_VER");
    info.contentId = values.get("CONTENT_ID");
    if (!validTitleId(info.titleId)) {
        error = "The app's title ID \"" + info.titleId +
                "\" is not 9 capital letters and digits.";
        return false;
    }
    std::string eboot;
    info.extendedPermissions = false;
    if (fs::readFile(folder + "/eboot.bin", eboot) && eboot.size() >= 0x88 &&
        eboot.compare(0, 4, "SCE\0", 4) == 0) {
        uint64_t authId = 0;
        for (int i = 7; i >= 0; --i) {
            authId = (authId << 8) | uint8_t(eboot[0x80 + i]);
        }
        info.extendedPermissions = authId != HomebrewAuthId;
    }
    return true;
}

class Unpacking : public archives::Observer {
public:
    explicit Unpacking(Progress &progress, uint64_t total)
        : progress_(progress), total_(total)
    {
    }
    bool cancelRequested() override
    {
        return progress_.cancel != nullptr && progress_.cancel->load();
    }
    void onProgress(const archives::Progress &p) override
    {
        if (progress_.report) {
            progress_.report("unpack", p.bytes, total_);
        }
    }

private:
    Progress &progress_;
    uint64_t total_;
};

// Reads up to limit bytes from the start of one ZIP entry, unpacking only
// what is needed: a VPK's param.sfo whole, and just the head of its
// eboot.bin, which in a port can be tens of megabytes.
bool readEntryStart(const std::string &zipPath, const zip::Entry &entry, size_t limit,
                    std::string &out)
{
    out.clear();
    if (!zip::readable(entry)) {
        return false;
    }
    FILE *file = std::fopen(zipPath.c_str(), "rb");
    if (file == nullptr) {
        return false;
    }
    bool ok = false;
    unsigned char header[30];
    if (std::fseek(file, static_cast<long>(entry.localHeaderOffset), SEEK_SET) == 0 &&
        std::fread(header, 1, sizeof(header), file) == sizeof(header) &&
        header[0] == 'P' && header[1] == 'K' && header[2] == 3 && header[3] == 4) {
        const unsigned nameLength = header[26] | (header[27] << 8);
        const unsigned extraLength = header[28] | (header[29] << 8);
        if (std::fseek(file, static_cast<long>(nameLength + extraLength), SEEK_CUR) == 0) {
            const size_t wanted = static_cast<size_t>(
                std::min<uint64_t>(entry.size, static_cast<uint64_t>(limit)));
            if (entry.method == 0) {
                out.resize(wanted);
                ok = std::fread(&out[0], 1, wanted, file) == wanted;
            } else {
                z_stream stream {};
                if (inflateInit2(&stream, -MAX_WBITS) == Z_OK) {
                    std::vector<unsigned char> input(16 * 1024);
                    out.resize(wanted);
                    stream.next_out = reinterpret_cast<Bytef *>(&out[0]);
                    stream.avail_out = static_cast<uInt>(wanted);
                    uint64_t left = entry.compressedSize;
                    int result = Z_OK;
                    while (stream.avail_out > 0 && result == Z_OK && left > 0) {
                        const size_t chunk = static_cast<size_t>(
                            std::min<uint64_t>(left, input.size()));
                        const size_t got = std::fread(input.data(), 1, chunk, file);
                        if (got == 0) {
                            break;
                        }
                        left -= got;
                        stream.next_in = input.data();
                        stream.avail_in = static_cast<uInt>(got);
                        while (stream.avail_in > 0 && stream.avail_out > 0 && result == Z_OK) {
                            result = inflate(&stream, Z_NO_FLUSH);
                        }
                    }
                    ok = stream.avail_out == 0 || result == Z_STREAM_END;
                    out.resize(wanted - stream.avail_out);
                    inflateEnd(&stream);
                }
            }
        }
    }
    std::fclose(file);
    return ok;
}

// The quick way: param.sfo and the head of eboot.bin straight from the ZIP.
// False when the VPK is not a plain ZIP, so the slow way is used.
bool inspectZip(const std::string &vpkPath, Info &info, std::string &error)
{
    zip::Archive archive;
    std::string zipError;
    if (!zip::readArchive(vpkPath, archive, zipError)) {
        return false;
    }
    const zip::Entry *sfoEntry = nullptr;
    const zip::Entry *ebootEntry = nullptr;
    for (const zip::Entry &entry : archive.entries) {
        if (entry.path == "sce_sys/param.sfo") sfoEntry = &entry;
        if (entry.path == "eboot.bin") ebootEntry = &entry;
    }
    if (sfoEntry == nullptr) {
        error = "This VPK has no sce_sys/param.sfo, so it is not a Vita app.";
        return true; // answered: it is not an app
    }
    std::string data;
    if (!readEntryStart(vpkPath, *sfoEntry, 1 << 20, data)) {
        return false;
    }
    sfo::Values values;
    if (!sfo::parse(data, values, error)) {
        return true;
    }
    info.title = values.get("TITLE");
    info.titleId = values.get("TITLE_ID");
    info.version = values.get("APP_VER");
    info.contentId = values.get("CONTENT_ID");
    info.unpackedSize = archive.totalSize;
    if (!validTitleId(info.titleId)) {
        error = "The app's title ID \"" + info.titleId +
                "\" is not 9 capital letters and digits.";
        return true;
    }
    info.extendedPermissions = false;
    std::string head;
    if (ebootEntry != nullptr && readEntryStart(vpkPath, *ebootEntry, 0x88, head) &&
        head.size() >= 0x88 && head.compare(0, 4, "SCE\0", 4) == 0) {
        uint64_t authId = 0;
        for (int i = 7; i >= 0; --i) {
            authId = (authId << 8) | uint8_t(head[0x80 + i]);
        }
        info.extendedPermissions = authId != HomebrewAuthId;
    }
    return true;
}

} // namespace

bool validTitleId(const std::string &titleId)
{
    if (titleId.size() != 9) {
        return false;
    }
    for (char c : titleId) {
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
            return false;
        }
    }
    return true;
}

bool makeHeadBin(const std::string &folder, const std::string &titleId,
                 const std::string &contentId, std::string &error)
{
    const std::string path = folder + "/sce_sys/package/head.bin";
    if (fs::fileExists(path)) {
        return true;
    }
    std::vector<uint8_t> head(HeadBinTemplate, HeadBinTemplate + HeadBinSize);

    // The content ID at 0x30: the app's own, or one made from its title ID.
    char content[48];
    std::memset(content, 0, sizeof(content));
    const std::string id = !contentId.empty()
                               ? contentId
                               : "EP9000-" + titleId + "_00-0000000000000000";
    std::strncpy(content, id.c_str(), sizeof(content) - 1);
    std::memcpy(&head[0x30], content, sizeof(content));

    uint8_t checksum[16];
    // The package header's checksum.
    uint32_t length = be32(&head[0xD0]);
    if (length + 16 > head.size()) {
        error = "The head.bin template is damaged.";
        return false;
    }
    packageChecksum(&head[0], length, checksum);
    std::memcpy(&head[length], checksum, 16);
    // The package info's checksum.
    const uint32_t offset = be32(&head[0x8]);
    length = be32(&head[0x10]);
    const uint32_t out = be32(&head[0xD4]);
    if (length < 64 || offset + length > head.size() || out + 16 > head.size()) {
        error = "The head.bin template is damaged.";
        return false;
    }
    packageChecksum(&head[offset], length - 64, checksum);
    std::memcpy(&head[out], checksum, 16);
    // The checksum of everything.
    length = be32(&head[0xE8]);
    if (length + 16 > head.size()) {
        error = "The head.bin template is damaged.";
        return false;
    }
    packageChecksum(&head[0], length, checksum);
    std::memcpy(&head[length], checksum, 16);

    if (!fs::makeDirectories(folder + "/sce_sys/package") ||
        !fs::writeFile(path, std::string(head.begin(), head.end()))) {
        error = "Could not write " + path + ".";
        return false;
    }
    return true;
}

bool inspect(const std::string &vpkPath, const std::string &scratch, Info &info,
             std::string &error)
{
    info = Info();
    error.clear();
    if (inspectZip(vpkPath, info, error)) {
        return error.empty();
    }
    info = Info();
    error.clear();
    archives::Listing listing;
    if (!archives::read(vpkPath, archives::Scan::Quick, listing, error)) {
        if (error.empty()) {
            error = "Could not read the VPK.";
        }
        return false;
    }
    info.unpackedSize = listing.totalSize;
    emptyFolder(scratch);
    fs::makeDirectories(scratch);
    archives::Options options;
    options.existing = archives::Existing::Overwrite;
    options.only = {"sce_sys/param.sfo", "eboot.bin"};
    Progress none;
    Unpacking observer(none, 0);
    const archives::Result result =
        archives::extract(vpkPath, listing, scratch + "/", options, observer);
    const bool ok = result.ok && readInfo(scratch, info, error);
    if (!result.ok && error.empty()) {
        error = result.message.empty() ? "Could not read the VPK." : result.message;
    }
    emptyFolder(scratch);
    return ok;
}

bool prepare(const std::string &vpkPath, const std::string &workFolder,
             Info &info, Progress &progress, std::string &error)
{
    emptyFolder(workFolder);
    if (!fs::makeDirectories(workFolder)) {
        error = "Could not make " + workFolder + ".";
        return false;
    }

    archives::Listing listing;
    if (!archives::read(vpkPath, archives::Scan::Full, listing, error)) {
        if (error.empty()) {
            error = "Stopped.";
        }
        emptyFolder(workFolder);
        return false;
    }
    const int64_t free = platform::freeSpace(workFolder);
    if (free >= 0 && listing.totalSize > static_cast<uint64_t>(free)) {
        error = "There is not enough free space to unpack this VPK.";
        emptyFolder(workFolder);
        return false;
    }

    Unpacking observer(progress, listing.totalSize);
    archives::Options options;
    options.existing = archives::Existing::Overwrite;
    const archives::Result unpacked =
        archives::extract(vpkPath, listing, workFolder + "/", options, observer);
    if (!unpacked.ok) {
        error = unpacked.cancelled ? "Stopped."
                                   : (unpacked.message.empty()
                                          ? "Could not unpack the VPK."
                                          : unpacked.message);
        emptyFolder(workFolder);
        return false;
    }

    if (!readInfo(workFolder, info, error) ||
        !makeHeadBin(workFolder, info.titleId, info.contentId, error)) {
        emptyFolder(workFolder);
        return false;
    }
    return true;
}

bool install(const std::string &vpkPath, const std::string &workFolder,
             Info &info, Progress &progress, std::string &error)
{
    if (!prepare(vpkPath, workFolder, info, progress, error)) {
        return false;
    }
    if (progress.report) {
        progress.report("install", 0, 0);
    }
    const int code = platform::installApp(workFolder, info.titleId, error);
    emptyFolder(workFolder);
    return code == 0;
}

} // namespace vpk
