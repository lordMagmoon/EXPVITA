// EXP VITA no PS Vita: liga a plataforma (rede, idioma, botões), o serviço
// (página web e downloads) e a interface (SDL2) e roda um quadro por vez.

#include "app.hpp"
#include "gfx.hpp"
#include "platform.hpp"
#include "service.hpp"
#include "ssl_threads.hpp"

#include <SDL2/SDL.h>
#include <curl/curl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>

#include <string>

// O heap do newlib: uploads, downloads com TLS e as texturas de texto querem
// espaço; o padrão é pequeno.
extern "C" {
int _newlib_heap_size_user = 96 * 1024 * 1024;
}

int main()
{
    // The clocks VitaShell runs at. An app starts slower (333 MHz, with the
    // GPU well below its top), and the menus would drop frames.
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    platform::init("");
    net::initSslThreads(); // before any thread
    curl_global_init(CURL_GLOBAL_DEFAULT);

    SDL_Init(SDL_INIT_VIDEO);
    SDL_Window *window = SDL_CreateWindow("EXP VITA", SDL_WINDOWPOS_UNDEFINED,
                                          SDL_WINDOWPOS_UNDEFINED, ui::Gfx::Width,
                                          ui::Gfx::Height, 0);
    // The Vita's own GPU path. VitaSDK's SDL2 also has OpenGL ES through
    // vitaGL, which it would pick first, and which is much slower.
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "VITA gxm");
    SDL_SetHint(SDL_HINT_RENDER_BATCHING, "1");
    SDL_Renderer *renderer = SDL_CreateRenderer(
        window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (renderer == nullptr) {
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "");
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
    }

    ui::Gfx gfx;
    std::string error;
    gfx.init(renderer, error);

    app::Config config;
    config.root = platform::mainRoot();
    config.downloads = "ux0:/download/";
    config.caFile = "app0:/cacert.pem";
    config.stagingFolder = platform::dataFolder() + "/staging";
    config.historyFile = platform::dataFolder() + "/history.tsv";
    config.queueFile = platform::dataFolder() + "/queue.txt";
    config.gate = std::make_shared<devices::Gate>(platform::dataFolder() + "/devices.txt");
    config.gate->load();
    config.places = {{"Downloads", "ux0:/download"},
                     {"VPKs", "ux0:/vpk"},
                     {"data", "ux0:/data"},
                     {"app", "ux0:/app"}};
    // Porta 80 deixa o endereço só com o IP; se o sistema recusar, 8080, e a
    // tela Receber mostra o motivo.
    config.port = 80;
    config.fallbackPort = 8080;
    config.version = EXPVITA_VERSION;
    config.freeSpace = [] { return platform::freeSpace("ux0:"); };
    config.totalSpace = [] { return platform::totalSpace("ux0:"); };

    app::Service service;
    service.start(config, error);

    {
        ui::App app(gfx, service);
        Uint64 last = SDL_GetPerformanceCounter();
        bool running = true;
        while (running && !app.wantsQuit()) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                if (event.type == SDL_QUIT) {
                    running = false;
                }
            }
            const Uint64 now = SDL_GetPerformanceCounter();
            double seconds = double(now - last) / SDL_GetPerformanceFrequency();
            last = now;
            if (seconds > 0.1) {
                seconds = 0.1;
            }
            app.frame(platform::buttons(), seconds);
            SDL_RenderPresent(renderer);
        }
    }

    service.stop();
    gfx.shutdown();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    curl_global_cleanup();
    platform::shutdown();
    sceKernelExitProcess(0);
    return 0;
}
