#pragma once

// Reads param.sfo, the key-value file every Vita app carries in sce_sys:
// TITLE_ID, TITLE, CONTENT_ID, APP_VER and so on.

#include <cstdint>
#include <map>
#include <string>

namespace sfo {

struct Values {
    std::map<std::string, std::string> strings;
    std::map<std::string, uint32_t> numbers;

    std::string get(const std::string &key) const
    {
        const auto found = strings.find(key);
        return found == strings.end() ? "" : found->second;
    }
};

// False with error set when data is not a param.sfo.
bool parse(const std::string &data, Values &values, std::string &error);
bool read(const std::string &path, Values &values, std::string &error);

} // namespace sfo
