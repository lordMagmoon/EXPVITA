// VitaDL no PC: o mesmo serviço (servidor + fila de downloads) que roda no
// Vita, servindo uma pasta comum no lugar de ux0:. Serve para testar
// arrastar e soltar, envio de links e o gerenciador de arquivos sem console.
//
//   ./build/vitadl_host <pasta> [porta]
//
// Depois abra http://127.0.0.1:<porta>/ no navegador (pelo IP: a página
// recusa "localhost", como recusaria qualquer nome que não seja o console).

#include "service.hpp"

#include <sys/statvfs.h>
#include <unistd.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

volatile std::sig_atomic_t stopRequested = 0;

void onSignal(int) { stopRequested = 1; }

int64_t space(const std::string &folder, bool total)
{
    struct statvfs info;
    if (statvfs(folder.c_str(), &info) != 0) {
        return -1;
    }
    return static_cast<int64_t>(total ? info.f_blocks : info.f_bavail) *
           static_cast<int64_t>(info.f_frsize);
}

const char *stateName(app::Activity::State state)
{
    switch (state) {
    case app::Activity::State::Running: return "em andamento";
    case app::Activity::State::Done: return "ok";
    case app::Activity::State::Failed: return "falhou";
    }
    return "";
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "uso: %s <pasta> [porta]\n", argv[0]);
        return 2;
    }
    std::string root = argv[1];
    while (root.size() > 1 && root.back() == '/') {
        root.pop_back();
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    app::Config config;
    config.root = root;
    config.downloads = root + "/download/";
    config.stagingFolder = root + "/data/VitaDL/staging";
    config.places = {{"Downloads", root + "/download"},
                     {"VPKs", root + "/vpk"},
                     {"data", root + "/data"}};
    config.port = argc > 2 ? static_cast<unsigned short>(std::atoi(argv[2]))
                           : 8080;
    config.fallbackPort = 0;
    config.freeSpace = [root] { return space(root, false); };
    config.totalSpace = [root] { return space(root, true); };

    app::Service service;
    std::string error;
    if (!service.start(config, error)) {
        std::fprintf(stderr, "não abriu a porta: %s\n", error.c_str());
        return 1;
    }
    std::printf("VitaDL (PC) servindo %s em http://127.0.0.1:%u/\n",
                root.c_str(), service.port());
    std::fflush(stdout);

    // Mostra cada atividade quando ela termina, como a tela do Vita mostra.
    uint32_t shown = 0;
    while (!stopRequested) {
        usleep(200 * 1000);
        const auto list = service.activities();
        for (auto it = list.rbegin(); it != list.rend(); ++it) {
            if (it->id > shown && it->state != app::Activity::State::Running) {
                std::printf("[%u] %s: %s (%s) %llu bytes\n", it->id,
                            it->name.c_str(), stateName(it->state),
                            it->detail.c_str(),
                            static_cast<unsigned long long>(it->done));
                std::fflush(stdout);
                shown = it->id;
            }
        }
    }
    service.stop();
    return 0;
}
