#include "sfo.hpp"

#include "fs_util.hpp"

namespace sfo {

namespace {

uint32_t le32(const std::string &data, size_t at)
{
    return uint32_t(uint8_t(data[at])) | (uint32_t(uint8_t(data[at + 1])) << 8) |
           (uint32_t(uint8_t(data[at + 2])) << 16) |
           (uint32_t(uint8_t(data[at + 3])) << 24);
}

uint16_t le16(const std::string &data, size_t at)
{
    return uint16_t(uint8_t(data[at]) | (uint8_t(data[at + 1]) << 8));
}

} // namespace

bool parse(const std::string &data, Values &values, std::string &error)
{
    values = Values();
    // Header: magic "\0PSF", version, key table, value table, entry count.
    if (data.size() < 20 || data.compare(0, 4, std::string("\0PSF", 4)) != 0) {
        error = "Not a param.sfo file.";
        return false;
    }
    const uint32_t keys = le32(data, 8);
    const uint32_t vals = le32(data, 12);
    const uint32_t count = le32(data, 16);
    if (count > 1024 || 20 + size_t(count) * 16 > data.size() ||
        keys > data.size() || vals > data.size()) {
        error = "The param.sfo file is damaged.";
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const size_t entry = 20 + size_t(i) * 16;
        const size_t nameAt = keys + le16(data, entry);
        const uint16_t format = le16(data, entry + 2);
        const uint32_t length = le32(data, entry + 4);
        const size_t valueAt = vals + le32(data, entry + 12);
        if (nameAt >= data.size() || valueAt > data.size() ||
            length > data.size() - valueAt) {
            continue;
        }
        const size_t nameEnd = data.find('\0', nameAt);
        const std::string name = data.substr(
            nameAt, nameEnd == std::string::npos ? std::string::npos : nameEnd - nameAt);
        if (format == 0x0404 && length >= 4) {
            values.numbers[name] = le32(data, valueAt);
        } else {
            std::string text = data.substr(valueAt, length);
            const size_t end = text.find('\0');
            if (end != std::string::npos) {
                text.erase(end);
            }
            values.strings[name] = text;
        }
    }
    return true;
}

bool read(const std::string &path, Values &values, std::string &error)
{
    std::string data;
    if (!fs::readFile(path, data)) {
        error = "Could not read " + path + ".";
        return false;
    }
    return parse(data, values, error);
}

} // namespace sfo
