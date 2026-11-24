// VitaDL on the PS Vita: brings up the network, runs app::Service (the web
// page and the download queue) on ux0:, and draws one screen with the
// page's address, a QR code of it and what is going on.

#include "service.hpp"

#include "qrcodegen.h"

#include <psp2/ctrl.h>
#include <psp2/io/devctl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#include <vita2d.h>

#include <curl/curl.h>

#include <cstdio>
#include <cstring>
#include <string>

// newlib's heap: the default is small, and uploads, downloads and curl with
// TLS all want room.
extern "C" {
int _newlib_heap_size_user = 96 * 1024 * 1024;
}

namespace {

constexpr int ScreenW = 960;
constexpr int ScreenH = 544;

// The page's colours (source/core/remote_page.cpp).
const unsigned int Background = RGBA8(243, 236, 190, 255);
const unsigned int Panel = RGBA8(250, 247, 230, 255);
const unsigned int Line = RGBA8(214, 205, 160, 255);
const unsigned int Accent = RGBA8(28, 147, 194, 255);
const unsigned int Ink = RGBA8(40, 46, 52, 255);
const unsigned int Muted = RGBA8(110, 108, 96, 255);
const unsigned int Good = RGBA8(63, 166, 90, 255);
const unsigned int Bad = RGBA8(204, 70, 60, 255);
const unsigned int White = RGBA8(255, 255, 255, 255);

alignas(64) char netMemory[1024 * 1024];

bool startNetwork()
{
    if (sceSysmoduleLoadModule(SCE_SYSMODULE_NET) < 0) {
        return false;
    }
    SceNetInitParam param;
    param.memory = netMemory;
    param.size = sizeof(netMemory);
    param.flags = 0;
    // A failure here is most often the network already being up, which is
    // fine; a real failure shows as no address below.
    sceNetInit(&param);
    sceNetCtlInit();
    return true;
}

// The Vita's address on Wi-Fi, or "" while it has none.
std::string ipAddress()
{
    int state = 0;
    if (sceNetCtlInetGetState(&state) < 0 ||
        state != SCE_NETCTL_STATE_CONNECTED) {
        return "";
    }
    SceNetCtlInfo info;
    std::memset(&info, 0, sizeof(info));
    if (sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &info) < 0) {
        return "";
    }
    return info.ip_address;
}

int64_t cardSpace(bool total)
{
    SceIoDevInfo info;
    std::memset(&info, 0, sizeof(info));
    if (sceIoDevctl("ux0:", 0x3001, nullptr, 0, &info, sizeof(info)) < 0) {
        return -1;
    }
    return total ? info.max_size : info.free_size;
}

std::string sizeText(uint64_t bytes)
{
    char text[32];
    if (bytes >= 1024ULL * 1024 * 1024) {
        std::snprintf(text, sizeof(text), "%.2f GB", bytes / 1073741824.0);
    } else if (bytes >= 1024ULL * 1024) {
        std::snprintf(text, sizeof(text), "%.1f MB", bytes / 1048576.0);
    } else if (bytes >= 1024) {
        std::snprintf(text, sizeof(text), "%.0f KB", bytes / 1024.0);
    } else {
        std::snprintf(text, sizeof(text), "%llu B",
                      static_cast<unsigned long long>(bytes));
    }
    return text;
}

class Screen {
public:
    explicit Screen(vita2d_pgf *font) : font_(font) {}

    void text(int x, int y, unsigned int color, float scale,
              const std::string &value)
    {
        vita2d_pgf_draw_text(font_, x, y, color, scale, value.c_str());
    }

    // Cuts value with "..." so it fits in width pixels.
    std::string fit(const std::string &value, float scale, int width)
    {
        if (vita2d_pgf_text_width(font_, scale, value.c_str()) <= width) {
            return value;
        }
        std::string cut = value;
        while (!cut.empty() &&
               vita2d_pgf_text_width(font_, scale, (cut + "...").c_str()) >
                   width) {
            cut.pop_back();
        }
        return cut + "...";
    }

