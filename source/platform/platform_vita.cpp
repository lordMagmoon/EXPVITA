// O EXP VITA falando com o console: rede, idioma, botões, espaço das
// partições, teclado do sistema e o instalador de pacotes (promoter), como o
// VitaShell faz (package_installer.c, Copyright (C) 2015-2018 TheFloW, GPLv3).

#include "platform.hpp"

#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/devctl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/promoterutil.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
#include <psp2/touch.h>

#include <cstdio>
#include <cstring>

namespace platform {

namespace {

alignas(64) char netMemory[1024 * 1024];
bool circleEnter = false;
std::string language = "en";

struct Known {
    const char *name;
    const char *label;
};

const Known Partitions[] = {
    {"ux0:", "Memory card"},       {"ur0:", "System storage"},
    {"uma0:", "USB / SD2Vita"},    {"imc0:", "Internal storage"},
    {"xmc0:", "Memory card"},      {"grw0:", "Game card (write)"},
    {"gro0:", "Game card"},        {"ud0:", "Update"},
    {"vs0:", "System (vs0)"},      {"os0:", "System (os0)"},
    {"sa0:", "System (sa0)"},      {"pd0:", "System (pd0)"},
    {"tm0:", "System (tm0)"},      {"vd0:", "System (vd0)"},
};

bool spaceOf(const char *device, int64_t &freeBytes, int64_t &totalBytes)
{
    SceIoDevInfo info;
    std::memset(&info, 0, sizeof(info));
    if (sceIoDevctl(device, 0x3001, nullptr, 0, &info, sizeof(info)) < 0) {
        return false;
    }
    freeBytes = info.free_size;
    totalBytes = info.max_size;
    return true;
}

bool exists(const char *device)
{
    SceIoStat stat;
    std::memset(&stat, 0, sizeof(stat));
    return sceIoGetstat(device, &stat) >= 0;
}

std::string deviceOf(const std::string &path)
{
    const size_t colon = path.find(':');
    return colon == std::string::npos ? "ux0:" : path.substr(0, colon + 1);
}

// The package installer lives in system modules that are loaded only while
// it is used, the way VitaShell does it.
int loadPaf()
{
    static uint32_t argp[] = {0x180000, 0xFFFFFFFF, 0xFFFFFFFF, 1,
                              0xFFFFFFFF, 0xFFFFFFFF};
    int result = -1;
    SceSysmoduleOpt option;
    std::memset(&option, 0, sizeof(option));
    option.flags = sizeof(option);
    option.result = &result;
    option.unused[0] = -1;
    option.unused[1] = -1;
    return sceSysmoduleLoadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF,
                                                 sizeof(argp), argp, &option);
}

void unloadPaf()
{
    SceSysmoduleOpt option;
    std::memset(&option, 0, sizeof(option));
    sceSysmoduleUnloadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, 0, nullptr,
                                            &option);
}

bool startPromoter(int &code)
{
    code = loadPaf();
    if (code < 0) {
        return false;
    }
    code = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
    if (code < 0) {
        unloadPaf();
        return false;
    }
    code = scePromoterUtilityInit();
    if (code < 0) {
        sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
        unloadPaf();
        return false;
    }
    return true;
}

void stopPromoter()
{
    scePromoterUtilityExit();
    sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
    unloadPaf();
}

std::string hexCode(int code)
{
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", static_cast<unsigned>(code));
    return text;
}

// The system keyboard's buffers, in UTF-16 as it wants them.
SceWChar16 imeTitle[128];
SceWChar16 imeInitial[SCE_IME_DIALOG_MAX_TEXT_LENGTH + 1];
SceWChar16 imeBuffer[SCE_IME_DIALOG_MAX_TEXT_LENGTH + 1];
bool imeOpen = false;

void toUtf16(const std::string &in, SceWChar16 *out, size_t capacity)
{
    size_t n = 0;
    for (size_t i = 0; i < in.size() && n + 1 < capacity;) {
        uint32_t c = static_cast<unsigned char>(in[i]);
        int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        c &= extra == 3 ? 0x07 : extra == 2 ? 0x0F : extra == 1 ? 0x1F : 0x7F;
        ++i;
        for (int k = 0; k < extra && i < in.size(); ++k, ++i) {
            c = (c << 6) | (static_cast<unsigned char>(in[i]) & 0x3F);
        }
        if (c >= 0x10000) {
            if (n + 2 >= capacity) {
                break;
            }
            c -= 0x10000;
            out[n++] = static_cast<SceWChar16>(0xD800 + (c >> 10));
            out[n++] = static_cast<SceWChar16>(0xDC00 + (c & 0x3FF));
        } else {
            out[n++] = static_cast<SceWChar16>(c);
        }
    }
    out[n] = 0;
}

std::string toUtf8(const SceWChar16 *in)
{
    std::string out;
    for (size_t i = 0; in[i] != 0; ++i) {
        uint32_t c = in[i];
        if (c >= 0xD800 && c < 0xDC00 && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (in[i + 1] - 0xDC00);
            ++i;
        }
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    return out;
}

} // namespace

