#pragma once

// As telas do EXP VITA: Início, Arquivos, Downloads, Receber, Instalar VPK,
// Auto Organizar, Ajustes e Sobre, com o menu de opções, diálogos e o
// trabalho pesado (copiar, extrair, instalar) numa thread à parte.

#include "gfx.hpp"
#include "service.hpp"

#include <memory>

namespace ui {

class App {
public:
    App(Gfx &gfx, app::Service &service);
    ~App();

    // One frame: buttons held now (platform::Button bits) and the seconds
    // since the last frame.
    void frame(uint32_t buttons, double seconds);
    bool wantsQuit() const;

    // For the PC's screenshots: go straight to a screen by name.
    void openScreen(const std::string &name);

private:
    struct State;
    std::unique_ptr<State> state_;
};

// The text in the language in use: L("Files", "Arquivos").
const char *L(const char *english, const char *portuguese);

} // namespace ui
