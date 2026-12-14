// O "console" no PC: cada partição é uma pasta dentro de root (root/ux0,
// root/ur0, ...). Instalar um app copia a pasta preparada para
// root/ux0/app/<TITLE_ID>, como o instalador do sistema faria.

#include "platform.hpp"

#include "file_ops.hpp"
#include "fs_util.hpp"

#include <sys/statvfs.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace platform {

namespace {

std::string hostRoot = ".";
uint32_t heldButtons = 0;
bool typing = false;
int typedState = 0; // 0 waiting, 1 given, -1 cancelled
std::string typedText;
std::string typingTitle;

int64_t space(const std::string &path, bool total)
{
    struct statvfs info;
    if (statvfs(path.c_str(), &info) != 0) {
        return -1;
    }
    return static_cast<int64_t>(total ? info.f_blocks : info.f_bavail) *
           static_cast<int64_t>(info.f_frsize);
}

struct Known {
    const char *name;
    const char *label;
};

const Known Partitions[] = {
    {"ux0:", "Memory card"},  {"ur0:", "System storage"},
    {"uma0:", "USB / SD2Vita"}, {"imc0:", "Internal storage"},
    {"xmc0:", "Memory card (PS TV)"}, {"grw0:", "Game card (write)"},
};

} // namespace

// The host's own: what main_host.cpp feeds from the keyboard or a script.
void setHeldButtons(uint32_t buttons) { heldButtons = buttons; }

// The mouse (or a script's "tap") stands in for a finger.
namespace {
bool touching = false;
int touchX = 0, touchY = 0;
} // namespace
void setTouch(bool down, int x, int y)
{
    touching = down;
    touchX = x;
    touchY = y;
}
bool touchPoint(int &x, int &y)
{
    x = touchX;
    y = touchY;
    return touching;
}
// What the "keyboard" answers on a PC: main_host.cpp calls this when its
// script or the window has the text.
void answerTextInput(const std::string &text, bool confirmed)
{
    typedText = text;
    typedState = confirmed ? 1 : -1;
}
bool textInputOpen() { return typing; }
const std::string &textInputTitle() { return typingTitle; }

void init(const std::string &root)
{
    hostRoot = root.empty() ? "." : root;
    while (hostRoot.size() > 1 && hostRoot.back() == '/') {
        hostRoot.pop_back();
    }
    fs::makeDirectories(hostRoot + "/ux0");
}

void shutdown() {}

std::vector<Partition> partitions()
{
    std::vector<Partition> list;
    for (const Known &known : Partitions) {
        std::string folder = hostRoot + "/" + known.name;
        folder.pop_back(); // "ux0:" -> "ux0"
        if (!fileops::isFolder(folder)) {
            continue;
        }
        Partition partition;
        partition.name = known.name;
        partition.path = folder;
        partition.label = known.label;
        partition.freeBytes = space(folder, false);
        partition.totalBytes = space(folder, true);
        list.push_back(partition);
    }
    return list;
}

Partition partitionOf(const std::string &path)
{
    const auto list = partitions();
    for (const Partition &partition : list) {
        if (path.compare(0, partition.path.size(), partition.path) == 0) {
            return partition;
        }
    }
    return list.empty() ? Partition() : list.front();
}

int64_t freeSpace(const std::string &path) { return space(path, false); }
int64_t totalSpace(const std::string &path) { return space(path, true); }

std::string mainRoot() { return hostRoot + "/ux0"; }
std::string dataFolder() { return hostRoot + "/ux0/data/EXPVITA"; }

std::string asset(const std::string &name)
{
    const char *assets = std::getenv("EXPVITA_ASSETS");
    return std::string(assets != nullptr ? assets : "assets") + "/" + name;
}

std::string ipAddress()
{
    const char *ip = std::getenv("EXPVITA_IP");
    return ip != nullptr ? ip : "127.0.0.1";
}

std::string systemLanguage()
{
    const char *language = std::getenv("EXPVITA_LANG");
    return language != nullptr ? language : "pt";
}

bool circleConfirms() { return false; }

uint32_t buttons() { return heldButtons; }

void keepAwake() {}

std::string clockText()
{
    const char *fixed = std::getenv("EXPVITA_CLOCK");
    if (fixed != nullptr) {
        return fixed;
    }
    const std::time_t now = std::time(nullptr);
    std::tm local {};
    localtime_r(&now, &local);
    char text[8];
    std::strftime(text, sizeof(text), "%H:%M", &local);
    return text;
}

int64_t utcOffsetSeconds()
{
    const std::time_t now = std::time(nullptr);
    std::tm local {};
    localtime_r(&now, &local);
    return local.tm_gmtoff;
}

bool startTextInput(const std::string &title, const std::string &initial, Keyboard)
{
    typing = true;
    typingTitle = title;
    typedText = initial;
    typedState = 0;
    return true;
}

int pollTextInput(std::string &text)
{
    if (!typing) {
        return -1;
    }
    if (typedState == 0) {
        return 0;
    }
    typing = false;
    text = typedText;
    return typedState;
}

int installApp(const std::string &folder, const std::string &titleId,
               std::string &error)
{
    const std::string target = mainRoot() + "/app/" + titleId;
    fs::makeDirectories(mainRoot() + "/app");
    class Quiet : public fileops::Observer {
    public:
        bool cancelRequested() override { return false; }
    } quiet;
    uint64_t done = 0;
    if (fileops::exists(target)) {
        fileops::remove(target, quiet, done, 0);
    }
    done = 0;
    const auto result = fileops::copy(folder, target, quiet, done, 0);
    if (result.status != fileops::Status::Ok) {
        error = result.message;
        return -1;
    }
    return 0;
}

bool registeredApps(const std::vector<std::string> &titleIds, std::vector<int> &result, std::string &)
{
    // On a PC an app counts as missing from the list when its folder has a
    // file named ".unregistered" (for tests).
    result.clear();
    for (const std::string &id : titleIds) {
        result.push_back(fs::fileExists(mainRoot() + "/app/" + id + "/.unregistered") ? 0 : 1);
    }
    return true;
}

int uninstallApp(const std::string &titleId, std::string &error)
{
    const std::string target = mainRoot() + "/app/" + titleId;
    class Quiet : public fileops::Observer {
    public:
        bool cancelRequested() override { return false; }
    } quiet;
    uint64_t done = 0;
    if (fileops::remove(target, quiet, done, 0).status != fileops::Status::Ok) {
        error = "Could not remove " + target;
        return -1;
    }
    return 0;
}

bool launchUri(const std::string &uri, std::string &)
{
    // On a PC: say what the Vita would have been asked to open.
    std::printf("abrir: %s\n", uri.c_str());
    std::fflush(stdout);
    const char *log = std::getenv("EXPVITA_LAUNCH_LOG");
    if (log != nullptr) {
        fs::writeFile(log, uri);
    }
    return true;
}

std::string systemRoot() { return hostRoot + "/ur0"; }

std::string randomHex(int bytes)
{
    static const char hex[] = "0123456789abcdef";
    std::string out;
    FILE *file = std::fopen("/dev/urandom", "rb");
    for (int i = 0; i < bytes; ++i) {
        int c = file != nullptr ? std::fgetc(file) : std::rand();
        c &= 255;
        out += hex[c >> 4];
        out += hex[c & 15];
    }
    if (file != nullptr) std::fclose(file);
    return out;
}

bool appInstalled(const std::string &titleId)
{
    return fileops::isFolder(mainRoot() + "/app/" + titleId);
}

} // namespace platform