void init(const std::string &)
{
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    SceNetInitParam param;
    param.memory = netMemory;
    param.size = sizeof(netMemory);
    param.flags = 0;
    // A failure is most often the network being up already; no address
    // later is how a real failure shows.
    sceNetInit(&param);
    sceNetCtlInit();
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

    SceAppUtilInitParam init;
    SceAppUtilBootParam boot;
    std::memset(&init, 0, sizeof(init));
    std::memset(&boot, 0, sizeof(boot));
    sceAppUtilInit(&init, &boot);
    SceCommonDialogConfigParam config;
    sceCommonDialogConfigParamInit(&config);
    int value = 0;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &value) >= 0) {
        language = (value == SCE_SYSTEM_PARAM_LANG_PORTUGUESE_BR ||
                    value == SCE_SYSTEM_PARAM_LANG_PORTUGUESE_PT)
                       ? "pt"
                       : "en";
        config.language = static_cast<SceSystemParamLang>(value);
    }
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &value) >= 0) {
        circleEnter = value == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE;
        config.enterButtonAssign = static_cast<SceSystemParamEnterButtonAssign>(value);
    }
    sceCommonDialogSetConfigParam(&config);

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
}

void shutdown()
{
    sceNetCtlTerm();
    sceNetTerm();
    sceAppUtilShutdown();
}

std::vector<Partition> partitions()
{
    std::vector<Partition> list;
    for (const Known &known : Partitions) {
        if (!exists(known.name)) {
            continue;
        }
        Partition partition;
        partition.name = known.name;
        partition.path = known.name;
        partition.label = known.label;
        spaceOf(known.name, partition.freeBytes, partition.totalBytes);
        list.push_back(partition);
    }
    return list;
}

Partition partitionOf(const std::string &path)
{
    const std::string device = deviceOf(path);
    for (const Partition &partition : partitions()) {
        if (partition.name == device) {
            return partition;
        }
    }
    Partition fallback;
    fallback.name = device;
    fallback.path = device;
    return fallback;
}

int64_t freeSpace(const std::string &path)
{
    int64_t freeBytes = -1, totalBytes = -1;
    spaceOf(deviceOf(path).c_str(), freeBytes, totalBytes);
    return freeBytes;
}

int64_t totalSpace(const std::string &path)
{
    int64_t freeBytes = -1, totalBytes = -1;
    spaceOf(deviceOf(path).c_str(), freeBytes, totalBytes);
    return totalBytes;
}

std::string mainRoot() { return "ux0:"; }
std::string dataFolder() { return "ux0:/data/EXPVITA"; }
std::string asset(const std::string &name) { return "app0:/assets/" + name; }

std::string ipAddress()
{
    int state = 0;
    if (sceNetCtlInetGetState(&state) < 0 || state != SCE_NETCTL_STATE_CONNECTED) {
        return "";
    }
    SceNetCtlInfo info;
    std::memset(&info, 0, sizeof(info));
    if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) < 0) {
        return "";
    }
    return info.ip_address;
}

std::string systemLanguage() { return language; }
bool circleConfirms() { return circleEnter; }

uint32_t buttons()
{
    SceCtrlData pad;
    std::memset(&pad, 0, sizeof(pad));
    sceCtrlPeekBufferPositive(0, &pad, 1);
    uint32_t held = 0;
    const struct {
        uint32_t vita;
        uint32_t ours;
    } map[] = {
        {SCE_CTRL_UP, Up},         {SCE_CTRL_DOWN, Down},
        {SCE_CTRL_LEFT, Left},     {SCE_CTRL_RIGHT, Right},
        {SCE_CTRL_CROSS, Cross},   {SCE_CTRL_CIRCLE, Circle},
        {SCE_CTRL_TRIANGLE, Triangle}, {SCE_CTRL_SQUARE, Square},
        {SCE_CTRL_LTRIGGER, L},    {SCE_CTRL_RTRIGGER, R},
        {SCE_CTRL_START, Start},   {SCE_CTRL_SELECT, Select},
    };
    for (const auto &button : map) {
        if (pad.buttons & button.vita) {
            held |= button.ours;
        }
    }
    // The left stick moves like the D-pad.
    if (pad.ly < 40) held |= Up;
    if (pad.ly > 215) held |= Down;
    if (pad.lx < 40) held |= Left;
    if (pad.lx > 215) held |= Right;
    return held;
}

std::string randomHex(int bytes)
{
    static const char hex[] = "0123456789abcdef";
    std::string out;
    unsigned char buffer[64];
    while (bytes > 0) {
        const int n = bytes > 64 ? 64 : bytes;
        sceKernelGetRandomNumber(buffer, n);
        for (int i = 0; i < n; ++i) {
            out += hex[buffer[i] >> 4];
            out += hex[buffer[i] & 15];
        }
        bytes -= n;
    }
    return out;
}

void keepAwake()
{
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
}

