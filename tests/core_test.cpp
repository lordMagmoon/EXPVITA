// Testes das partes novas que não precisam do console: SHA-1, param.sfo,
// head.bin, instalação de VPK (com o "instalador" do PC) e Auto Organizar.
//
//   tests/core_test.sh   (gera os VPKs de teste e roda este programa)

#include "archives.hpp"
#include "autoboot.hpp"
#include "catalog.hpp"
#include "alive.hpp"
#include "collections.hpp"
#include "requirements.hpp"
#include "saves.hpp"
#include "tweaks.hpp"
#include "ftp_server.hpp"
#include "devices.hpp"
#include "zip_writer.hpp"
#include "shellplugin.hpp"
#include "psp.hpp"
#include "store.hpp"
#include "update.hpp"
#include "file_ops.hpp"
#include "fs_util.hpp"
#include "library.hpp"
#include "organize.hpp"
#include "platform.hpp"
#include "sha1.hpp"
#include "vpk.hpp"

#include <cstdio>
#include <set>
#include <string>

namespace {

int failures = 0;

void check(bool ok, const std::string &what)
{
    std::printf("%s  %s\n", ok ? "ok    " : "FALHOU", what.c_str());
    if (!ok) {
        ++failures;
    }
}

std::string hex(const uint8_t *data, size_t size)
{
    static const char *digits = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < size; ++i) {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 15];
    }
    return out;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 5) {
        std::fprintf(stderr, "uso: %s <raiz> <port.vpk> <full.vpk> <eboot grande>\n", argv[0]);
        return 2;
    }
    const std::string root = argv[1];
    const std::string portVpk = argv[2];
    const std::string fullVpk = argv[3];
    platform::init(root);
    const std::string ux0 = platform::mainRoot();

    uint8_t digest[20];
    sha1::hash("abc", 3, digest);
    check(hex(digest, 20) == "a9993e364706816aba3e25717850c26c9cd0d89d", "SHA-1 de \"abc\"");

    vpk::Info info;
    std::string error;
    check(vpk::inspect(portVpk, ux0 + "/data/EXPVITA/scratch", info, error),
          "ler VPK sem instalar: " + error);
    check(info.titleId == "PORT00001" && info.title == "Port de Teste" &&
              info.version == "01.00",
          "título, ID e versão do param.sfo (" + info.titleId + ", " + info.title + ")");
    check(!info.extendedPermissions, "homebrew comum não pede permissões extras");

    vpk::Info full;
    check(vpk::inspect(fullVpk, ux0 + "/data/EXPVITA/scratch", full, error) &&
              full.extendedPermissions,
          "app com permissões extras é detectado (aviso antes de instalar)");

    vpk::Progress progress;
    vpk::Info installed;
    const bool ok = vpk::install(portVpk, ux0 + "/data/pkg", installed, progress, error);
    check(ok, "instalar VPK: " + error);
    std::string head;
    check(fs::readFile(ux0 + "/app/PORT00001/sce_sys/package/head.bin", head) &&
              head.size() == 1072 && head.compare(0x30, 9, "EP9000-PO") == 0,
          "head.bin gerado (1072 bytes, content ID preenchido)");
    check(fs::fileExists(ux0 + "/app/PORT00001/eboot.bin"), "arquivos do app no lugar");
    check(!fs::directoryExists(ux0 + "/data/pkg") ||
              fs::listEntries(ux0 + "/data/pkg").empty(),
          "pasta de trabalho limpa depois de instalar");

    // Auto Organizar: um arquivo solto, uma pasta vazia, e o port sem dados.
    // Só mexe no que é da pessoa: nada de pastas da raiz ou de ux0:data, nem
    // arquivos de texto/configuração da raiz (um Vita quebrou assim).
    fs::writeFile(ux0 + "/jogo.vpk", "x");
    fs::writeFile(ux0 + "/id.dat", "sistema");
    fs::writeFile(ux0 + "/config.txt", "de algum plugin");
    fs::writeFile(ux0 + "/ajustes.ini", "de algum plugin");
    fs::makeDirectories(ux0 + "/data/vazia");
    fs::makeDirectories(ux0 + "/qualquer");
    fs::makeDirectories(ux0 + "/download/vazia");
    fs::makeDirectories(ux0 + "/tai");
    organize::Report report = organize::scan(ux0);
    bool loose = false, emptyDir = false, missing = false, touchedSystem = false,
         touchedRisky = false;
    for (const auto &f : report.findings) {
        loose |= f.kind == organize::Kind::LooseFile && f.path == ux0 + "/jogo.vpk" &&
                 f.destination == ux0 + "/vpk";
        emptyDir |= f.kind == organize::Kind::EmptyFolder && f.path == ux0 + "/download/vazia";
        missing |= f.kind == organize::Kind::MissingData && f.path == ux0 + "/data/gtasa" &&
                   f.appTitle == "Port de Teste";
        touchedSystem |= f.path == ux0 + "/id.dat" || f.path == ux0 + "/tai";
        touchedRisky |= f.path == ux0 + "/config.txt" || f.path == ux0 + "/ajustes.ini" ||
                        f.path == ux0 + "/data/vazia" || f.path == ux0 + "/qualquer";
    }
    check(loose, "arquivo .vpk solto vai para ux0:/vpk");
    check(emptyDir, "pasta vazia em ux0:/download é encontrada");
    check(missing, "port sem ux0:data/gtasa é avisado");
    check(!touchedSystem, "id.dat e tai (sistema) não são tocados");
    check(!touchedRisky, "pastas vazias da raiz/de data e .txt/.ini da raiz nunca são tocados");
    check(report.appsChecked == 1, "um app verificado");

    const std::string log = root + "/organize_log.txt";
    const organize::Applied applied = organize::apply(report, log);
    check(applied.moved == 1 && fs::fileExists(ux0 + "/vpk/jogo.vpk"), "arquivo movido");
    check(applied.removed >= 1 && !fs::directoryExists(ux0 + "/download/vazia"), "pasta vazia removida");
    const organize::Undone undone = organize::undo(log);
    check(undone.files == 1 && fs::fileExists(ux0 + "/jogo.vpk") && !fs::fileExists(ux0 + "/vpk/jogo.vpk"),
          "desfazer: o arquivo volta para a raiz");
    check(undone.folders >= 1 && fs::directoryExists(ux0 + "/download/vazia") &&
              fs::fileExists(log + ".undone") && !fs::fileExists(log),
          "desfazer: a pasta é recriada e o registro fica marcado como desfeito");
    fs::removeFile(ux0 + "/jogo.vpk");

    fs::makeDirectories(ux0 + "/data/gtasa");
    fs::makeDirectories(ux0 + "/data/EXPVITA/staging");
    report = organize::scan(ux0);
    bool emptyData = false;
    for (const auto &f : report.findings) {
        emptyData |= f.kind == organize::Kind::EmptyData && f.path == ux0 + "/data/gtasa";
    }
    check(emptyData, "pasta de dados vazia do port é avisada");
    bool offeredForDeletion = false;
    for (const auto &f : report.findings) {
        offeredForDeletion |= f.kind == organize::Kind::EmptyFolder &&
                              (f.path == ux0 + "/data/gtasa" ||
                               f.path.find("/data/EXPVITA") != std::string::npos);
    }
    check(!offeredForDeletion, "pasta de dados de app e a do EXP VITA nunca são oferecidas para apagar");
    fs::writeFile(ux0 + "/data/gtasa/main.obb", "dados");
    report = organize::scan(ux0);
    check(report.count(organize::Kind::MissingData) == 0 &&
              report.count(organize::Kind::EmptyData) == 0,
          "com os dados no lugar, nada é avisado");

    // Um jogo oficial: eboot.bin criptografado. Mesmo que os bytes pareçam
    // um caminho, não se lê (era o que levava minutos por jogo).
    {
        std::string self(0x300, '\0');
        self.replace(0, 4, std::string("SCE\0", 4));
        const auto put64 = [&](size_t at, uint64_t v) {
            for (int i = 0; i < 8; ++i) self[at + i] = char((v >> (8 * i)) & 0xff);
        };
        put64(0x40, 0x100);
        put64(0x58, 0x140);
        self[0x100 + 0x2C] = 1;
        const std::string body = "....ux0:data/secreto/x....";
        put64(0x140, 0x200);
        put64(0x148, body.size());
        put64(0x150, 1); // sem compressão
        put64(0x158, 1); // criptografado
        self.replace(0x200, body.size(), body);
        fs::writeFile(root + "/retail_eboot.bin", self);
        check(organize::dataFoldersIn(root + "/retail_eboot.bin").empty(),
              "eboot criptografado (jogo oficial) é pulado");
    }

    // Subpasta vazia dentro da pasta de dados de um app: é do app, fica.
    fs::makeDirectories(ux0 + "/data/gtasa/saves");
    {
        const auto again = organize::scan(ux0);
        bool inner = false;
        for (const auto &f : again.findings) {
            inner |= f.kind == organize::Kind::EmptyFolder &&
                     f.path.find("/data/gtasa/") != std::string::npos;
        }
        check(!inner, "subpasta vazia dentro de ux0:data/<app> não é oferecida para apagar");
    }

    // Biblioteca de jogos: um jogo oficial (nome e ícone em ur0:appmeta),
    // um homebrew e uma ROM de SNES nas pastas do RetroFlow, com capa.
    {
        const std::string ur0 = platform::systemRoot();
        fs::makeDirectories(ux0 + "/app/PCSE00001");
        fs::makeDirectories(ur0 + "/appmeta/PCSE00001");
        std::string sfoData;
        fs::readFile(ux0 + "/app/PORT00001/sce_sys/param.sfo", sfoData);
        fs::writeFile(ur0 + "/appmeta/PCSE00001/param.sfo", sfoData);
        fs::writeFile(ur0 + "/appmeta/PCSE00001/icon0.png", "png");
        const std::string snes = ux0 + "/data/RetroFlow/ROMS/Nintendo - Super Nintendo Entertainment System";
        fs::makeDirectories(snes);
        fs::writeFile(snes + "/Chrono Trigger.sfc", "rom");
        fs::writeFile(snes + "/readme.txt", "não é jogo");
        const std::string cover = ux0 + "/data/RetroFlow/COVERS/Nintendo - Super Nintendo Entertainment System";
        fs::makeDirectories(cover);
        fs::writeFile(cover + "/Chrono Trigger.png", "png");

        const auto systems = library::scan({ux0, ur0, "EXPV00001"});
        std::string order;
        for (const auto &sys : systems) order += sys.id + " ";
        check(order == "PSVITA HOMEBREW SNES ", "sistemas encontrados: " + order);
        if (systems.size() == 3) {
            check(systems[0].games.size() == 1 && systems[0].games[0].title == "Port de Teste" &&
                      systems[0].games[0].cover == ur0 + "/appmeta/PCSE00001/icon0.png",
                  "jogo oficial: nome e ícone vêm de ur0:appmeta");
            check(systems[2].games.size() == 1 && systems[2].games[0].title == "Chrono Trigger" &&
                      systems[2].games[0].cover == cover + "/Chrono Trigger.png",
                  "ROM de SNES com capa; o readme.txt é ignorado");
            check(library::launchUri(systems[2], systems[2].games[0]) ==
                      "psgm:play?titleid=RETROVITA&param=app0:/snes9x2005_libretro.self&param2=" +
                          snes + "/Chrono Trigger.sfc",
                  "URI do RetroArch igual à do RetroFlow");
            check(library::launchUri(systems[0], systems[0].games[0]) ==
                      "psgm:play?titleid=PCSE00001",
                  "URI de jogo do Vita");
            check(systems[2].games[0].coverUrl ==
                      std::string(library::CoversBase) +
                          "Retro/SNES/Covers/Chrono%20Trigger.png",
                  "capa de SNES: endereço do RetroFlow (hexflow-covers)");
            check(systems[0].games[0].coverUrl ==
                      std::string(library::CoversBase) + "PSVita/PCSE00001.png" &&
                      systems[0].games[0].coverFile ==
                          ux0 + "/data/RetroFlow/COVERS/Sony - PlayStation Vita/PCSE00001.png",
                  "capa de Vita: pelo Title ID, na pasta do RetroFlow");
            check(library::urlName("Pokemon - Emerald (USA, Europe)") ==
                      "Pokemon%20-%20Emerald%20%28USA%2C%20Europe%29",
                  "nome codificado para o endereço");
        }

        // AutoBoot: só o boot.cfg muda; o config.txt é só lido.
        check(!autoboot::status(ux0, ur0).pluginInstalled, "sem AutoBoot no config.txt: avisa");
        fs::makeDirectories(ur0 + "/tai");
        fs::writeFile(ur0 + "/tai/config.txt", "*KERNEL\nur0:tai/henkaku.skprx\n*main\nur0:tai/AutoBoot.suprx\n");
        fs::makeDirectories(ux0 + "/data/AutoBoot");
        fs::writeFile(ux0 + "/data/AutoBoot/boot.cfg", "RETROFLOW");
        std::string error;
        const std::string previous = ux0 + "/data/EXPVITA/autoboot_previous.txt";
        check(autoboot::status(ux0, ur0).pluginInstalled, "AutoBoot detectado no config.txt");
        check(autoboot::enable(ux0, "EXPV00001", previous, error) &&
                  autoboot::status(ux0, ur0).bootsTitleId == "EXPV00001",
              "ativar: boot.cfg passa a abrir o EXP VITA");
        check(autoboot::disable(ux0, previous, error) &&
                  autoboot::status(ux0, ur0).bootsTitleId == "RETROFLOW",
              "desativar: volta o app que estava antes (RetroFlow)");
        std::string config;
        fs::readFile(ur0 + "/tai/config.txt", config);
        check(config.find("AutoBoot.suprx") != std::string::npos, "config.txt intacto");
    }

    // Catálogo NeoVitaDB: lê o vita.json e só libera homebrew com dados no
    // GitHub do próprio projeto; port nunca.
    {
        const std::string json = R"([
  {"name": "QuickLaunch \u00c9", "type": "4", "titleid": "QLINSTLPP",
   "source": "https://github.com/DRok17/QuickLaunch-Installer", "data_size": "2118498",
   "data": "https://github.com/DRok17/QuickLaunch-Installer/releases/download/v1.4/data.zip"},
  {"name": "Bully Vita", "type": "2", "titleid": "BULLY0000",
   "source": "https://github.com/TheOfficialFloW/bully_vita",
   "data": "https://github.com/TheOfficialFloW/bully_vita/releases/download/v1.0/gamefiles.zip"},
  {"name": "Outro lugar", "type": "1", "titleid": "OUTRO0001",
   "source": "https://github.com/a/b", "data": "https://archive.org/download/x/data.zip"},
  {"name": "Repo alheio", "type": "5", "titleid": "ALHEIO001",
   "source": "https://github.com/a/b", "data": "https://github.com/c/d/releases/download/1/x.zip"},
  {"name": "Sem dados", "type": "4", "titleid": "SEMDADOS1", "source": "https://github.com/a/b", "data": ""}
])";
        std::vector<catalog::Entry> entries;
        check(catalog::parse(json, entries) && entries.size() == 5, "catálogo: 5 entradas lidas");
        if (entries.size() == 5) {
            check(entries[0].name == "QuickLaunch \xc3\x89" && entries[0].dataSize == 2118498,
                  "catálogo: \\u00c9 vira UTF-8 e o tamanho é lido");
            check(catalog::check(entries[0]) == catalog::Verdict::Ok, "utilitário com dados no próprio GitHub: baixa");
            check(catalog::check(entries[1]) == catalog::Verdict::Port, "port: nunca baixa");
            check(catalog::check(entries[2]) == catalog::Verdict::NotGitHub, "dados no archive.org: não baixa");
            check(catalog::check(entries[3]) == catalog::Verdict::NotGitHub, "dados no GitHub de outro repositório: não baixa");
            check(catalog::check(entries[4]) == catalog::Verdict::NoData, "sem pacote de dados");
            check(catalog::find(entries, "BULLY0000") == &entries[1] &&
                      catalog::find(entries, "NADA00000") == nullptr,
                  "busca por Title ID");
        }
        check(!catalog::parse("<html>fora do ar</html>", entries), "página de erro não passa por catálogo");
    }

    // Plugin do EXP VITA no config.txt do taiHEN: uma linha sob *main, nada
    // sob *KERNEL, o resto do arquivo intacto, cópia do original guardada.
    {
        const std::string line = "ur0:tai/expvita_ps.suprx";
        const std::string base = "# meu config\n*KERNEL\nur0:tai/henkaku.skprx\n*main\nur0:tai/henkaku.suprx\n*NPXS10015\nur0:tai/henkaku.suprx\n";
        const std::string added = shellplugin::edited(base, true, line);
        check(added == "# meu config\n*KERNEL\nur0:tai/henkaku.skprx\n*main\n" + line +
                           "\nur0:tai/henkaku.suprx\n*NPXS10015\nur0:tai/henkaku.suprx\n",
              "plugin: linha entra logo abaixo de *main, o resto fica igual");
        check(shellplugin::listedIn(added) && !shellplugin::listedIn(base), "plugin: detectado só sob *main");
        check(shellplugin::edited(added, true, line) == added, "plugin: não duplica a linha");
        check(shellplugin::edited(added, false, line) == base, "plugin: remover devolve o arquivo original");
        const std::string crlf = "*KERNEL\r\nur0:tai/a.skprx\r\n";
        check(shellplugin::edited(crlf, true, line) == crlf + "*main\r\n" + line + "\r\n",
              "plugin: sem *main, cria a seção no fim, mantendo o CRLF");
        check(!shellplugin::listedIn("*main\n# ur0:tai/expvita_ps.suprx\n"), "plugin: linha comentada não conta");
        check(!shellplugin::listedIn("*KERNEL\nur0:tai/expvita_ps.suprx\n"), "plugin: sob *KERNEL não conta");

        const std::string ur0 = platform::systemRoot();
        const shellplugin::Places places{ux0, ur0, root + "/bundled_expvita_ps.suprx"};
        fs::removeFile(ux0 + "/tai/config.txt");
        fs::writeFile(ur0 + "/tai/config.txt", base);
        fs::writeFile(places.bundled, std::string(4096, 'P'));
        std::string error;
        check(shellplugin::install(places, error), "plugin: instala (" + error + ")");
        std::string now, kept;
        fs::readFile(ur0 + "/tai/config.txt", now);
        fs::readFile(ur0 + "/tai/config.txt.before-expvita", kept);
        check(now == added && kept == base, "plugin: config do ur0 editado e original guardado");
        check(shellplugin::state(places).listed && shellplugin::state(places).current,
              "plugin: estado instalado e atualizado");
        check(!fs::fileExists(ur0 + "/tai/config.txt.expvita-new") &&
                  !fs::fileExists(ur0 + "/tai/config.txt.expvita-old"),
              "plugin: sem arquivos temporários sobrando");
        check(shellplugin::remove(places, error), "plugin: remove");
        fs::readFile(ur0 + "/tai/config.txt", now);
        check(now == base, "plugin: depois de remover, o config volta a ser o original");

        // O config do ux0 tem prioridade, como no taiHEN.
        fs::makeDirectories(ux0 + "/tai");
        fs::writeFile(ux0 + "/tai/config.txt", "*main\n");
        check(shellplugin::state(places).config == ux0 + "/tai/config.txt", "plugin: usa o ux0:tai/config.txt quando existe");
        fs::removeFile(ux0 + "/tai/config.txt");

        // UTF-16 nunca é editado.
        fs::writeFile(ur0 + "/tai/config.txt", std::string("\xff\xfe*\0m\0", 6));
        check(!shellplugin::install(places, error) && error == "odd", "plugin: config em UTF-16 não é tocado");
        fs::readFile(ur0 + "/tai/config.txt", now);
        check(now == std::string("\xff\xfe*\0m\0", 6), "plugin: e continua igual");

        // Troca interrompida (queda de energia): recover() devolve o config.
        fs::removeFile(ur0 + "/tai/config.txt");
        fs::writeFile(ur0 + "/tai/config.txt.expvita-old", base);
        shellplugin::recover(places);
        fs::readFile(ur0 + "/tai/config.txt", now);
        check(now == base, "plugin: troca interrompida é desfeita ao abrir");
        fs::removeFile(ur0 + "/tai/config.txt");
    }

    // PSP e PS1 (Adrenaline): título, ID e ícone de dentro de ISO, CSO e PBP.
    {
        psp::Info info;
        check(psp::read("tests/fixtures/psp_test.iso", info) && info.title == "Jogo de Teste PSP" &&
                  info.id == "ULUS10041" && info.category == "UG" && info.icon.compare(0, 4, "\x89PNG") == 0,
              "PSP: ISO lido (título, ID sem traço, categoria e ícone)");
        psp::Info cso;
        check(psp::read("tests/fixtures/psp_test.cso", cso) && cso.title == info.title &&
                  cso.id == info.id && cso.icon == info.icon,
              "PSP: CSO compactado dá o mesmo que o ISO");
        psp::Info pbp;
        check(psp::read("tests/fixtures/ps1_test.pbp", pbp) && pbp.title == "Jogo de Teste PS1" &&
                  pbp.category == "ME" && pbp.id == "SCUS94163" && !pbp.icon.empty(),
              "PS1: EBOOT.PBP lido (categoria ME)");

        // Na biblioteca: só com o Adrenaline instalado; PS1 em seção própria.
        const std::string ur0 = platform::systemRoot();
        std::string data;
        fs::makeDirectories(ux0 + "/pspemu/ISO/Pasta");
        fs::makeDirectories(ux0 + "/pspemu/PSP/GAME/SCUS94163");
        fs::readFile("tests/fixtures/psp_test.iso", data);
        fs::writeFile(ux0 + "/pspemu/ISO/jogo.iso", data);
        fs::readFile("tests/fixtures/psp_test.cso", data);
        fs::writeFile(ux0 + "/pspemu/ISO/Pasta/outro.cso", data);
        fs::writeFile(ux0 + "/pspemu/ISO/nao_e_jogo.txt", "x");
        fs::readFile("tests/fixtures/ps1_test.pbp", data);
        fs::writeFile(ux0 + "/pspemu/PSP/GAME/SCUS94163/EBOOT.PBP", data);
        auto list = library::scan({ux0, ur0, "EXPV00001", {}});
        bool anyPsp = false;
        for (const auto &sys : list) anyPsp |= sys.kind == library::Kind::Psp;
        check(!anyPsp, "PSP: sem o Adrenaline, a seção não aparece");
        fs::makeDirectories(ux0 + "/app/PSPEMUCFW");
        fs::writeFile(ux0 + "/app/PSPEMUCFW/eboot.bin", "x");
        list = library::scan({ux0, ur0, "EXPV00001", {}});
        const library::System *pspSys = nullptr, *ps1Sys = nullptr;
        for (const auto &sys : list) {
            if (sys.id == "PSP") pspSys = &sys;
            if (sys.id == "PS1_ADRENALINE") ps1Sys = &sys;
        }
        check(pspSys && pspSys->games.size() == 2 && pspSys->games[0].title == "Jogo de Teste PSP" &&
                  pspSys->games[0].coverUrl == std::string(library::CoversBase) + "PSP/ULUS10041.png" &&
                  !pspSys->games[0].cover.empty(),
              "PSP: ISO e CSO (também numa subpasta) aparecem, com capa online pelo ID e ícone do jogo");
        check(ps1Sys && ps1Sys->games.size() == 1 &&
                  ps1Sys->games[0].coverUrl == std::string(library::CoversBase) + "PS1/SCUS94163.png",
              "PS1: EBOOT.PBP vai para a seção PS1 (Adrenaline)");
        check(fs::directoryExists(ux0 + "/data/EXPVITA/psp") && !fs::listEntries(ux0 + "/data/EXPVITA/psp").empty(),
              "PSP: o que foi lido fica guardado para a próxima vez");

        // Lançador do RetroFlow: o boot.bin leva o caminho em minúsculas em 0x40.
        std::string error;
        check(!psp::writeLauncherBoot(ux0, ux0 + "/pspemu/ISO/jogo.iso", error) && error == "nolauncher",
              "PSP: sem o lançador do RetroFlow, avisa");
        fs::makeDirectories(ux0 + "/app/RETROLNCR");
        fs::writeFile(ux0 + "/app/RETROLNCR/eboot.bin", "x");
        fs::makeDirectories(ux0 + "/app/RETROFLOW/payloads");
        fs::writeFile(ux0 + "/app/RETROFLOW/payloads/boot.bin", std::string(0x200, '\x07'));
        check(psp::writeLauncherBoot(ux0, "ux0:/pspemu/ISO/Jogo.ISO", error), "PSP: boot.bin gravado");
        std::string boot;
        fs::readFile(ux0 + "/app/RETROLNCR/data/boot.bin", boot);
        check(boot.size() == 0x200 && boot.compare(0x40, 23, "ux0:pspemu/iso/jogo.iso") == 0 &&
                  boot[0x40 + 23] == '\0' && boot[0x04] == 1 && boot[0x08] == 0 && boot[0x1FF] == '\x07',
              "PSP: caminho em minúsculas sem a barra, driver Inferno, resto do modelo intacto");
    }

    // Arquivos divididos em partes e "Extrair jogos de PSP": só os ISO/CSO,
    // direto na pasta, sem as pastas de dentro do arquivo.
    {
        const std::string parts = root + "/partes";
        fs::makeDirectories(parts);
        for (const char *name : {"a.part1.rar", "a.part2.rar", "a.part3.rar", "b.part01.rar",
                                 "b.part02.rar", "c.rar", "c.r00", "c.r01", "d.rar"}) {
            fs::writeFile(parts + "/" + name, "x");
        }
        check(archives::volumes(parts + "/a.part1.rar").size() == 3, "partes: a.part1.rar + part2 + part3");
        check(archives::volumes(parts + "/b.part01.rar").size() == 2 &&
                  archives::volumes(parts + "/b.part01.rar")[1] == parts + "/b.part02.rar",
              "partes: b.part01.rar mantém os zeros");
        check(archives::volumes(parts + "/c.rar").size() == 3 &&
                  archives::volumes(parts + "/c.rar")[2] == parts + "/c.r01",
              "partes: c.rar + c.r00 + c.r01");
        check(archives::volumes(parts + "/d.rar").size() == 1, "partes: RAR inteiro é uma parte só");

        std::string data;
        for (const char *piece : {"psp_split.7z.001", "psp_split.7z.002"}) {
            fs::readFile(std::string("tests/fixtures/") + piece, data);
            fs::writeFile(parts + "/" + piece, data);
        }
        const std::string first = parts + "/psp_split.7z.001";
        check(archives::volumes(first).size() == 2, "partes: .7z.001 + .7z.002");
        archives::Listing listing;
        std::string error;
        check(archives::read(first, archives::Scan::Full, listing, error) && listing.fileCount == 2,
              "7z em duas partes é lido como um só (" + error + ")");
        const std::string iso = root + "/iso_out";
        fs::makeDirectories(iso);
        archives::Options options;
        options.place = [](const std::string &entry, bool directory) -> std::string {
            if (directory || !psp::isGameFile(entry)) return "";
            return entry.substr(entry.find_last_of('/') + 1);
        };
        class Quiet : public archives::Observer {
        public:
            bool cancelRequested() override { return false; }
            void onProgress(const archives::Progress &) override {}
        } quiet;
        const auto result = archives::extract(first, listing, iso + "/", options, quiet);
        std::string original, extracted;
        fs::readFile("tests/fixtures/psp_test.iso", original);
        fs::readFile(iso + "/psp_test.iso", extracted);
        check(result.ok && extracted == original && !fs::fileExists(iso + "/leia.txt") &&
                  !fs::directoryExists(iso + "/Pasta do Jogo"),
              "extrair jogos de PSP: só o ISO, direto na pasta, idêntico ao original");
    }

    // Loja: homebrew de PSP vai para PSP/GAME/<pasta do jogo>, sem o resto.
    {
        const std::vector<std::string> entries{"Pacote/PSP/GAME/MEUJOGO/EBOOT.PBP",
                                               "Pacote/PSP/GAME/MEUJOGO/dados/a.bin", "Pacote/leia.txt"};
        const auto folders = store::ebootFolders(entries);
        check(store::pspPlace(folders, entries[0], "X") == "MEUJOGO/EBOOT.PBP" &&
                  store::pspPlace(folders, entries[1], "X") == "MEUJOGO/dados/a.bin" &&
                  store::pspPlace(folders, entries[2], "X").empty(),
              "loja PSP: a pasta do jogo vai inteira, o resto fica de fora");
        const auto top = store::ebootFolders({"EBOOT.PBP", "data/b.bin"});
        check(store::pspPlace(top, "EBOOT.PBP", "Meu App") == "Meu App/EBOOT.PBP" &&
                  store::pspPlace(top, "data/b.bin", "Meu App") == "Meu App/data/b.bin",
              "loja PSP: EBOOT.PBP solto ganha uma pasta com o nome do app");
        check(store::safeName("Jogo: Ed./2 <Beta>") == "Jogo Ed2 Beta", "loja: nome de pasta seguro");
        std::vector<catalog::Entry> apps;
        check(catalog::parse(R"([{"name": "App", "author": "Autor", "version": "v1", "url": "https://github.com/a/b/releases/download/1/App.vpk", "icon": "abc.png", "size": "123", "downloads": "45", "type": "4", "titleid": "APPX00001"}])", apps) &&
                  apps.size() == 1 && apps[0].author == "Autor" && apps[0].size == 123 &&
                  apps[0].downloads == 45 && apps[0].icon == "abc.png",
              "loja: campos do VitaHomebrewDB lidos");
    }


    // Loja: o catálogo do PS Vita Alive e os três catálogos juntos.
    {
        const std::string authors = R"([{"id":"theflow","n":"TheFloW"},{"id":"rinne","n":"Rinnegatamante"}])";
        const std::string text = R"([
          {"id":"vitashell","tid":"VITASHELL","n":"VitaShell","d":"Shell.","aids":["theflow"],"cid":"utilities","sids":["file-manager","other"],
           "req":"Not specified","v":"v.2.02","vd":"2020-01-19","sz":1889776,"st":"Legacy","ic":"https://archive.org/download/a/icon0.png",
           "l":[{"t":"Official Website","u":"https://github.com/TheOfficialFloW/VitaShell/releases"},{"t":"Download","n":"VPK","u":"https://archive.org/download/a/vitashell.vpk","rec":true}],
           "su":"https://github.com/TheOfficialFloW/VitaShell"},
          {"id":"xash","tid":"XASH10000","n":"Xash3D","d":"Half-Life port, with \"quotes\" and [brackets].","aids":["rinne","nobody"],"cid":"ports","sids":["fps"],
           "req":"- kubridge and fd_fix in *KERNEL.\n- libshacccg.suprx extracted.\n- Copy the valve folder to ux0:data/xash3d/valve.","v":"1.0","sz":5,"st":"Verified",
           "l":[{"t":"Download","u":"https://archive.org/download/x/xash.vpk"}]},
          {"id":"pkgj","tid":"PKGJ00000","n":"PKGj","cid":"utilities","l":[{"t":"Download","u":"https://archive.org/download/p/pkgj.vpk","rec":true}]}
        ])";
        std::vector<catalog::Entry> aliveApps;
        const auto names = alive::parseAuthors(authors);
        check(names.size() == 2 && names.at("theflow") == "TheFloW", "PSVitaAlive: autores lidos");
        check(alive::parse(text, names, aliveApps) && aliveApps.size() == 3,
              "PSVitaAlive: catálogo lido item por item");
        if (aliveApps.size() == 3) {
            const catalog::Entry &shell = aliveApps[0], &xash = aliveApps[1];
            check(shell.author == "TheFloW" && shell.type == catalog::Type::Utility &&
                      shell.url == "https://archive.org/download/a/vitashell.vpk" &&
                      shell.requirements.empty() && shell.genres == "file-manager" && shell.size == 1889776,
                  "PSVitaAlive: link recomendado, autor, gênero e tamanho");
            check(xash.type == catalog::Type::Port && xash.author == "Rinnegatamante, nobody" &&
                      xash.requirements.find("kubridge") != std::string::npos,
                  "PSVitaAlive: port com requisitos");
        }
        std::vector<catalog::Entry> filtered;
        check(store::read(store::Source::PSVitaAlive, text, filtered) && filtered.size() == 2 &&
                  filtered[0].sources == "PSVitaAlive",
              "loja: PKGj (jogos comerciais) fica de fora");
        std::vector<catalog::Entry> vhdb;
        check(store::read(store::Source::VitaHomebrewDB,
                          R"([{"name":"VitaShell","titleid":"VITASHELL","version":"2.02","url":"https://github.com/TheOfficialFloW/VitaShell/releases/download/v2.02/VitaShell.vpk","icon":"vs.png","downloads":"900","type":"4"},
                              {"name":"Só aqui","titleid":"ONLYHERE1","version":"1","url":"https://github.com/a/b/releases/download/1/x.vpk","downloads":"5","type":"1"}])",
                          vhdb) && vhdb.size() == 2 &&
                  vhdb[0].icon == std::string(store::IconBase) + "vs.png",
              "loja: ícone do VitaHomebrewDB vira endereço completo");
        const auto merged = store::merge({vhdb, filtered});
        check(merged.size() == 3, "loja: o mesmo app nos dois catálogos aparece uma vez só");
        if (merged.size() == 3) {
            const catalog::Entry &vs = merged[0];
            check(vs.name == "VitaShell" && vs.url.find("github.com") != std::string::npos &&
                      vs.downloads == 900 && vs.sources == "VitaHomebrewDB · PSVitaAlive" &&
                      vs.genres == "file-manager" && vs.author == "theflow",
                  "loja: mesma versão prefere o GitHub ao espelho, e junta os campos (" + vs.url + "|" + vs.sources + "|" + vs.genres + "|" + vs.author + "|" + std::to_string(vs.downloads) + ")");
        }
        catalog::Entry older, newer;
        older.name = newer.name = "App";
        older.version = "1.9";
        older.url = "https://github.com/o/a/1.vpk";
        newer.version = "v1.10";
        newer.url = "https://archive.org/download/a/2.vpk";
        const auto pick = store::merge({{older}, {newer}});
        check(pick.size() == 1 && pick[0].url == newer.url && pick[0].version == "v1.10",
              "loja: versão mais nova vence, mesmo no espelho");
        check(store::compareVersions("v.2.02", "2.2") == 0 && store::compareVersions("1.10", "1.9") > 0 &&
                  store::compareVersions("", "0.1") < 0,
              "loja: comparação de versões");
        check(store::Icons::localName("https://x/a.png") != store::Icons::localName("https://x/b.png") &&
                  store::Icons::localName("https://x/a.png").size() == 24,
              "loja: ícone guardado com nome feito do endereço");
    }

    // Requisitos dos ports: plugins no config do taiHEN, libshacccg e pastas.
    {
        const std::string config = "# comentário\n*KERNEL\nur0:tai/kubridge.skprx\n# ur0:tai/fd_fix.skprx\n*main\nur0:tai/henkaku.suprx\n";
        const auto plugins = requirements::enabledPlugins(config);
        check(plugins.count("kubridge.skprx") == 1 && plugins.count("fd_fix.skprx") == 0 &&
                  plugins.count("henkaku.suprx") == 1,
              "requisitos: plugins ativos do config (comentados não contam)");
        const std::string req = "- kubridge and fd_fix in *KERNEL.\n- libshacccg.suprx extracted.\n"
                                "- Copy the valve folder to ux0:data/xash3d/valve.\n- Not a DMRx thing.";
        const auto items = requirements::check(req, plugins, "ur0:", [](const std::string &path) {
            return path == "ur0:/data/libshacccg.suprx" || path == "ux0:data/xash3d/valve";
        });
        std::string seen;
        for (const auto &item : items) seen += item.label + (item.present ? "+" : "-") + " ";
        check(seen == "kubridge+ fd_fix- libshacccg.suprx+ ux0:data/xash3d/valve+ ",
              "requisitos: plugins, libshacccg e pasta conferidos (" + seen + ")");
        const auto none = requirements::check(
            "Copy System and Maps to ux0:data/DXV/game-data/. No kubridge or libshacccg plugin is required.\n"
            "- fd_fix is not needed anymore.", plugins, "ur0:", [](const std::string &) { return false; });
        check(none.size() == 1 && none[0].label == "ux0:data/DXV/game-data",
              "requisitos: \"No kubridge ... is required\" não pede kubridge");
        const auto paths = requirements::pathsIn("Put files in `ux0:/data/Game/` or ux0:data/<name>, not ux0:app.");
        check(paths.size() == 1 && paths[0] == "ux0:/data/Game", "requisitos: caminhos citados no texto");
    }

    // Coleções e recentes.
    {
        const std::string folder = std::string(argv[1]) + "/colecoes";
        { struct Q : fileops::Observer { bool cancelRequested() override { return false; } } q; uint64_t d = 0; if (fileops::exists(folder)) fileops::remove(folder, q, d, 0); }
        {
            collections::Book book(folder);
            book.load();
            book.played("id:AAAA00001", 100);
            book.played("path:ux0:/x.iso", 200);
            book.played("id:AAAA00001", 300);
            check(book.toggle(collections::Favorites, "id:AAAA00001"), "coleções: entra nos Favoritos");
            check(book.create("Zerados") && !book.create("Zerados") && !book.create("a\tb"),
                  "coleções: cria, sem nome repetido");
            book.toggle("Zerados", "path:ux0:/x.iso");
            book.create("Vazia");
        }
        collections::Book again(folder);
        again.load();
        check(again.recent().size() == 2 && again.recent()[0] == "id:AAAA00001" &&
                  again.lastPlayed("id:AAAA00001") == 300,
              "coleções: recentes guardados, o último primeiro");
        check(again.contains(collections::Favorites, "id:AAAA00001") &&
                  again.contains("Zerados", "path:ux0:/x.iso") && again.names().size() == 2 &&
                  again.names()[1] == "Vazia",
              "coleções: favoritos e coleções relidos, inclusive a vazia");
        check(!again.toggle(collections::Favorites, "id:AAAA00001") &&
                  !again.contains(collections::Favorites, "id:AAAA00001"),
              "coleções: sai dos Favoritos");
        for (int i = 0; i < 40; ++i) again.played("id:G" + std::to_string(i), i);
        check(again.recent().size() == collections::MaxRecent, "coleções: recentes limitados");
    }

    // Saves: cópia e restauração.
    {
        const std::string root = std::string(argv[1]) + "/saves_test";
        { struct Q : fileops::Observer { bool cancelRequested() override { return false; } } q; uint64_t d = 0; if (fileops::exists(root)) fileops::remove(root, q, d, 0); }
        const std::string savedata = root + "/user/00/savedata", psp = root + "/pspemu/PSP/SAVEDATA";
        fs::makeDirectories(savedata + "/PCSE00001/sce_sys");
        fs::writeFile(savedata + "/PCSE00001/save.bin", "v1");
        fs::makeDirectories(psp + "/ULUS10041DATA00");
        fs::makeDirectories(psp + "/ULUS10041SYS");
        fs::makeDirectories(psp + "/ULES00000X");
        check(saves::folders(psp, "ULUS10041", true).size() == 2 &&
                  saves::folders(savedata, "PCSE00001", false).size() == 1 &&
                  saves::folders(savedata, "PCSE00002", false).empty(),
              "saves: pastas do jogo (Vita: o Title ID, PSP: as que começam pelo ID)");
        struct Quiet : fileops::Observer {
            bool cancelRequested() override { return false; }
        } quiet;
        const auto made = saves::backup(saves::folders(savedata, "PCSE00001", false), root + "/copias",
                                        "PCSE00001", saves::stamp(0), quiet);
        check(made.status == fileops::Status::Ok && saves::stamp(0) == "1970-01-01 00.00.00",
              "saves: cópia feita");
        fs::writeFile(savedata + "/PCSE00001/save.bin", "v2");
        const auto list = saves::copies(root + "/copias", "PCSE00001");
        check(list.size() == 1 && list[0].bytes == 2, "saves: cópia listada com o tamanho");
        std::string now;
        if (!list.empty()) {
            const auto back = saves::restore(list[0], savedata, quiet);
            fs::readFile(savedata + "/PCSE00001/save.bin", now);
            check(back.status == fileops::Status::Ok && now == "v1" &&
                      !fs::directoryExists(savedata + "/PCSE00001.expvita-old") &&
                      fs::directoryExists(savedata + "/PCSE00001/sce_sys"),
                  "saves: restaurado, sem sobras");
        }
    }

    // VitaGrafix e PSVshell.
    {
        const std::string patchlist = "# x\n[PCSF00243, eboot.bin, 0x1] # EU\n[PCSA00107, eboot.bin, 0x2]\n@IB\n0:0x1 nop\n@FPS\n0:0x2 x\n\n"
                                      "# Outro\n[PCSB00245, eboot.bin, 0x3]\n@FB\n1:0x1 a\n";
        const auto games = vitagrafix::parsePatchlist(patchlist);
        check(games.size() == 3 && games.at("PCSA00107").ib && games.at("PCSA00107").fps &&
                  !games.at("PCSA00107").fb && games.at("PCSB00245").fb && !games.at("PCSB00245").ib,
              "VitaGrafix: lista de jogos e o que cada um muda");
        const std::string config = "[MAIN]\nENABLED=1\nOSD=1\n\n[PCSA00107]\nOSD=0\nIB=720x408\n\n[PCSB00245, eboot.bin, 0x3]\nFB=960x544\n";
        const auto now = vitagrafix::read(config, "PCSA00107");
        check(now.resolution == "720x408" && now.fps.empty(), "VitaGrafix: ajustes do jogo lidos");
        vitagrafix::Settings want;
        want.resolution = "960x544";
        want.fps = "60";
        const std::string edited = vitagrafix::write(config, "PCSA00107", want, games.at("PCSA00107"));
        check(edited == "[MAIN]\nENABLED=1\nOSD=1\n\n[PCSA00107]\nOSD=0\nIB=960x544\nFPS=60\n\n[PCSB00245, eboot.bin, 0x3]\nFB=960x544\n",
              "VitaGrafix: seção do jogo trocada, o resto intacto");
        const std::string added = vitagrafix::write(config, "PCSF00243", want, games.at("PCSF00243"));
        check(added == config + "\n[PCSF00243]\nIB=960x544\nFPS=60\n", "VitaGrafix: jogo novo ganha seção no fim");
        const std::string cleared = vitagrafix::write("[PCSF00243]\nIB=960x544\n\n[MAIN]\nOSD=1\n", "PCSF00243",
                                                      vitagrafix::Settings(), games.at("PCSF00243"));
        check(cleared == "[MAIN]\nOSD=1\n", "VitaGrafix: voltar ao padrão tira a seção vazia (" + cleared + ")");

        psvshell::Profile profile;
        profile.mhz[psvshell::Cpu] = 444;
        const std::string bytes = psvshell::encode(profile);
        psvshell::Profile back;
        check(bytes.size() == 40 && bytes.compare(0, 8, "PSVS0100") == 0 &&
                  psvshell::decode(bytes, back) && back.mhz[psvshell::Cpu] == 444 && back.mhz[psvshell::Gpu] == 0 &&
                  static_cast<unsigned char>(bytes[8]) == 1 && static_cast<unsigned char>(bytes[24]) == 444 % 256,
              "PSVshell: perfil de 40 bytes, CPU manual e o resto padrão");
        check(!psvshell::decode(std::string("PSVS0200") + bytes.substr(8), back),
              "PSVshell: perfil de outra versão não é mexido");
    }

    // Compactar em ZIP: uma pasta e um arquivo, lidos de volta pelo extrator.
    {
        const std::string root = std::string(argv[1]) + "/zip_test";
        fs::makeDirectories(root + "/pasta/sub");
        fs::writeFile(root + "/pasta/a.txt", "conteúdo A");
        fs::writeFile(root + "/pasta/sub/b.bin", std::string(3u << 20, 'b'));
        fs::writeFile(root + "/solto.txt", "solto");
        struct Quiet : fileops::Observer {
            bool cancelRequested() override { return false; }
        } quiet;
        const auto made = archives::compress({root + "/pasta", root + "/solto.txt"}, root + "/saida.zip", quiet);
        archives::Listing listing;
        std::string error;
        const bool read = archives::read(root + "/saida.zip", archives::Scan::Full, listing, error);
        std::set<std::string> names;
        for (const auto &e : listing.entries) if (!e.directory) names.insert(e.path);
        check(made.status == fileops::Status::Ok && read && names.count("pasta/a.txt") &&
                  names.count("pasta/sub/b.bin") && names.count("solto.txt") &&
                  !fs::fileExists(root + "/saida.zip.part"),
              "ZIP: pasta e arquivo compactados e lidos de volta (" + error + ")");
        const std::string out = root + "/extraido";
        fs::makeDirectories(out);
        struct Q2 : archives::Observer {
            bool cancelRequested() override { return false; }
            void onProgress(const archives::Progress &) override {}
        } q2;
        archives::Options options;
        const auto back = archives::extract(root + "/saida.zip", listing, out + "/", options, q2);
        std::string a, b;
        fs::readFile(out + "/pasta/a.txt", a);
        fs::readFile(out + "/pasta/sub/b.bin", b);
        check(back.ok && a == "conteúdo A" && b.size() == (3u << 20), "ZIP: conteúdo igual depois de extrair");
    }

    // Aparelhos na página web: pergunta, liberação por chave, recusa.
    {
        const std::string file = std::string(argv[1]) + "/devices.txt";
        fs::removeFile(file);
        devices::Gate gate(file);
        gate.load();
        check(gate.access("10.0.0.5", "Android", "", false) == net::Access::Unknown &&
                  gate.access("10.0.0.5", "Android", "", true) == net::Access::Pending &&
                  gate.access("10.0.0.5", "Android", "", true) == net::Access::Pending && gate.pending(),
              "aparelhos: desconhecido pergunta uma vez e fica pendente");
        devices::Request request;
        check(gate.nextRequest(request) && request.address == "10.0.0.5" && request.name == "Android" &&
                  !gate.nextRequest(request),
              "aparelhos: uma pergunta para o Vita");
        gate.answer("10.0.0.5", true, "0123456789abcdef0123");
        check(gate.access("10.0.0.5", "", "", true) == net::Access::Allowed &&
                  gate.keyFor("10.0.0.5") == "0123456789abcdef0123" && !gate.pending(),
              "aparelhos: liberado recebe a chave");
        devices::Gate later(file);
        later.load();
        check(later.access("10.0.0.9", "", "0123456789abcdef0123", true) == net::Access::Allowed &&
                  later.allowedCount() == 1,
              "aparelhos: a chave vale depois de reabrir, mesmo com outro endereço");
        later.access("10.0.0.7", "iPhone", "", true);
        later.nextRequest(request);
        later.answer("10.0.0.7", false, "");
        check(later.access("10.0.0.7", "", "", true) == net::Access::Denied && later.refuse("10.0.0.7") &&
                  later.access("10.0.0.7", "", "chave-falsa-1234567", true) == net::Access::Denied,
              "aparelhos: recusado não usa arquivos nem manda links");
        later.setEnabled(false);
        check(later.access("10.0.0.7", "", "", true) == net::Access::Allowed && !later.refuse("10.0.0.7"),
              "aparelhos: desligado, todos usam como antes");
        later.setEnabled(true);
        later.forgetAll();
        check(later.allowedCount() == 0 && later.access("10.0.0.9", "", "0123456789abcdef0123", true) == net::Access::Pending,
              "aparelhos: esquecidos pedem de novo");
    }

    // FTP: caminhos no estilo do VitaShell.
    {
        using net::FtpServer;
        check(FtpServer::join("/", "ux0:") == "/ux0:" && FtpServer::join("/ux0:/data", "../app/X") == "/ux0:/app/X" &&
                  FtpServer::join("/ux0:", "ux0:/data") == "/ux0:/data" && FtpServer::join("/ux0:/a", "/") == "/" &&
                  FtpServer::join("/ux0:/a", "") == "/ux0:/a" && FtpServer::join("/", "../..") == "/",
              "FTP: caminhos juntados e limpos");
        const std::vector<net::FtpRoot> roots{{"ux0:", "/pc/ux0", false}, {"vs0:", "vs0:", true}};
        net::FtpRoot root;
        check(FtpServer::resolve(roots, "/ux0:/data/x.txt", &root) == "/pc/ux0/data/x.txt" && !root.readOnly &&
                  FtpServer::resolve(roots, "/vs0:/app", &root) == "vs0:/app" && root.readOnly &&
                  FtpServer::resolve(roots, "/ux0:", nullptr) == "/pc/ux0" &&
                  FtpServer::resolve(roots, "/zz0:/x", nullptr).empty() && FtpServer::resolve(roots, "/", nullptr).empty(),
              "FTP: caminho no cartão certo, sistema só leitura");
    }

    // Atualização: a resposta do GitHub, comparação de versões e APP_VER.
    {
        const std::string json = R"({"url":"x","tag_name":"v0.5.2","name":"EXP VITA 0.5.2",
          "assets":[{"name":"notas.txt","browser_download_url":"https://github.com/lordMagmoon/EXPVITA/releases/download/v0.5.2/notas.txt"},
                    {"name":"EXPVITA.vpk","browser_download_url":"https://github.com/lordMagmoon/EXPVITA/releases/download/v0.5.2/EXPVITA.vpk"}]})";
        update::Release release;
        check(update::parse(json, release) && release.version == "0.5.2" &&
                  release.vpkUrl == "https://github.com/lordMagmoon/EXPVITA/releases/download/v0.5.2/EXPVITA.vpk",
              "atualização: versão e link do EXPVITA.vpk lidos da resposta do GitHub");
        check(!update::parse(R"({"tag_name":"v0.5.2","assets":[]})", release), "atualização: sem VPK, não oferece");
        check(update::newer("0.5.0", "0.4.1") && update::newer("v0.4.10", "0.4.9") &&
                  !update::newer("0.4.1", "0.4.1") && !update::newer("0.3.9", "0.4.0"),
              "atualização: comparação de versões");
        check(update::appVer("0.4.1") == "00.41" && update::appVer("1.2.3") == "01.23",
              "atualização: APP_VER do atualizador igual ao do VPK");
    }

    // Um eboot.bin de port grande: lido em pedaços, sem caber na memória, e
    // com um nome cortado entre dois pedaços.
    const auto big = organize::dataFoldersIn(argv[4]);
    check(big.count("bigport") == 1 && big.count("endport") == 1 && big.size() == 2,
          "eboot de 50 MB: pastas achadas lendo em pedaços (" + std::to_string(big.size()) + ")");

    std::printf(failures == 0 ? "Todos os testes passaram.\n" : "%d falha(s).\n", failures);
    return failures == 0 ? 0 : 1;
}
