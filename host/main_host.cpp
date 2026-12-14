// EXP VITA no PC, com o mesmo código do console:
//
//   expvita_host --serve  --root DIR [--port N]
//       Só o servidor web e a fila de downloads (para os testes).
//   expvita_host --window --root DIR [--port N]
//       A interface numa janela. Setas = direcional, Z = ✕, X = ○, A = □,
//       S = △, Q/W = L/R, Enter = START. No teclado do "Vita", digite e
//       aperte Enter (Esc cancela).
//   expvita_host --script FILE --shots DIR --root DIR [--port N]
//       Sem janela: roda os comandos do arquivo e salva capturas de tela.
//       Comandos: wait N | press BOTÃO [N] | hold BOTÃO N | type TEXTO |
//       cancel | screen NOME | shot NOME
//
// DIR faz o papel do console: DIR/ux0, DIR/ur0, ... (as pastas que existirem).

#include "app.hpp"
#include "gfx.hpp"
#include "platform.hpp"
#include "service.hpp"

#include <SDL2/SDL.h>

#include <unistd.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <algorithm>
#include <map>
#include <sstream>
#include <string>

namespace platform {
void setHeldButtons(uint32_t buttons);
void setTouch(bool down, int x, int y);
void answerTextInput(const std::string &text, bool confirmed);
bool textInputOpen();
} // namespace platform