std::string clockText()
{
    SceDateTime time;
    std::memset(&time, 0, sizeof(time));
    sceRtcGetCurrentClockLocalTime(&time);
    char text[16];
    std::snprintf(text, sizeof(text), "%02u:%02u", time.hour, time.minute);
    return text;
}

int64_t utcOffsetSeconds()
{
    SceRtcTick utc, local;
    if (sceRtcGetCurrentTick(&utc) < 0 || sceRtcConvertUtcToLocalTime(&utc, &local) < 0) {
        return 0;
    }
    // Ticks are microseconds.
    return static_cast<int64_t>(local.tick - utc.tick) / 1000000;
}

bool startTextInput(const std::string &title, const std::string &initial,
                    Keyboard kind)
{
    if (imeOpen) {
        return false;
    }
    toUtf16(title, imeTitle, sizeof(imeTitle) / sizeof(imeTitle[0]));
    toUtf16(initial, imeInitial, sizeof(imeInitial) / sizeof(imeInitial[0]));
    std::memset(imeBuffer, 0, sizeof(imeBuffer));
    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.supportedLanguages = 0;
    param.languagesForced = SCE_FALSE;
    param.type = kind == Keyboard::Url ? SCE_IME_TYPE_URL : SCE_IME_TYPE_DEFAULT;
    param.option = 0;
    param.textBoxMode = SCE_IME_DIALOG_TEXTBOX_MODE_WITH_CLEAR;
    param.maxTextLength = SCE_IME_DIALOG_MAX_TEXT_LENGTH;
    param.title = imeTitle;
    param.initialText = imeInitial;
    param.inputTextBuffer = imeBuffer;
    if (sceImeDialogInit(&param) < 0) {
        return false;
    }
    imeOpen = true;
    return true;
}

int pollTextInput(std::string &text)
{
    if (!imeOpen) {
        return -1;
    }
    if (sceImeDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED) {
        return 0;
    }
    SceImeDialogResult result;
    std::memset(&result, 0, sizeof(result));
    sceImeDialogGetResult(&result);
    sceImeDialogTerm();
    imeOpen = false;
    if (result.button != SCE_IME_DIALOG_BUTTON_ENTER) {
        return -1;
    }
    text = toUtf8(imeBuffer);
    return 1;
}

int installApp(const std::string &folder, const std::string &, std::string &error)
{
    // The installer wants "ux0:data/pkg", not "ux0:/data/pkg".
    std::string path = folder;
    const size_t colon = path.find(":/");
    if (colon != std::string::npos) {
        path.erase(colon + 1, 1);
    }
    int code = 0;
    if (!startPromoter(code)) {
        error = "The system's package installer did not start (" + hexCode(code) +
                "). Turn on \"Enable Unsafe Homebrew\" in Settings > HENkaku Settings.";
        return code;
    }
    code = scePromoterUtilityPromotePkgWithRif(path.c_str(), 1);
    stopPromoter();
    if (code < 0) {
        error = "The system refused the package (" + hexCode(code) + ").";
    }
    return code < 0 ? code : 0;
}

bool registeredApps(const std::vector<std::string> &titleIds, std::vector<int> &result, std::string &error)
{
    result.assign(titleIds.size(), -1);
    int code = 0;
    if (!startPromoter(code)) {
        error = "The system's package installer did not start (" + hexCode(code) + ").";
        return false;
    }
    for (size_t i = 0; i < titleIds.size(); ++i) {
        int res = 0;
        const int ret = scePromoterUtilityCheckExist(titleIds[i].c_str(), &res);
        result[i] = ret >= 0 ? 1 : 0;
    }
    stopPromoter();
    return true;
}

int uninstallApp(const std::string &titleId, std::string &error)
{
    sceAppMgrDestroyOtherApp();
    int code = 0;
    if (!startPromoter(code)) {
        error = "The system's package installer did not start (" + hexCode(code) + ").";
        return code;
    }
    code = scePromoterUtilityDeletePkg(titleId.c_str());
    stopPromoter();
    if (code < 0) {
        error = "The system did not remove the app (" + hexCode(code) + ").";
    }
    return code < 0 ? code : 0;
}

bool launchUri(const std::string &uri, std::string &error)
{
    // The same call and flags lpp-vita's System.executeUri makes, which is
    // how RetroFlow opens RetroArch and the games.
    const int code = sceAppMgrLaunchAppByUri(0xFFFFF, uri.c_str());
    if (code < 0) {
        error = "The system did not open it (" + hexCode(code) + ").";
        return false;
    }
    return true;
}

std::string systemRoot() { return "ur0:"; }

bool appInstalled(const std::string &titleId)
{
    SceIoStat stat;
    std::memset(&stat, 0, sizeof(stat));
    return sceIoGetstat(("ux0:app/" + titleId).c_str(), &stat) >= 0;
}

bool touchPoint(int &x, int &y)
{
    SceTouchData data;
    if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &data, 1) < 1 || data.reportNum < 1) {
        return false;
    }
    // The panel reports 1920 x 1088: twice the screen.
    x = data.report[0].x / 2;
    y = data.report[0].y / 2;
    return true;
}

} // namespace platform
