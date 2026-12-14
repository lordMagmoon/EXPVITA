#pragma once

// What differs between the PS Vita and a PC. platform_vita.cpp talks to the
// console; platform_host.cpp stands in for it on a PC, with a folder in
// place of each partition, so the same interface and logic can be run and
// looked at without the console.

#include <cstdint>
#include <string>
#include <vector>

namespace platform {

struct Partition {
    std::string name; // "ux0:"
    std::string path; // what to list: "ux0:" on the Vita, a folder on a PC
    std::string label; // "Memory card"
    int64_t freeBytes = -1;
    int64_t totalBytes = -1;
};

// Buttons, as one bit each.
enum Button : uint32_t {
    Up = 1u << 0,
    Down = 1u << 1,
    Left = 1u << 2,
    Right = 1u << 3,
    Cross = 1u << 4,
    Circle = 1u << 5,
    Triangle = 1u << 6,
    Square = 1u << 7,
    L = 1u << 8,
    R = 1u << 9,
    Start = 1u << 10,
    Select = 1u << 11,
};

// Starts what the rest needs: on the Vita the network, the app utility and
// the controller. root is used on a PC only: the folder standing in for
// the console's partitions (root/ux0, root/ur0, ...).
void init(const std::string &root);
void shutdown();

// The partitions that are there, with their space.
std::vector<Partition> partitions();
// The partition path starts with, or the first one.
Partition partitionOf(const std::string &path);
int64_t freeSpace(const std::string &path);
int64_t totalSpace(const std::string &path);

// "ux0:" on the Vita, root/ux0 on a PC: where the web page and downloads
// live.
std::string mainRoot();
// EXP VITA's own folder: ux0:data/EXPVITA on the Vita.
std::string dataFolder();
// A file shipped with the app: app0:assets/<name> on the Vita.
std::string asset(const std::string &name);

std::string ipAddress(); // "" without Wi-Fi
// "pt" or "en", from the system's language.
std::string systemLanguage();
// Whether the system puts Circle on confirm (Japanese consoles).
bool circleConfirms();

// The buttons held now, as Button bits. On a PC they come from the
// keyboard or a script (see host/main_host.cpp).
uint32_t buttons();

// The front touch screen: true while a finger is on it, with where, in
// screen pixels (960 x 544).
bool touchPoint(int &x, int &y);
// Keeps the console from going to sleep; call it every frame.
void keepAwake();
// bytes random bytes from the system, as hexadecimal text.
std::string randomHex(int bytes);
// The local time as "14:05".
std::string clockText();
// Seconds to add to a UTC time (from time()) to show it in local time.
int64_t utcOffsetSeconds();

// The system keyboard. start opens it with a title and the text to begin
// with (url picks a keyboard for addresses); poll answers 0 while it is
// open, 1 with the text once confirmed, -1 when it was cancelled.
enum class Keyboard { Text, Url };
bool startTextInput(const std::string &title, const std::string &initial,
                    Keyboard kind = Keyboard::Text);
int pollTextInput(std::string &text);

// Installs the app unpacked in folder, which holds sce_sys/param.sfo and
// sce_sys/package/head.bin, through the system's package installer. Returns
// 0 or the system's error code, with error set for people.
int installApp(const std::string &folder, const std::string &titleId,
               std::string &error);
// Removes an installed app and its data from the LiveArea.
int uninstallApp(const std::string &titleId, std::string &error);
// For each title ID: 1 when the system's app list has it, 0 when not, -1
// when it could not tell (scePromoterUtilityCheckExist). False, with error,
// when the installer did not start.
bool registeredApps(const std::vector<std::string> &titleIds, std::vector<int> &result, std::string &error);
// Whether an app with this title ID is installed.
bool appInstalled(const std::string &titleId);

// Opens another app ("psgm:play?titleid=...&param=..."). EXP VITA should
// close right after, as the system then switches to it. False with error set
// when the system refused.
bool launchUri(const std::string &uri, std::string &error);

// "ur0:" on the Vita, root/ur0 on a PC: where LiveArea keeps app icons.
std::string systemRoot();

} // namespace platform