namespace {

volatile std::sig_atomic_t stopRequested = 0;
void onSignal(int) { stopRequested = 1; }

uint32_t buttonNamed(const std::string &name)
{
    static const std::map<std::string, uint32_t> names = {
        {"up", platform::Up},         {"down", platform::Down},
        {"left", platform::Left},     {"right", platform::Right},
        {"cross", platform::Cross},   {"circle", platform::Circle},
        {"triangle", platform::Triangle}, {"square", platform::Square},
        {"l", platform::L},           {"r", platform::R},
        {"start", platform::Start},   {"select", platform::Select},
    };
    const auto found = names.find(name);
    return found == names.end() ? 0 : found->second;
}

app::Config configFor(unsigned short port, bool screen)
{
    app::Config config;
    config.root = platform::mainRoot();
    config.downloads = config.root + "/download/";
    config.stagingFolder = platform::dataFolder() + "/staging";
    config.historyFile = platform::dataFolder() + "/history.tsv";
    config.queueFile = platform::dataFolder() + "/queue.txt";
    // Only with a screen to answer on: --serve (the smoke test) has none.
    if (screen) {
        config.gate = std::make_shared<devices::Gate>(platform::dataFolder() + "/devices.txt");
        config.gate->load();
    }
    config.places = {{"Downloads", config.root + "/download"},
                     {"VPKs", config.root + "/vpk"},
                     {"data", config.root + "/data"},
                     {"app", config.root + "/app"}};
    config.port = port;
    config.fallbackPort = 0;
    config.version = EXPVITA_VERSION;
    if (const char *ca = std::getenv("EXPVITA_CA")) {
        config.caFile = ca;
    }
    const std::string root = config.root;
    config.freeSpace = [root] { return platform::freeSpace(root); };
    config.totalSpace = [root] { return platform::totalSpace(root); };
    return config;
}

int serve(app::Service &service)
{
    std::printf("EXP VITA (PC) servindo %s em http://127.0.0.1:%u/\n",
                platform::mainRoot().c_str(), service.port());
    std::fflush(stdout);
    uint32_t shown = 0;
    while (!stopRequested) {
        usleep(200 * 1000);
        const auto list = service.activities();
        for (auto it = list.rbegin(); it != list.rend(); ++it) {
            if (it->id > shown && it->state != app::Activity::State::Running) {
                std::printf("[%u] %s: %s (%s)\n", it->id, it->name.c_str(),
                            it->state == app::Activity::State::Done ? "ok" : "falhou",
                            it->detail.c_str());
                std::fflush(stdout);
                shown = it->id;
            }
        }
    }
    return 0;
}

int window(app::Service &service)
{
    SDL_Window *win = SDL_CreateWindow("EXP VITA", SDL_WINDOWPOS_CENTERED,
                                       SDL_WINDOWPOS_CENTERED, ui::Gfx::Width,
                                       ui::Gfx::Height, 0);
    SDL_Renderer *renderer = SDL_CreateRenderer(
        win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (renderer == nullptr) {
        std::fprintf(stderr, "%s\n", SDL_GetError());
        return 1;
    }
    ui::Gfx gfx;
    std::string error;
    if (!gfx.init(renderer, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    ui::App app(gfx, service);
    const std::map<SDL_Keycode, uint32_t> keys = {
        {SDLK_UP, platform::Up},     {SDLK_DOWN, platform::Down},
        {SDLK_LEFT, platform::Left}, {SDLK_RIGHT, platform::Right},
        {SDLK_z, platform::Cross},   {SDLK_x, platform::Circle},
        {SDLK_a, platform::Square},  {SDLK_s, platform::Triangle},
        {SDLK_q, platform::L},       {SDLK_w, platform::R},
        {SDLK_RETURN, platform::Start}, {SDLK_BACKSPACE, platform::Select},
    };
    uint32_t held = 0;
    std::string typed;
    bool typing = false;
    Uint64 last = SDL_GetPerformanceCounter();
    bool mouseDown = false;
    while (!stopRequested && !app.wantsQuit()) {
        SDL_Event event;
        if (platform::textInputOpen() && !typing) {
            typing = true;
            typed.clear();
            SDL_StartTextInput();
            std::printf("Teclado aberto: digite na janela e aperte Enter.\n");
        }
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) {
                stopRequested = 1;
            } else if (typing && event.type == SDL_TEXTINPUT) {
                typed += event.text.text;
            } else if (typing && event.type == SDL_KEYDOWN) {
                if (event.key.keysym.sym == SDLK_RETURN || event.key.keysym.sym == SDLK_ESCAPE) {
                    platform::answerTextInput(typed, event.key.keysym.sym == SDLK_RETURN);
                    typing = false;
                    SDL_StopTextInput();
                } else if (event.key.keysym.sym == SDLK_BACKSPACE && !typed.empty()) {
                    typed.pop_back();
                }
            } else if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT) {
                mouseDown = true;
                platform::setTouch(true, event.button.x, event.button.y);
            } else if (event.type == SDL_MOUSEMOTION && mouseDown) {
                platform::setTouch(true, event.motion.x, event.motion.y);
            } else if (event.type == SDL_MOUSEBUTTONUP && event.button.button == SDL_BUTTON_LEFT) {
                mouseDown = false;
                platform::setTouch(false, event.button.x, event.button.y);
            } else if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) {
                const auto found = keys.find(event.key.keysym.sym);
                if (found != keys.end()) {
                    held = event.type == SDL_KEYDOWN ? (held | found->second)
                                                     : (held & ~found->second);
                }
            }
        }
        platform::setHeldButtons(typing ? 0 : held);
        const Uint64 now = SDL_GetPerformanceCounter();
        const double seconds = double(now - last) / SDL_GetPerformanceFrequency();
        last = now;
        app.frame(platform::buttons(), seconds);
        SDL_RenderPresent(renderer);
    }
    gfx.shutdown();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(win);
    return 0;
}

