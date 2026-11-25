#include "autoboot.hpp"

#include "fs_util.hpp"
#include "text.hpp"

#include <sstream>

namespace autoboot {

namespace {

std::string trim(const std::string &value)
{
    const size_t first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return "";
    }
    const size_t last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

// Whether config.txt loads AutoBoot.suprx (a line not commented out).
bool loads(const std::string &configPath)
{
    std::string data;
    if (!fs::readFile(configPath, data)) {
        return false;
    }
    std::istringstream lines(data);
    std::string line;
    while (std::getline(lines, line)) {
        line = trim(line);
        if (!line.empty() && line[0] != '#' &&
            text::lower(line).find("autoboot.suprx") != std::string::npos) {
            return true;
        }
    }
    return false;
}

std::string bootFile(const std::string &ux0) { return ux0 + "/data/AutoBoot/boot.cfg"; }

} // namespace

Status status(const std::string &ux0, const std::string &ur0)
{
    Status result;
    result.pluginInstalled =
        loads(ux0 + "/tai/config.txt") || loads(ur0 + "/tai/config.txt");
    std::string data;
    if (fs::readFile(bootFile(ux0), data)) {
        result.bootsTitleId = trim(data);
    }
    return result;
}

bool enable(const std::string &ux0, const std::string &titleId,
            const std::string &previousFile, std::string &error)
{
    std::string current;
    fs::readFile(bootFile(ux0), current);
    current = trim(current);
    if (current != titleId && !previousFile.empty()) {
        fs::writeFile(previousFile, current);
    }
    if (!fs::makeDirectories(ux0 + "/data/AutoBoot") ||
        !fs::writeFile(bootFile(ux0), titleId)) {
        error = "Could not write " + bootFile(ux0) + ".";
        return false;
    }
    return true;
}

bool disable(const std::string &ux0, const std::string &previousFile, std::string &error)
{
    std::string previous;
    if (!previousFile.empty()) {
        fs::readFile(previousFile, previous);
        previous = trim(previous);
    }
    if (!previous.empty()) {
        if (!fs::writeFile(bootFile(ux0), previous)) {
            error = "Could not write " + bootFile(ux0) + ".";
            return false;
        }
    } else if (fs::fileExists(bootFile(ux0)) && !fs::removeFile(bootFile(ux0))) {
        error = "Could not remove " + bootFile(ux0) + ".";
        return false;
    }
    if (!previousFile.empty()) {
        fs::removeFile(previousFile);
    }
    return true;
}

} // namespace autoboot