    int width(const std::string &value, float scale)
    {
        return vita2d_pgf_text_width(font_, scale, value.c_str());
    }

private:
    vita2d_pgf *font_;
};

// The QR code of text, drawn in a white square of side size at x, y.
void drawQr(const std::string &text, int x, int y, int size)
{
    static uint8_t qr[qrcodegen_BUFFER_LEN_MAX];
    static uint8_t temp[qrcodegen_BUFFER_LEN_MAX];
    static std::string encoded;
    static bool ok = false;
    if (text != encoded) {
        encoded = text;
        ok = qrcodegen_encodeText(text.c_str(), temp, qr, qrcodegen_Ecc_MEDIUM,
                                  1, 10, qrcodegen_Mask_AUTO, true);
    }
    vita2d_draw_rectangle(x, y, size, size, White);
    if (!ok) {
        return;
    }
    const int modules = qrcodegen_getSize(qr);
    const int quiet = 2;
    const int cell = size / (modules + quiet * 2);
    const int offset = (size - cell * modules) / 2;
    for (int row = 0; row < modules; ++row) {
        for (int column = 0; column < modules; ++column) {
            if (qrcodegen_getModule(qr, column, row)) {
                vita2d_draw_rectangle(x + offset + column * cell,
                                      y + offset + row * cell, cell, cell,
                                      Ink);
            }
        }
    }
}

void drawActivity(Screen &screen, const app::Activity &activity, int y)
{
    const int left = 40;
    const int right = ScreenW - 40;
    vita2d_draw_rectangle(left, y, right - left, 44, Panel);

    const char *kind = activity.kind == app::Activity::Kind::Upload
                           ? "Received"
                       : activity.kind == app::Activity::Kind::Sent
                           ? "Sent"
                           : "Download";
    unsigned int color = Accent;
    std::string state;
    if (activity.state == app::Activity::State::Done) {
        color = Good;
        state = sizeText(activity.done);
    } else if (activity.state == app::Activity::State::Failed) {
        color = Bad;
        state = "Failed";
    } else if (activity.total > 0) {
        state = sizeText(activity.done) + " / " + sizeText(activity.total);
    } else {
        state = activity.done > 0 ? sizeText(activity.done) : "...";
    }

    vita2d_draw_rectangle(left, y, 6, 44, color);
    screen.text(left + 18, y + 19, color, 0.8f, kind);
    const int stateWidth = screen.width(state, 0.8f);
    screen.text(right - 12 - stateWidth, y + 19, Ink, 0.8f, state);
    screen.text(left + 120, y + 19, Ink, 0.85f,
                screen.fit(activity.name, 0.85f, right - left - 150 - stateWidth));
    screen.text(left + 120, y + 38, Muted, 0.65f,
                screen.fit(activity.detail, 0.65f, right - left - 150));

    if (activity.state == app::Activity::State::Running && activity.total > 0) {
        const float part = static_cast<float>(activity.done) /
                           static_cast<float>(activity.total);
        vita2d_draw_rectangle(left + 6, y + 41, (right - left - 6) * part, 3,
                              Accent);
    }
}

} // namespace

