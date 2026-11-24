// Testes das partes novas que não precisam do console: SHA-1, param.sfo,
// head.bin, instalação de VPK (com o "instalador" do PC) e Auto Organizar.
//
//   tests/core_test.sh   (gera os VPKs de teste e roda este programa)

#include "fs_util.hpp"
#include "organize.hpp"
#include "platform.hpp"
#include "sha1.hpp"
#include "vpk.hpp"

#include <cstdio>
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
    fs::writeFile(ux0 + "/jogo.vpk", "x");
    fs::writeFile(ux0 + "/id.dat", "sistema");
    fs::makeDirectories(ux0 + "/data/vazia");
    fs::makeDirectories(ux0 + "/tai");
    organize::Report report = organize::scan(ux0);
    bool loose = false, emptyDir = false, missing = false, touchedSystem = false;
    for (const auto &f : report.findings) {
        loose |= f.kind == organize::Kind::LooseFile && f.path == ux0 + "/jogo.vpk" &&
                 f.destination == ux0 + "/vpk";
        emptyDir |= f.kind == organize::Kind::EmptyFolder && f.path == ux0 + "/data/vazia";
        missing |= f.kind == organize::Kind::MissingData && f.path == ux0 + "/data/gtasa" &&
                   f.appTitle == "Port de Teste";
        touchedSystem |= f.path == ux0 + "/id.dat" || f.path == ux0 + "/tai";
    }
    check(loose, "arquivo .vpk solto vai para ux0:/vpk");
    check(emptyDir, "pasta vazia em data é encontrada");
    check(missing, "port sem ux0:data/gtasa é avisado");
    check(!touchedSystem, "id.dat e tai (sistema) não são tocados");
    check(report.appsChecked == 1, "um app verificado");

    const organize::Applied applied = organize::apply(report);
    check(applied.moved == 1 && fs::fileExists(ux0 + "/vpk/jogo.vpk"), "arquivo movido");
    check(applied.removed >= 1 && !fs::directoryExists(ux0 + "/data/vazia"), "pasta vazia removida");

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

    // Um eboot.bin de port grande: lido em pedaços, sem caber na memória, e
    // com um nome cortado entre dois pedaços.
    const auto big = organize::dataFoldersIn(argv[4]);
    check(big.count("bigport") == 1 && big.count("endport") == 1 && big.size() == 2,
          "eboot de 50 MB: pastas achadas lendo em pedaços (" + std::to_string(big.size()) + ")");

    std::printf(failures == 0 ? "Todos os testes passaram.\n" : "%d falha(s).\n", failures);
    return failures == 0 ? 0 : 1;
}