int script(app::Service &service, const std::string &file, const std::string &shots)
{
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, ui::Gfx::Width, ui::Gfx::Height,
                                                          32, SDL_PIXELFORMAT_RGBA32);
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(surface);
    ui::Gfx gfx;
    std::string error;
    if (renderer == nullptr || !gfx.init(renderer, error)) {
        std::fprintf(stderr, "%s %s\n", SDL_GetError(), error.c_str());
        return 1;
    }
    ui::App app(gfx, service);
    const auto step = [&](uint32_t buttons) {
        platform::setHeldButtons(buttons);
        app.frame(platform::buttons(), 1.0 / 60);
    };
    std::ifstream in(file);
    std::string line;
    int shotsTaken = 0;
    while (std::getline(in, line)) {
        std::istringstream words(line);
        std::string command;
        words >> command;
        if (command.empty() || command[0] == '#') {
            continue;
        }
        if (command == "wait") {
            int frames = 1;
            words >> frames;
            for (int i = 0; i < frames; ++i) step(0);
        } else if (command == "press") {
            std::string name;
            int times = 1;
            words >> name >> times;
            for (int i = 0; i < times; ++i) {
                step(buttonNamed(name));
                step(0);
            }
            for (int i = 0; i < 12; ++i) step(0); // let the animation settle
        } else if (command == "hold") {
            std::string name;
            int frames = 1;
            words >> name >> frames;
            for (int i = 0; i < frames; ++i) step(buttonNamed(name));
            step(0);
        } else if (command == "type" || command == "cancel") {
            std::string text;
            std::getline(words, text);
            if (!text.empty() && text[0] == ' ') text.erase(0, 1);
            platform::answerTextInput(text, command == "type");
            for (int i = 0; i < 4; ++i) step(0);
        } else if (command == "screen") {
            std::string name;
            words >> name;
            app.openScreen(name);
            for (int i = 0; i < 20; ++i) step(0);
        } else if (command == "sleep") {
            int ms = 0;
            words >> ms;
            usleep(ms * 1000);
            step(0);
        } else if (command == "tap") {
            // tap X Y: a finger down and up again, like a quick touch.
            int x = 0, y = 0;
            words >> x >> y;
            platform::setTouch(true, x, y);
            step(0);
            step(0);
            platform::setTouch(false, x, y);
            for (int i = 0; i < 4; ++i) step(0);
        } else if (command == "drag") {
            // drag X1 Y1 X2 Y2: the finger slides from one point to the other.
            int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
            words >> x1 >> y1 >> x2 >> y2;
            for (int i = 0; i <= 20; ++i) {
                platform::setTouch(true, x1 + (x2 - x1) * i / 20, y1 + (y2 - y1) * i / 20);
                step(0);
            }
            platform::setTouch(false, x2, y2);
            for (int i = 0; i < 4; ++i) step(0);
        } else if (command == "bench") {
            // bench N [botão]: N quadros (apertando o botão a cada 8, se dado)
            // e o tempo médio por quadro.
            int frames = 60;
            std::string name;
            words >> frames >> name;
            const uint32_t button = buttonNamed(name);
            const Uint64 start = SDL_GetPerformanceCounter();
            Uint64 worst = 0, last = start;
            unsigned draws = 0, mostDraws = 0;
            for (int i = 0; i < frames; ++i) {
                step(button != 0 && i % 8 == 0 ? button : 0);
                const Uint64 now = SDL_GetPerformanceCounter();
                worst = std::max(worst, now - last);
                last = now;
                draws += gfx.drawCalls();
                mostDraws = std::max(mostDraws, gfx.drawCalls());
            }
            const double freq = double(SDL_GetPerformanceFrequency());
            std::printf("bench %-12s %6.2f ms/quadro (pior %6.1f ms)  %4u draws/quadro (pico %u)\n",
                        name.c_str(), (last - start) * 1000.0 / freq / frames,
                        worst * 1000.0 / freq, draws / std::max(1, frames), mostDraws);
        } else if (command == "shot") {
            std::string name;
            words >> name;
            for (int i = 0; i < 30; ++i) step(0);
            SDL_RenderPresent(renderer);
            const std::string path = shots + "/" + name + ".bmp";
            SDL_SaveBMP(surface, path.c_str());
            ++shotsTaken;
        }
    }
    std::printf("%d captura(s) em %s\n", shotsTaken, shots.c_str());
    gfx.shutdown();
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(surface);
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    std::string mode = "serve", root = "console", file, shots = ".";
    unsigned short port = 8080;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (arg == "--serve" || arg == "--window") mode = arg.substr(2);
        else if (arg == "--script") { mode = "script"; file = value(); }
        else if (arg == "--shots") shots = value();
        else if (arg == "--root") root = value();
        else if (arg == "--port") port = static_cast<unsigned short>(std::atoi(value().c_str()));
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    platform::init(root);
    app::Service service;
    std::string error;
    if (!service.start(configFor(port, mode != "serve"), error)) {
        std::fprintf(stderr, "não abriu a porta: %s\n", error.c_str());
        return 1;
    }
    int result = 0;
    if (mode == "serve") {
        result = serve(service);
    } else {
        if (mode == "script") {
            setenv("SDL_VIDEODRIVER", "dummy", 1);
        }
        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            std::fprintf(stderr, "%s\n", SDL_GetError());
            return 1;
        }
        result = mode == "window" ? window(service) : script(service, file, shots);
        SDL_Quit();
    }
    service.stop();
    platform::shutdown();
    return result;
}