int main()
{
    vita2d_init();
    vita2d_set_clear_color(Background);
    vita2d_pgf *font = vita2d_load_default_pgf();
    Screen screen(font);

    const bool network = startNetwork();
    curl_global_init(CURL_GLOBAL_DEFAULT);

    app::Config config;
    config.root = "ux0:";
    config.downloads = "ux0:/download/";
    config.caFile = "app0:/cacert.pem";
    config.stagingFolder = "ux0:/data/VitaDL/staging";
    config.places = {{"Downloads", "ux0:/download"},
                     {"VPKs", "ux0:/vpk"},
                     {"data", "ux0:/data"},
                     {"app", "ux0:/app"}};
    config.port = 80;
    config.fallbackPort = 8080;
    config.version = VITADL_VERSION;
    config.freeSpace = [] { return cardSpace(false); };
    config.totalSpace = [] { return cardSpace(true); };

    app::Service service;
    std::string error;
    const bool serving = network && service.start(config, error);
    if (!network) {
        error = "The network could not start.";
    }

    SceCtrlData pad;
    uint32_t previous = 0;
    bool quit = false;
    int frame = 0;
    std::string address;
    int64_t freeBytes = cardSpace(false);

    while (!quit) {
        // VitaDL is meant to be left open while files arrive.
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);

        std::memset(&pad, 0, sizeof(pad));
        sceCtrlPeekBufferPositive(0, &pad, 1);
        const uint32_t pressed = pad.buttons & ~previous;
        previous = pad.buttons;
        if (pressed & SCE_CTRL_START) {
            quit = true;
        }

        // Asking the system every frame is wasted work; twice a second is
        // plenty for a Wi-Fi state and a free-space figure.
        if (frame % 30 == 0) {
            address = ipAddress();
            freeBytes = cardSpace(false);
        }
        ++frame;

        std::string url;
        if (!address.empty() && serving) {
            url = "http://" + address;
            if (service.port() != 80) {
                url += ":" + std::to_string(service.port());
            }
            url += "/";
        }

        vita2d_start_drawing();
        vita2d_clear_screen();

        // Top bar.
        vita2d_draw_rectangle(0, 0, ScreenW, 56, Panel);
        vita2d_draw_rectangle(0, 56, ScreenW, 2, Line);
        screen.text(40, 38, Accent, 1.4f, "VitaDL");
        const std::string wifi = address.empty() ? "No Wi-Fi" : "Wi-Fi " + address;
        vita2d_draw_fill_circle(ScreenW - 52 - screen.width(wifi, 0.85f), 30, 6,
                                address.empty() ? Bad : Good);
        screen.text(ScreenW - 40 - screen.width(wifi, 0.85f), 36, Ink, 0.85f,
                    wifi);

        // The address and its QR code.
        const int top = 82;
        if (!url.empty()) {
            drawQr(url, 40, top, 190);
            screen.text(260, top + 30, Muted, 0.9f,
                        "Open this on a computer or phone on the same Wi-Fi:");
            screen.text(260, top + 82, Accent, 2.0f, url);
            screen.text(260, top + 125, Ink, 0.85f,
                        "Drag files onto the page to copy them to ux0:,");
            screen.text(260, top + 150, Ink, 0.85f,
                        "or paste links and the Vita downloads them to ux0:/download.");
            screen.text(260, top + 178, Muted, 0.8f,
                        "Free on ux0: " +
                            (freeBytes >= 0 ? sizeText(freeBytes) : "?") +
                            (service.queued() > 0
                                 ? "   |   Links waiting: " +
                                       std::to_string(service.queued())
                                 : ""));
        } else {
            vita2d_draw_rectangle(40, top, 190, 190, Panel);
            screen.text(260, top + 60, Ink, 1.2f,
                        !serving && !error.empty() ? error
                                                   : "Waiting for Wi-Fi...");
            screen.text(260, top + 100, Muted, 0.85f,
                        "Connect the Vita to Wi-Fi in Settings > Network.");
        }

        // What happened, newest first.
        const int listTop = 300;
        screen.text(40, listTop - 8, Muted, 0.8f, "ACTIVITY");
        const auto activities = service.activities();
        if (activities.empty()) {
            screen.text(40, listTop + 30, Muted, 0.85f, "Nothing yet.");
        }
        int y = listTop;
        for (size_t i = 0; i < activities.size() && i < 4; ++i) {
            drawActivity(screen, activities[i], y);
            y += 50;
        }

        // Bottom bar.
        vita2d_draw_rectangle(0, ScreenH - 30, ScreenW, 30, Panel);
        screen.text(40, ScreenH - 9, Muted, 0.75f, "START: exit");
        screen.text(ScreenW - 40 - screen.width("v" VITADL_VERSION, 0.75f),
                    ScreenH - 9, Muted, 0.75f, "v" VITADL_VERSION);

        vita2d_end_drawing();
        vita2d_swap_buffers();
    }

    service.stop();
    curl_global_cleanup();
    vita2d_fini();
    vita2d_free_pgf(font);
    sceKernelExitProcess(0);
    return 0;
}
