#include "app.hpp"

#include "archives.hpp"
#include "autoboot.hpp"
#include "catalog.hpp"
#include "alive.hpp"
#include "livearea.hpp"
#include "audio.hpp"
#include "collections.hpp"
#include "requirements.hpp"
#include "saves.hpp"
#include "tweaks.hpp"
#include "zip_writer.hpp"
#include "shellplugin.hpp"
#include "store.hpp"
#include "update.hpp"
#include "http.hpp"
#include "covers.hpp"
#include "file_ops.hpp"
#include "file_types.hpp"
#include "fs_util.hpp"
#include "library.hpp"
#include "sfo.hpp"
#include "psp.hpp"
#include "organize.hpp"
#include "platform.hpp"
#include "text.hpp"
#include "vpk.hpp"

#include <pthread.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <exception>
#include <fstream>
#include <new>
#include <unistd.h>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>

namespace ui {

namespace {
bool portuguese = true;
} // namespace

const char *L(const char *english, const char *portuguese_)
{
    return portuguese ? portuguese_ : english;
}

namespace {

using platform::Button;
namespace pal = palette;

constexpr Font Huge{40, Weight::Light};
constexpr Font Title{30, Weight::SemiBold};
constexpr Font Heading{21, Weight::SemiBold};
constexpr Font Body{18, Weight::Regular};
constexpr Font BodyStrong{18, Weight::SemiBold};
constexpr Font Small{15, Weight::Regular};
constexpr Font SmallStrong{15, Weight::SemiBold};
constexpr Font Tiny{13, Weight::Regular};

constexpr float ListTop = 104;
constexpr float ListBottom = 494;
constexpr float RowHeight = 46;

// ---------------------------------------------------------------- helpers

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
        std::snprintf(text, sizeof(text), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return text;
}

std::string dateText(int64_t seconds, bool utc = false)
{
    if (seconds <= 0) {
        return "";
    }
    const std::time_t t =
        static_cast<std::time_t>(seconds + (utc ? platform::utcOffsetSeconds() : 0));
    std::tm when {};
    gmtime_r(&t, &when);
    char text[64];
    std::snprintf(text, sizeof(text), "%02d/%02d/%04d %02d:%02d", when.tm_mday,
                  when.tm_mon + 1, when.tm_year + 1900, when.tm_hour, when.tm_min);
    return text;
}

std::string join(const std::string &base, const std::string &name)
{
    if (base.empty()) {
        return name;
    }
    return base.back() == '/' ? base + name : base + "/" + name;
}

std::string baseName(const std::string &path)
{
    const size_t slash = path.find_last_of('/');
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    return name;
}

std::string extOf(const std::string &name)
{
    const size_t dot = name.rfind('.');
    return dot == std::string::npos ? "" : text::lower(name.substr(dot + 1));
}

std::string stemOf(const std::string &name)
{
    const size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

bool isVpk(const std::string &name) { return extOf(name) == "vpk"; }

bool isPicture(const std::string &name)
{
    const std::string ext = extOf(name);
    return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "bmp";
}

std::string upper(std::string value)
{
    for (char &c : value) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return value;
}

bool isArchive(const std::string &name)
{
    static const char *const known[] = {"zip", "7z", "rar", "tar", "gz", "tgz", "xz",
                                        "bz2", "zst"};
    const std::string ext = extOf(name);
    for (const char *k : known) {
        if (ext == k) {
            return true;
        }
    }
    // The first piece of a split archive: name.7z.001, name.zip.001.
    if (ext == "001") {
        const std::string inner = extOf(name.substr(0, name.size() - 4));
        if (inner == "7z" || inner == "zip" || inner == "rar") return true;
    }
    return false;
}

std::string iconFor(const fs::Entry &entry)
{
    if (entry.folder) {
        return "folder";
    }
    const std::string ext = extOf(entry.name);
    if (ext == "vpk") return "package";
    if (isArchive(entry.name)) return "file-archive";
    if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "bmp" || ext == "gif")
        return "image";
    if (ext == "mp3" || ext == "ogg" || ext == "wav" || ext == "flac" || ext == "at9")
        return "file-music";
    if (ext == "txt" || ext == "ini" || ext == "cfg" || ext == "log" || ext == "json" ||
        ext == "xml" || ext == "md")
        return "file-text";
    if (ext == "bin" || ext == "suprx" || ext == "skprx" || ext == "self" || ext == "elf")
        return "file-code";
    return "file";
}

// The download engine's messages (English, from 3dsDL), in the language in
// use. The HTTP code, when there is one, is kept.
std::string translated(const std::string &message)
{
    if (!portuguese || message.empty()) {
        return message;
    }
    std::string code;
    const size_t http = message.find("(HTTP ");
    if (http != std::string::npos) {
        code = " " + message.substr(http, message.find(')', http) - http + 1);
    }
    const struct {
        const char *starts, *pt;
    } known[] = {
        {"The file was not found", "O arquivo não foi encontrado no servidor."},
        {"Could not find the server", "Servidor não encontrado. Confira o Wi-Fi e o link."},
        {"Could not connect", "Não foi possível conectar ao servidor. Confira o Wi-Fi."},
        {"The connection timed out", "A conexão expirou: o servidor parou de responder."},
        {"The server's certificate is not valid yet",
         "O certificado do site ainda não vale pela data do Vita. Confira data e hora."},
        {"The server's certificate has expired",
         "O certificado do site venceu pela data do Vita. Confira data e hora."},
        {"The server's certificate", "O certificado do site não pôde ser verificado."},
        {"The secure connection", "A conexão segura com o servidor falhou."},
        {"That link is not a valid URL", "Este link não é válido."},
        {"Only http:// and https://", "Só links http:// e https:// são aceitos."},
        {"The link redirected too many times", "O link redirecionou vezes demais."},
        {"The file is too large", "Arquivo grande demais para o cartão (4 GB ou mais)."},
        {"Stopped", "Interrompido."},
        {"The server refused", "O servidor recusou o pedido."},
        {"There is not enough", "Espaço livre insuficiente."},
        {"Not enough", "Espaço livre insuficiente."},
    };
    for (const auto &k : known) {
        if (message.compare(0, std::strlen(k.starts), k.starts) == 0) {
            return k.pt + (message.find("HTTP") != std::string::npos ? code : "");
        }
    }
    if (http != std::string::npos) {
        return "O download falhou" + code + ".";
    }
    return message;
}

float approach(float current, float target, double seconds, float speed = 16.0f)
{
    return current + (target - current) * (1.0f - std::exp(-speed * float(seconds)));
}

// Partitions the system needs untouched: listed, never written.
bool readOnlyPath(const std::string &path)
{
    static const char *const devices[] = {"vs0:", "os0:", "sa0:", "pd0:", "tm0:", "vd0:"};
    for (const char *device : devices) {
        if (path.compare(0, std::strlen(device), device) == 0) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------- input

struct Input {
    uint32_t held = 0;
    uint32_t pressed = 0;  // went down this frame
    uint32_t repeated = 0; // pressed, or held long enough to repeat
    double timers[12] = {};

    void update(uint32_t now, double seconds)
    {
        pressed = now & ~held;
        repeated = pressed;
        const uint32_t repeating = Button::Up | Button::Down | Button::Left |
                                   Button::Right | Button::L | Button::R;
        for (int bit = 0; bit < 12; ++bit) {
            const uint32_t mask = 1u << bit;
            if (!(repeating & mask) || !(now & mask)) {
                continue;
            }
            if (pressed & mask) {
                timers[bit] = 0.36;
            } else {
                timers[bit] -= seconds;
                if (timers[bit] <= 0) {
                    repeated |= mask;
                    timers[bit] = 0.07;
                }
            }
        }
        held = now;
    }
};

// ---------------------------------------------------------------- jobs

// Slow work (copy, extract, install, scan) runs here, off the screen's
// thread, while a progress card is shown.
class Job {
public:
    std::string title;
    std::atomic<bool> cancel{false};
    std::atomic<bool> finished{false};
    bool cancellable = true;
    bool ok = false;
    std::string message;
    std::function<void(Job &)> work;
    std::function<void(Job &)> after; // on the screen's thread, once done

    void progress(uint64_t done, uint64_t total, const std::string &label)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        done_ = done;
        total_ = total;
        label_ = label;
    }
    void read(uint64_t &done, uint64_t &total, std::string &label)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        done = done_;
        total = total_;
        label = label_;
    }
    void start()
    {
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, 1024 * 1024);
        started_ = pthread_create(&thread_, &attributes, run, this) == 0;
        pthread_attr_destroy(&attributes);
        if (!started_) {
            message = "Could not start the work.";
            finished = true;
        }
    }
    void join()
    {
        if (started_) {
            pthread_join(thread_, nullptr);
            started_ = false;
        }
    }
    ~Job() { join(); }

private:
    static void *run(void *self)
    {
        Job &job = *static_cast<Job *>(self);
        // Whatever goes wrong in here ends as a message on the screen, not
        // as the app closing.
        try {
            job.work(job);
        } catch (const std::bad_alloc &) {
            job.ok = false;
            job.message = L("Not enough memory for this.", "Memória insuficiente para isso.");
        } catch (const std::exception &e) {
            job.ok = false;
            job.message = e.what();
        } catch (...) {
            job.ok = false;
            job.message = L("Something went wrong.", "Algo deu errado.");
        }
        job.finished = true;
        return nullptr;
    }
    std::mutex mutex_;
    uint64_t done_ = 0, total_ = 0;
    std::string label_;
    pthread_t thread_{};
    bool started_ = false;
};

class FileProgress : public fileops::Observer {
public:
    explicit FileProgress(Job &job) : job_(job) {}
    bool cancelRequested() override { return job_.cancel.load(); }
    void onProgress(uint64_t done, uint64_t total, const std::string &current) override
    {
        job_.progress(done, total, baseName(current));
    }

private:
    Job &job_;
};

class ArchiveProgress : public archives::Observer {
public:
    ArchiveProgress(Job &job, uint64_t total) : job_(job), total_(total) {}
    bool cancelRequested() override { return job_.cancel.load(); }
    void onProgress(const archives::Progress &p) override
    {
        job_.progress(p.bytes, total_, baseName(p.current));
    }

private:
    Job &job_;
    uint64_t total_;
};

// ---------------------------------------------------------------- settings

struct Settings {
    std::string language = "auto"; // auto, pt, en
    bool showHidden = false;
    int sort = 0; // fs::SortOrder
    bool warnInstall = true;
    bool toldAdrenalinePick = false;
    bool askDevices = true; // a new device on the web page asks on the Vita first
    std::string wallpaper; // a copy kept in the data folder, "" for none

    std::string file() const { return platform::dataFolder() + "/settings.ini"; }

    void load()
    {
        std::string data;
        if (!fs::readFile(file(), data)) {
            return;
        }
        std::istringstream lines(data);
        std::string line;
        while (std::getline(lines, line)) {
            const size_t eq = line.find('=');
            if (eq == std::string::npos) {
                continue;
            }
            const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
            if (key == "language") language = value;
            if (key == "hidden") showHidden = value == "1";
            if (key == "sort") sort = std::max(0, std::min(3, std::atoi(value.c_str())));
            if (key == "warn_install") warnInstall = value != "0";
            if (key == "told_adrenaline") toldAdrenalinePick = value == "1";
            if (key == "wallpaper") wallpaper = value;
            if (key == "ask_devices") askDevices = value != "0";
        }
    }
    void save() const
    {
        fs::makeDirectories(platform::dataFolder());
        fs::writeFile(file(), "language=" + language + "\nhidden=" +
                                  (showHidden ? "1" : "0") + "\nsort=" +
                                  std::to_string(sort) + "\nwarn_install=" +
                                  (warnInstall ? "1" : "0") + "\nwallpaper=" + wallpaper + "\ntold_adrenaline=" + (toldAdrenalinePick ? "1" : "0") +
                                  "\nask_devices=" + (askDevices ? "1" : "0") +
                                  "\n");
    }
    void applyLanguage() const
    {
        portuguese = language == "pt" ||
                     (language == "auto" && platform::systemLanguage() == "pt");
    }
};

// ---------------------------------------------------------------- overlays

struct Dialog {
    bool open = false;
    std::string title, body, icon;
    Color iconColor = pal::Accent;
    std::vector<std::string> buttons;
    int focus = 0;
    std::function<void(int)> done; // the button chosen, -1 for back
};

struct MenuItem {
    std::string label, icon;
    bool enabled = true;
    std::function<void()> run;
};

struct Menu {
    bool open = false;
    std::string title;
    std::vector<MenuItem> items;
    int focus = 0;
    float slide = 0; // 0 hidden .. 1 shown
    float scroll = 0; // a long menu scrolls to keep the focus in view
};

struct Toast {
    std::string text;
    bool good = true;
    double until = 0;
};

enum class Screen { Home, Games, GameInfo, Viewer, Player, Store, Files, Downloads, Receive, Install, Organize, Settings, About };

struct Tile {
    Screen screen;
    const char *icon;
    const char *en, *pt;
    const char *aboutEn, *aboutPt;
};

const Tile Tiles[] = {
    {Screen::Games, "gamepad-2", "Games", "Jogos",
     "Your Vita, PSP and PS1 games and the RetroArch systems, with covers.",
     "Seus jogos de Vita, PSP e PS1 e os sistemas do RetroArch, com capas."},
    {Screen::Store, "shopping-bag", "Store", "Loja",
     "Vita and PSP homebrew and ports from three community catalogs, installed right here.",
     "Homebrews e ports de Vita e PSP de três catálogos da comunidade, instalados aqui mesmo."},
    {Screen::Files, "folder-open", "Files", "Arquivos",
     "Browse every partition: copy, move, rename, delete, extract archives and install VPKs.",
     "Navegue por todas as partições: copie, mova, renomeie, apague, extraia arquivos e instale VPKs."},
    {Screen::Downloads, "download", "Downloads", "Downloads",
     "Type a link on the Vita or send one from the page. Queue and history.",
     "Digite um link no Vita ou envie pela página. Fila e histórico."},
    {Screen::Receive, "wifi", "Receive", "Receber",
     "Open the address on a computer or phone and drag files onto the page.",
     "Abra o endereço no computador ou celular e arraste arquivos para a página."},
    {Screen::Install, "package", "Install VPK", "Instalar VPK",
     "Every VPK found on the memory card, ready to install.",
     "Todos os VPKs encontrados no cartão, prontos para instalar."},
    {Screen::Organize, "wand-sparkles", "Auto Organize", "Auto Organizar",
     "Loose files, empty folders, and ports missing their data.",
     "Arquivos soltos, pastas vazias e ports sem seus dados."},
    {Screen::Settings, "settings", "Settings", "Ajustes",
     "Language, wallpaper, opening when the Vita starts, and more.",
     "Idioma, papel de parede, abrir ao ligar o Vita e mais."},
    {Screen::About, "info", "About", "Sobre",
     "Version, credits and licenses.", "Versão, créditos e licenças."},
};
constexpr int TileCount = sizeof(Tiles) / sizeof(Tiles[0]);

const Tile &tileOf(Screen screen)
{
    if (screen == Screen::Viewer || screen == Screen::Player) screen = Screen::Files;
    for (const Tile &tile : Tiles) {
        if (tile.screen == screen) {
            return tile;
        }
    }
    return Tiles[0];
}

struct FoundVpk {
    std::string path;
    uint64_t size = 0;
};

struct OrgRow {
    std::string header; // a section title, when not empty
    int finding = -1;
};

} // namespace

// ================================================================ state

struct App::State {
    Gfx &g;
    app::Service &service;
    Input input;
    Settings settings;
    double now = 0;
    double dt = 1.0 / 60;
    bool quit = false;
    Screen lastScreen = Screen::Home;
    // SELECT shows how fast frames are drawn, to find what is slow.
    bool showPerf = false;
    double frameAverage = 1.0 / 60;
    bool vpksScanned = false;

    Screen screen = Screen::Home;
    int homeFocus = 0; // in the store-and-tools area
    float homeAnim[TileCount] = {};
    // Home: 0 the games area, 1 store and tools.
    int homeArea = 0;
    static constexpr int HomeGameSlots = 9; // the library and 8 games
    int homeGameFocus = 0;
    float homeGameAnim[HomeGameSlots] = {};

    // Recent games, Favorites and collections.
    collections::Book book{platform::dataFolder()};
    struct GameRef {
        int system = -1, game = -1;
    };
    std::map<std::string, GameRef> gameByKey; // library::keyOf -> where it is
    std::set<std::string> portIds;            // title IDs the catalogs call ports
    std::string gamesTabKey;
    std::vector<GameRef> gameView;
    bool gameViewDirty = true;
    std::vector<int> retroSystems; // the RetroArch systems, for the Retro tab
    int retroFilter = 0;           // 0 every system, n the n-th of retroSystems

    // Game details.
    GameRef detailRef;
    Screen detailFrom = Screen::Games;
    int detailTab = 0, detailFocus = 0, noFocus = -1;
    float detailScroll = 0;
    std::map<std::string, vitagrafix::Support> vgList;
    bool vgListRead = false;

    Dialog dialog;
    Menu menu;
    Toast toast;
    std::unique_ptr<Job> job;
    float jobShown = 0;

    // The system keyboard, while it is open.
    bool typing = false;
    std::function<void(const std::string &)> typed;

    // Files
    std::string cwd; // "" lists the partitions
    std::vector<fs::Entry> entries;
    std::vector<platform::Partition> parts;
    int fileFocus = 0;
    float fileScroll = 0;
    std::set<std::string> marks;
    std::map<std::string, int> rememberedFocus;
    std::vector<std::string> clipboard;
    bool clipboardCut = false;
    std::map<std::string, vpk::Info> vpkInfo;
    std::map<std::string, std::string> vpkError;
    double focusSince = 0;
    std::string focusedPath;
    std::map<std::string, int64_t> modifiedCache;

    // Downloads
    int downloadTab = 0; // 0 queue, 1 history
    int downloadFocus = 0;
    float downloadScroll = 0;

    // Install
    std::vector<FoundVpk> found;
    int installFocus = 0;
    float installScroll = 0;

    // Organize
    bool organized = false;
    organize::Report report;
    std::vector<OrgRow> orgRows;
    int orgFocus = 0;
    float orgScroll = 0;

    // Settings
    int settingsFocus = 0;
    shellplugin::State pluginState;

    // Store: the catalog is read on a thread of its own.
    std::vector<catalog::Entry> storeVita, storePsp;
    std::vector<catalog::Entry> storeVitaResult, storePspResult;
    std::mutex storeMutex;
    bool storeLoading = false, storeLoaded = false, storeReady = false, storeFromCache = false;
    bool storeOnline = false;  // read from the network this session (else from the cards)
    bool storeNetwork = false; // what the running load does
    bool storeWantNetwork = false; // the Store opened while the cards were still being read
    int storeSort = 0;         // 0 popular, 1 newest, 2 A-Z, 3 smallest
    std::string storeError, storeErrorResult;
    pthread_t storeThread{};
    bool storeThreadStarted = false;
    std::unique_ptr<store::Icons> storeIcons;
    int storeTab = 0, storeFocus = 0;
    float storeScroll = 0;
    std::string storeSearch;
    std::vector<int> storeView;
    bool storeViewDirty = true;

    // Updates: GitHub is asked on a thread of its own.
    enum class UpdateState { Idle, Checking, UpToDate, Available, Failed };
    UpdateState updateState = UpdateState::Idle;
    update::Release updateRelease, updateResult;
    std::string updateError, updateErrorResult;
    bool updateFound = false, updateDone = false, updateQuiet = true;
    std::mutex updateMutex;
    pthread_t updateThread{};
    bool updateThreadStarted = false;

    // Games: the library is read on a thread of its own.
    std::vector<library::System> systems;
    bool libraryScanned = false;
    bool libraryScanning = false;
    std::mutex libraryMutex;
    std::vector<library::System> libraryResult;
    bool libraryReady = false;
    pthread_t libraryThread{};
    bool libraryThreadStarted = false;
    std::atomic<bool> libraryStop{false};
    int systemFocus = 0;
    int gameFocus = 0;
    float gameScroll = 0;
    float systemScroll = 0;

    // Cached for the top bar and the home screen.
    std::string ip;
    std::string clock;
    double lastPoll = -10;

    State(Gfx &gfx, app::Service &svc) : g(gfx), service(svc)
    {
        settings.load();
        settings.applyLanguage();
        book.load();
        // Every letter the screens use, ready before the first frame: a
        // letter drawn for the first time mid-screen makes the Vita stutter.
        std::string letters;
        for (char c = 32; c < 127; ++c) letters += c;
        letters += "áàâãäéèêëíìîïóòôõöúùûüçñÁÀÂÃÉÊÍÓÔÕÚÇÑ·…–—•×→←©°ºª“”‘’";
        for (const Font font : {Huge, Title, Heading, Body, BodyStrong, Small, SmallStrong, Tiny}) {
            g.warmUp(font, letters);
        }
        // How the last update went (the updater writes it), and at most once
        // a day, a quiet look for a newer EXP VITA.
        afterUpdate();
        checkForUpdate(true);
        // A config swap a power cut interrupted is finished or undone.
        shellplugin::recover(pluginPlaces());
        // The memory cards the Files tile shows, read once now.
        parts = platform::partitions();
        if (!settings.wallpaper.empty()) {
            std::string error;
            if (!g.setWallpaper(settings.wallpaper, error)) {
                settings.wallpaper.clear();
            }
        }
        startInspector();
        if (service.gate()) service.gate()->setEnabled(settings.askDevices);
        // The catalogs saved last time, for the Ports tab (no network now).
        loadStore(false);
    }

    ~State()
    {
        stopInspector();
        libraryStop = true;
        if (libraryThreadStarted) {
            pthread_join(libraryThread, nullptr);
        }
        if (storeThreadStarted) {
            pthread_join(storeThread, nullptr);
        }
        if (updateThreadStarted) {
            pthread_join(updateThread, nullptr);
        }
    }

    // ------------------------------------------------------------ actions

    uint32_t confirmButton() const
    {
        return platform::circleConfirms() ? Button::Circle : Button::Cross;
    }
    uint32_t backButton() const
    {
        return platform::circleConfirms() ? Button::Cross : Button::Circle;
    }
    // ------------------------------------------------------------ touch
    //
    // Each frame, what is drawn says where it can be touched (hit). A quick
    // touch runs what was drawn there in the last frame; a slide moves the
    // focus, like the d-pad, so lists scroll under the finger.

    struct Hit {
        float x, y, w, h;
        std::function<void()> run;
    };
    std::vector<Hit> hits;
    uint32_t injected = 0;
    bool touchDown = false, touchDragged = false;
    int touchStartX = 0, touchStartY = 0, touchLastX = 0, touchLastY = 0;
    float dragX = 0, dragY = 0;

    void hit(float x, float y, float w, float h, std::function<void()> run)
    {
        hits.push_back({x, y, w, h, std::move(run)});
    }
    // A button press made by touch, seen by the screens as a real one.
    void inject(uint32_t button) { injected |= button; }

    void handleTouch()
    {
        int x = 0, y = 0;
        const bool down = platform::touchPoint(x, y);
        if (down && !touchDown) {
            touchDown = true;
            touchDragged = false;
            touchStartX = touchLastX = x;
            touchStartY = touchLastY = y;
            dragX = dragY = 0;
        } else if (down) {
            const int dx = x - touchLastX, dy = y - touchLastY;
            touchLastX = x;
            touchLastY = y;
            if (!touchDragged && std::abs(x - touchStartX) + std::abs(y - touchStartY) > 16) {
                touchDragged = true;
            }
            if (touchDragged) {
                // A finger going up shows what is further down.
                const float stepY = screen == Screen::Games ? 92.0f : RowHeight;
                const float stepX = 80.0f;
                dragY += dy;
                dragX += dx;
                while (dragY <= -stepY) { inject(Button::Down); dragY += stepY; }
                while (dragY >= stepY) { inject(Button::Up); dragY -= stepY; }
                while (dragX <= -stepX) { inject(Button::Right); dragX += stepX; }
                while (dragX >= stepX) { inject(Button::Left); dragX -= stepX; }
            }
        } else if (touchDown) {
            touchDown = false;
            if (!touchDragged) {
                // The last thing drawn on top wins, as on the screen.
                for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
                    if (touchStartX >= it->x && touchStartX < it->x + it->w &&
                        touchStartY >= it->y && touchStartY < it->y + it->h) {
                        if (it->run) {
                            it->run();
                        }
                        break;
                    }
                }
            }
        }
    }

    bool pressed(uint32_t bit) const { return (input.pressed & bit) != 0; }
    bool repeated(uint32_t bit) const { return (input.repeated & bit) != 0; }

    void say(const std::string &text, bool good = true)
    {
        toast.text = text;
        toast.good = good;
        toast.until = now + 3.2;
    }

    void ask(const std::string &title, const std::string &body,
             std::vector<std::string> buttons, std::function<void(int)> done,
             const std::string &icon = "", Color iconColor = pal::Accent)
    {
        dialog = Dialog();
        dialog.open = true;
        dialog.title = title;
        dialog.body = body;
        dialog.buttons = std::move(buttons);
        dialog.done = std::move(done);
        dialog.icon = icon;
        dialog.iconColor = iconColor;
    }

    void tell(const std::string &title, const std::string &body, bool good)
    {
        ask(title, body, {L("OK", "OK")}, nullptr, good ? "circle-check" : "circle-x",
            good ? pal::Good : pal::Bad);
    }

    void openMenu(const std::string &title, std::vector<MenuItem> items)
    {
        menu.open = true;
        menu.scroll = 0;
        menu.title = title;
        menu.items = std::move(items);
        menu.focus = 0;
        while (menu.focus < static_cast<int>(menu.items.size()) &&
               !menu.items[menu.focus].enabled) {
            ++menu.focus;
        }
        if (menu.focus >= static_cast<int>(menu.items.size())) {
            menu.focus = 0;
        }
    }

    void type(const std::string &title, const std::string &initial,
              platform::Keyboard kind, std::function<void(const std::string &)> done)
    {
        if (platform::startTextInput(title, initial, kind)) {
            typing = true;
            typed = std::move(done);
        } else {
            say(L("The keyboard did not open.", "O teclado não abriu."), false);
        }
    }

    void run(const std::string &title, std::function<void(Job &)> work,
             std::function<void(Job &)> after, bool cancellable = true)
    {
        if (job) {
            return;
        }
        job.reset(new Job());
        job->title = title;
        job->cancellable = cancellable;
        job->work = std::move(work);
        job->after = std::move(after);
        job->start();
    }

    void go(Screen next)
    {
        screen = next;
        if (next == Screen::Files) {
            reload();
        } else if (next == Screen::Install) {
            findVpks();
        } else if (next == Screen::Downloads) {
            downloadFocus = 0;
        } else if (next == Screen::Store) {
            if (!storeOnline) {
                if (storeLoading) storeWantNetwork = true; // right after the card's copies are read
                else loadStore(true);
            }
        } else if (next == Screen::Games) {
            if (!libraryScanned) {
                scanLibrary();
            }
            if (gamesTabKey.empty()) gamesTabKey = book.recent().empty() ? "vita" : "recent";
            gameViewDirty = true;
        } else if (next == Screen::Settings) {
            pluginState = shellplugin::state(pluginPlaces());
            // A newer EXP VITA carries a newer plugin: the file is refreshed
            // (the config already has its line, so it is not touched).
            if (pluginState.listed && pluginState.file && pluginState.bundled &&
                !pluginState.current) {
                std::string error;
                shellplugin::install(pluginPlaces(), error);
                pluginState = shellplugin::state(pluginPlaces());
            }
        }
    }

    // ------------------------------------------------------------ files

    std::string prettyPath(const std::string &path) const
    {
        if (path.empty()) {
            return L("All storage", "Todos os armazenamentos");
        }
        for (const platform::Partition &part : parts) {
            if (path.compare(0, part.path.size(), part.path) == 0) {
                std::string rest = path.substr(part.path.size());
                if (!rest.empty() && rest[0] == '/') {
                    rest.erase(0, 1);
                }
                return part.name + rest;
            }
        }
        return path;
    }

    std::string parentOf(const std::string &path) const
    {
        for (const platform::Partition &part : parts) {
            if (path == part.path) {
                return "";
            }
        }
        const size_t slash = path.find_last_of('/');
        if (slash == std::string::npos) {
            return "";
        }
        std::string parent = path.substr(0, slash);
        for (const platform::Partition &part : parts) {
            if (parent + "/" == part.path || parent == part.path ||
                parent + ":" == part.path) {
                return part.path;
            }
        }
        return parent.empty() || parent.back() == ':' ? parent : parent;
    }

    int fileCount() const
    {
        return cwd.empty() ? static_cast<int>(parts.size())
                           : static_cast<int>(entries.size());
    }

    std::string pathAt(int index) const
    {
        if (index < 0 || index >= fileCount()) {
            return "";
        }
        return cwd.empty() ? parts[index].path : join(cwd, entries[index].name);
    }

    void reload(const std::string &focusName = "", bool refreshParts = false)
    {
        modifiedCache.clear();
        // The partitions take a look at every device: only at the top, the
        // first time, or after something changed their space.
        if (cwd.empty() || parts.empty() || refreshParts) {
            parts = platform::partitions();
        }
        entries.clear();
        if (!cwd.empty()) {
            bool ok = false;
            entries = fs::listEntries(cwd, &ok, settings.showHidden,
                                     settings.sort == static_cast<int>(fs::SortOrder::Date));
            if (!ok) {
                say(L("This folder could not be opened.", "Esta pasta não pôde ser aberta."),
                    false);
            }
            fs::sortEntries(entries, static_cast<fs::SortOrder>(settings.sort));
        }
        if (!focusName.empty()) {
            for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
                if (entries[i].name == focusName) {
                    fileFocus = i;
                }
            }
        }
        fileFocus = std::max(0, std::min(fileFocus, fileCount() - 1));
        for (auto it = marks.begin(); it != marks.end();) {
            it = fileops::exists(*it) ? std::next(it) : marks.erase(it);
        }
    }

    void enter(const std::string &path)
    {
        rememberedFocus[cwd] = fileFocus;
        cwd = path;
        const auto found = rememberedFocus.find(cwd);
        fileFocus = found == rememberedFocus.end() ? 0 : found->second;
        fileScroll = fileFocus * RowHeight;
        marks.clear();
        reload();
    }

    void up()
    {
        if (cwd.empty()) {
            screen = Screen::Home;
            return;
        }
        const std::string from = baseName(cwd);
        const std::string parent = parentOf(cwd);
        rememberedFocus[cwd] = fileFocus;
        cwd = parent;
        marks.clear();
        fileFocus = 0;
        reload(from);
        if (cwd.empty()) {
            for (int i = 0; i < static_cast<int>(parts.size()); ++i) {
                if (from == parts[i].path || prettyPath(from) == parts[i].name) {
                    fileFocus = i;
                }
            }
        }
        fileScroll = fileFocus * RowHeight;
    }

    std::vector<std::string> selection() const
    {
        if (!marks.empty()) {
            return std::vector<std::string>(marks.begin(), marks.end());
        }
        const std::string path = pathAt(fileFocus);
        return path.empty() || cwd.empty() ? std::vector<std::string>()
                                           : std::vector<std::string>{path};
    }

    // ZIP of the chosen files and folders, in the folder shown.
    void compressZip(const std::vector<std::string> &chosen)
    {
        const std::string first = fileops::name(chosen[0]);
        const std::string suggested =
            (chosen.size() == 1 ? (fileops::isFolder(chosen[0]) ? first : stemOf(first)) : baseName(cwd)) + ".zip";
        const std::string folder = cwd;
        type(L("Name of the ZIP", "Nome do ZIP"), suggested, platform::Keyboard::Text,
             [this, chosen, folder](const std::string &text) {
                 std::string name = text;
                 while (!name.empty() && name.back() == ' ') name.pop_back();
                 std::string why;
                 if (name.empty() || !fileops::validName(name, why)) {
                     say(L("That name cannot be used.", "Esse nome não serve."), false);
                     return;
                 }
                 if (extOf(name) != "zip") name += ".zip";
                 const std::string target = freeName(folder, name);
                 run(L("Compressing", "Compactando"),
                     [chosen, target](Job &job) {
                         FileProgress observer(job);
                         const auto result = archives::compress(chosen, target, observer);
                         job.ok = result.status == fileops::Status::Ok;
                         job.message = result.status == fileops::Status::Cancelled ? L("Stopped.", "Interrompido.")
                                                                                     : result.message;
                     },
                     [this, target](Job &job) {
                         if (job.ok) {
                             reload(baseName(target));
                             say(std::string(L("Made ", "Criado ")) + baseName(target) + " (" +
                                 sizeText(static_cast<uint64_t>(std::max<int64_t>(0, fs::fileSize(target)))) + ")");
                         } else {
                             reload();
                             tell(L("No ZIP made", "ZIP não criado"), job.message, false);
                         }
                     });
             });
    }

    // Files and folders whose name has the text, in this folder and below.
    void searchHere()
    {
        const std::string folder = cwd;
        type(L("Search for", "Buscar por"), "", platform::Keyboard::Text, [this, folder](const std::string &text) {
            const std::string needle = text::lower(text);
            if (needle.empty()) return;
            auto found = std::make_shared<std::vector<std::pair<std::string, bool>>>();
            run(L("Searching", "Buscando"),
                [folder, needle, found](Job &job) {
                    std::vector<std::pair<std::string, int>> pending{{folder, 0}};
                    size_t seen = 0;
                    while (!pending.empty() && !job.cancel && found->size() < 300) {
                        const auto here = pending.back();
                        pending.pop_back();
                        job.progress(seen, 0, here.first);
                        bool ok = false;
                        for (const fs::Entry &e : fs::listEntries(here.first, &ok, true, false)) {
                            ++seen;
                            const std::string path = here.first + "/" + e.name;
                            if (text::lower(e.name).find(needle) != std::string::npos) {
                                found->push_back({path, e.folder});
                                if (found->size() >= 300) break;
                            }
                            if (e.folder && here.second < 16) pending.push_back({path, here.second + 1});
                        }
                    }
                    job.ok = true;
                },
                [this, folder, text, found](Job &job) {
                    if (found->empty()) {
                        say(std::string(L("Nothing named “", "Nada com “")) + text + L("” here.", "” no nome aqui."),
                            false);
                        return;
                    }
                    std::vector<MenuItem> items;
                    for (const auto &hitPath : *found) {
                        const std::string path = hitPath.first;
                        std::string label = path.substr(std::min(path.size(), folder.size() + 1));
                        items.push_back({label, hitPath.second ? "folder" : "file", true, [this, path] {
                                             cwd = parentOf(path);
                                             reload(baseName(path));
                                             fileScroll = fileFocus * RowHeight;
                                         }});
                    }
                    std::string title = std::to_string(found->size()) + L(" found", " encontrado(s)");
                    if (found->size() >= 300) title += L(" (first 300)", " (os 300 primeiros)");
                    if (job.cancel) title += L(" (stopped)", " (interrompido)");
                    openMenu(title, items);
                });
        });
    }

    void openFocused()
    {
        if (fileCount() == 0) {
            return;
        }
        if (cwd.empty()) {
            enter(parts[fileFocus].path);
            return;
        }
        const fs::Entry &entry = entries[fileFocus];
        const std::string path = join(cwd, entry.name);
        if (entry.folder) {
            enter(path);
        } else if (isVpk(entry.name)) {
            installVpk(path);
        } else if (isArchive(entry.name)) {
            extract(path);
        } else if (audio::isAudio(entry.name)) {
            playFolder(path);
        } else if (isPicture(entry.name)) {
            openViewer(path, ViewMode::Image);
        } else if (isTextFile(entry.name)) {
            openViewer(path, ViewMode::Text);
        } else {
            openViewer(path, ViewMode::Hex);
        }
    }

    std::string freeName(const std::string &folder, const std::string &name) const
    {
        std::string target = join(folder, name);
        if (!fileops::exists(target)) {
            return target;
        }
        const std::string stem = stemOf(name);
        const std::string ext = name.size() > stem.size() ? name.substr(stem.size()) : "";
        for (int n = 2; n < 1000; ++n) {
            target = join(folder, stem + " (" + std::to_string(n) + ")" + ext);
            if (!fileops::exists(target)) {
                break;
            }
        }
        return target;
    }

    void paste()
    {
        if (clipboard.empty() || cwd.empty()) {
            return;
        }
        if (readOnlyPath(cwd)) {
            say(L("This partition belongs to the system and is not changed.",
                  "Esta partição é do sistema e não é alterada."),
                false);
            return;
        }
        for (const std::string &source : clipboard) {
            if (fileops::isInside(cwd, source)) {
                say(L("A folder cannot go inside itself.",
                      "Uma pasta não pode ir para dentro dela mesma."),
                    false);
                return;
            }
        }
        const std::vector<std::string> sources = clipboard;
        const bool cut = clipboardCut;
        const std::string target = cwd;
        auto partitionName = [](const std::string &path) {
            return platform::partitionOf(path).name;
        };
        run(cut ? L("Moving", "Movendo") : L("Copying", "Copiando"),
            [sources, cut, target, partitionName, this](Job &job) {
                uint64_t total = 0;
                for (const std::string &source : sources) {
                    total += fileops::measure(source, &job.cancel).bytes;
                }
                uint64_t done = 0;
                FileProgress observer(job);
                for (const std::string &source : sources) {
                    if (job.cancel) {
                        break;
                    }
                    const std::string destination = freeName(target, baseName(source));
                    if (cut && partitionName(source) == partitionName(target)) {
                        std::string error;
                        if (!fileops::move(source, destination, error)) {
                            job.message = error;
                            return;
                        }
                        continue;
                    }
                    const auto copied = fileops::copy(source, destination, observer, done, total);
                    if (copied.status != fileops::Status::Ok) {
                        job.message = copied.status == fileops::Status::Cancelled
                                          ? L("Stopped.", "Interrompido.")
                                          : copied.message;
                        return;
                    }
                    if (cut) {
                        uint64_t removed = 0;
                        fileops::remove(source, observer, removed, 0);
                    }
                }
                job.ok = !job.cancel;
                if (job.cancel) {
                    job.message = L("Stopped.", "Interrompido.");
                }
            },
            [this, cut](Job &job) {
                if (job.ok) {
                    say(cut ? L("Moved.", "Movido.") : L("Copied.", "Copiado."));
                    if (cut) {
                        clipboard.clear();
                    }
                } else {
                    tell(L("Not finished", "Não concluído"), job.message, false);
                }
                reload("", true);
            });
    }

    void remove(std::vector<std::string> paths)
    {
        if (paths.empty()) {
            return;
        }
        if (readOnlyPath(paths.front())) {
            say(L("This partition belongs to the system and is not changed.",
                  "Esta partição é do sistema e não é alterada."),
                false);
            return;
        }
        const std::string what =
            paths.size() == 1 ? "\"" + baseName(paths.front()) + "\""
                              : std::to_string(paths.size()) + L(" items", " itens");
        ask(L("Delete?", "Apagar?"),
            std::string(L("Delete ", "Apagar ")) + what +
                L("? This cannot be undone.", "? Não dá para desfazer."),
            {L("Delete", "Apagar"), L("Cancel", "Cancelar")},
            [this, paths](int choice) {
                if (choice != 0) {
                    return;
                }
                run(L("Deleting", "Apagando"),
                    [paths](Job &job) {
                        uint64_t total = 0;
                        for (const std::string &p : paths) {
                            const auto t = fileops::measure(p, &job.cancel);
                            total += t.files + t.folders + 1;
                        }
                        uint64_t done = 0;
                        FileProgress observer(job);
                        for (const std::string &p : paths) {
                            const auto r = fileops::remove(p, observer, done, total);
                            if (r.status != fileops::Status::Ok) {
                                job.message = r.status == fileops::Status::Cancelled
                                                  ? L("Stopped.", "Interrompido.")
                                                  : r.message;
                                return;
                            }
                        }
                        job.ok = true;
                    },
                    [this](Job &job) {
                        marks.clear();
                        if (job.ok) {
                            say(L("Deleted.", "Apagado."));
                        } else {
                            tell(L("Not finished", "Não concluído"), job.message, false);
                        }
                        reload("", true);
                    });
            },
            "trash", pal::Bad);
    }

    void rename(const std::string &path)
    {
        if (readOnlyPath(path)) {
            return;
        }
        type(L("New name", "Novo nome"), baseName(path), platform::Keyboard::Text,
             [this, path](const std::string &name) {
                 std::string error;
                 if (name == baseName(path)) {
                     return;
                 }
                 if (!fileops::validName(name, error)) {
                     tell(L("Name not accepted", "Nome não aceito"), error, false);
                     return;
                 }
                 const std::string target = join(cwd, name);
                 if (fileops::move(path, target, error)) {
                     reload(name);
                     say(L("Renamed.", "Renomeado."));
                 } else {
                     tell(L("Not renamed", "Não renomeado"), error, false);
                 }
             });
    }

    void newFolder()
    {
        if (cwd.empty() || readOnlyPath(cwd)) {
            return;
        }
        type(L("Folder name", "Nome da pasta"), L("New folder", "Nova pasta"),
             platform::Keyboard::Text, [this](const std::string &name) {
                 std::string error;
                 if (!fileops::validName(name, error)) {
                     tell(L("Name not accepted", "Nome não aceito"), error, false);
                     return;
                 }
                 if (fs::makeDirectories(join(cwd, name))) {
                     reload(name);
                 } else {
                     tell(L("Not created", "Não criada"),
                          L("The folder could not be made.", "A pasta não pôde ser criada."),
                          false);
                 }
             });
    }

    void extract(const std::string &path)
    {
        const std::string folder = freeName(parentOf(path), stemOf(baseName(path)));
        ask(L("Extract?", "Extrair?"),
            std::string(L("Extract \"", "Extrair \"")) + baseName(path) +
                L("\" into the folder \"", "\" na pasta \"") + baseName(folder) + "\"?",
            {L("Extract", "Extrair"), L("Cancel", "Cancelar")},
            [this, path, folder](int choice) {
                if (choice != 0) {
                    return;
                }
                run(L("Extracting", "Extraindo"),
                    [path, folder](Job &job) {
                        archives::Listing listing;
                        std::string error;
                        if (!archives::read(path, archives::Scan::Full, listing, error)) {
                            job.message = error.empty() ? L("Stopped.", "Interrompido.") : error;
                            return;
                        }
                        const int64_t free = platform::freeSpace(folder);
                        if (free >= 0 && listing.totalSize > static_cast<uint64_t>(free)) {
                            job.message = L("Not enough free space.", "Espaço livre insuficiente.");
                            return;
                        }
                        fs::makeDirectories(folder);
                        ArchiveProgress observer(job, listing.totalSize);
                        archives::Options options;
                        const auto result =
                            archives::extract(path, listing, folder + "/", options, observer);
                        job.ok = result.ok;
                        job.message = result.cancelled ? L("Stopped.", "Interrompido.")
                                                       : result.message;
                    },
                    [this, folder](Job &job) {
                        if (job.ok) {
                            say(L("Extracted.", "Extraído."));
                            reload(baseName(folder));
                        } else {
                            tell(L("Not extracted", "Não extraído"), job.message, false);
                            reload();
                        }
                    });
            },
            "file-archive");
    }

    // Only the PSP disc images inside an archive (.iso .cso .zso .dax),
    // straight into ux0:pspemu/ISO, without the archive's folders, then
    // the archive (every part of it) can go.
    void extractPspGames(const std::string &path)
    {
        const std::string isoFolder = platform::mainRoot() + "/pspemu/ISO";
        struct Outcome {
            std::vector<std::string> games;
        };
        auto outcome = std::make_shared<Outcome>();
        run(L("Extracting PSP games", "Extraindo jogos de PSP"),
            [path, isoFolder, outcome](Job &job) {
                archives::Listing listing;
                std::string error;
                if (!archives::read(path, archives::Scan::Full, listing, error)) {
                    job.message = error.empty() ? L("Stopped.", "Interrompido.") : error;
                    return;
                }
                uint64_t total = 0;
                for (const archives::Entry &e : listing.entries) {
                    // Disc images only: an EBOOT.PBP needs its own folder in PSP/GAME.
                    if (!e.directory && psp::isGameFile(e.path) && extOf(e.path) != "pbp") {
                        total += e.size;
                        outcome->games.push_back(baseName(e.path));
                    }
                }
                if (outcome->games.empty()) {
                    job.message = L("There is no PSP disc image (ISO, CSO, ZSO or DAX) in this archive.",
                                    "Não há imagem de jogo de PSP (ISO, CSO, ZSO ou DAX) neste arquivo.");
                    return;
                }
                const int64_t free = platform::freeSpace(isoFolder);
                if (free >= 0 && total > static_cast<uint64_t>(free)) {
                    job.message = L("Not enough free space.", "Espaço livre insuficiente.");
                    return;
                }
                fs::makeDirectories(isoFolder);
                ArchiveProgress observer(job, total);
                archives::Options options;
                options.place = [](const std::string &entry, bool directory) -> std::string {
                    if (directory || extOf(entry) == "pbp" || !psp::isGameFile(entry)) return "";
                    return baseName(entry);
                };
                const auto result = archives::extract(path, listing, isoFolder + "/", options, observer);
                job.ok = result.ok;
                job.message = result.cancelled ? L("Stopped.", "Interrompido.") : result.message;
            },
            [this, path, outcome](Job &job) {
                if (!job.ok) {
                    tell(L("Not extracted", "Não extraído"), job.message, false);
                    reload();
                    return;
                }
                libraryScanned = false; // the Games screen looks again
                std::string names;
                for (size_t i = 0; i < outcome->games.size() && i < 4; ++i) {
                    names += "\n\u2022 " + outcome->games[i];
                }
                const auto parts = archives::volumes(path);
                ask(L("PSP games extracted", "Jogos de PSP extraídos"),
                    std::string(L("In ux0:pspemu/ISO, ready in Games:", "Em ux0:pspemu/ISO, prontos em Jogos:")) +
                        names + "\n\n" +
                        (parts.size() > 1
                             ? std::string(L("Delete the archive (all ", "Apagar o arquivo compactado (todas as ")) +
                                   std::to_string(parts.size()) + L(" parts) now?", " partes) agora?")
                             : std::string(L("Delete the archive now?", "Apagar o arquivo compactado agora?"))),
                    {L("Keep it", "Manter"), L("Delete", "Apagar")},
                    [this, parts](int choice) {
                        if (choice == 1) {
                            for (const std::string &part : parts) fs::removeFile(part);
                        }
                        reload();
                    },
                    "gamepad-2");
            });
    }

    void properties(const std::string &path)
    {
        run(L("Measuring", "Calculando"),
            [path](Job &job) {
                const auto totals = fileops::measure(path, &job.cancel);
                char text[256];
                std::snprintf(text, sizeof(text), "%s\n%llu %s, %llu %s",
                              sizeText(totals.bytes).c_str(),
                              static_cast<unsigned long long>(totals.files),
                              L("files", "arquivos"),
                              static_cast<unsigned long long>(totals.folders),
                              L("folders", "pastas"));
                job.message = text;
                job.ok = true;
            },
            [this, path](Job &job) {
                ask(baseName(path), job.message + "\n" + prettyPath(path), {L("OK", "OK")},
                    nullptr, "info");
            });
    }

    void fileOptions()
    {
        const bool atRoot = cwd.empty();
        const bool system = !atRoot && readOnlyPath(cwd);
        const std::string path = pathAt(fileFocus);
        const bool hasItem = !atRoot && !path.empty();
        const bool folder = hasItem && entries[fileFocus].folder;
        const auto chosen = selection();
        std::vector<MenuItem> items;
        if (hasItem && !folder && isVpk(path)) {
            items.push_back({L("Install", "Instalar"), "package", !system,
                             [this, path] { installVpk(path); }});
        }
        if (hasItem && !folder && isPicture(path)) {
            items.push_back({L("Use as wallpaper", "Usar como papel de parede"), "image", true,
                             [this, path] { useWallpaper(path); }});
        }
        if (hasItem && !folder && isArchive(path)) {
            items.push_back({L("Extract here", "Extrair aqui"), "file-archive", !system,
                             [this, path] { extract(path); }});
            items.push_back({L("Extract PSP games (ISO/CSO)", "Extrair jogos de PSP (ISO/CSO)"),
                             "gamepad-2", true, [this, path] { extractPspGames(path); }});
        }
        items.push_back({L("Compress to ZIP", "Compactar em ZIP"), "file-archive", !chosen.empty() && !system,
                         [this, chosen] { compressZip(chosen); }});
        items.push_back({L("Search here", "Buscar aqui"), "search", !atRoot, [this] { searchHere(); }});
        if (hasItem && !folder) {
            items.push_back({L("View as text", "Ver como texto"), "file-text", true,
                             [this, path] { openViewer(path, ViewMode::Text); }});
            items.push_back({L("View in hexadecimal", "Ver em hexadecimal"), "file-code", true,
                             [this, path] { openViewer(path, ViewMode::Hex); }});
        }
        items.push_back({L("Copy", "Copiar"), "copy", !chosen.empty(), [this, chosen] {
                             clipboard = chosen;
                             clipboardCut = false;
                             marks.clear();
                             say(std::to_string(chosen.size()) +
                                 L(" copied — open a folder and Paste.",
                                   " copiado(s) — abra uma pasta e Cole."));
                         }});
        items.push_back({L("Cut", "Recortar"), "scissors", !chosen.empty() && !system,
                         [this, chosen] {
                             clipboard = chosen;
                             clipboardCut = true;
                             marks.clear();
                             say(std::to_string(chosen.size()) +
                                 L(" cut — open a folder and Paste.",
                                   " recortado(s) — abra uma pasta e Cole."));
                         }});
        items.push_back({std::string(L("Paste", "Colar")) +
                             (clipboard.empty() ? "" : " (" + std::to_string(clipboard.size()) + ")"),
                         "clipboard-paste", !clipboard.empty() && !atRoot && !system,
                         [this] { paste(); }});
        items.push_back({L("Rename", "Renomear"), "pencil", hasItem && !system,
                         [this, path] { rename(path); }});
        items.push_back({L("Delete", "Apagar"), "trash", !chosen.empty() && !system,
                         [this, chosen] { remove(chosen); }});
        items.push_back({L("New folder", "Nova pasta"), "folder-plus", !atRoot && !system,
                         [this] { newFolder(); }});
        items.push_back({marks.empty() ? L("Mark all", "Marcar tudo")
                                       : L("Unmark all", "Desmarcar tudo"),
                         "square-check", !atRoot, [this] {
                             if (marks.empty()) {
                                 for (const fs::Entry &e : entries) {
                                     marks.insert(join(cwd, e.name));
                                 }
                             } else {
                                 marks.clear();
                             }
                         }});
        items.push_back({L("Properties", "Propriedades"), "info", hasItem,
                         [this, path] { properties(path); }});
        items.push_back({settings.showHidden ? L("Hide hidden files", "Esconder ocultos")
                                             : L("Show hidden files", "Mostrar ocultos"),
                         "layers", true, [this] {
                             settings.showHidden = !settings.showHidden;
                             settings.save();
                             reload();
                         }});
        static const char *const sortEn[] = {"name", "size", "date", "type"};
        static const char *const sortPt[] = {"nome", "tamanho", "data", "tipo"};
        items.push_back({std::string(L("Sort by: ", "Ordenar por: ")) +
                             L(sortEn[settings.sort], sortPt[settings.sort]),
                         "list-checks", true, [this] {
                             settings.sort = (settings.sort + 1) % 4;
                             settings.save();
                             const std::string keep =
                                 fileFocus < static_cast<int>(entries.size()) ? entries[fileFocus].name : "";
                             reload(keep);
                         }});
        openMenu(L("Options", "Opções"), items);
    }

    // ------------------------------------------------------------ install

    void inspectLater(const std::string &path)
    {
        if (path != focusedPath) {
            focusedPath = path;
            focusSince = now;
        }
    }

    // VPKs are read on a thread of their own, so moving the focus over them
    // never waits for the memory card.
    struct Inspected {
        vpk::Info info;
        std::string error;
        bool ok = false;
        bool installed = false;
    };
    std::mutex inspectMutex;
    std::deque<std::string> inspectQueue;
    std::vector<std::pair<std::string, Inspected>> inspectDone;
    std::set<std::string> inspectPending;
    std::map<std::string, bool> installedCache;
    pthread_t inspectThread{};
    bool inspectRunning = false;
    std::atomic<bool> inspectStop{false};

    static void *inspectLoop(void *self)
    {
        State &state = *static_cast<State *>(self);
        while (!state.inspectStop) {
            bool scan = false;
            {
                std::lock_guard<std::mutex> lock(state.inspectMutex);
                scan = state.vpkScanRequested;
                state.vpkScanRequested = false;
            }
            if (scan) {
                std::vector<FoundVpk> list = searchVpks();
                std::lock_guard<std::mutex> lock(state.inspectMutex);
                state.vpkScanResult.swap(list);
                state.vpkScanReady = true;
                continue;
            }
            std::string path;
            {
                std::lock_guard<std::mutex> lock(state.inspectMutex);
                if (!state.inspectQueue.empty()) {
                    path = state.inspectQueue.front();
                    state.inspectQueue.pop_front();
                }
            }
            if (path.empty()) {
                usleep(15 * 1000);
                continue;
            }
            Inspected result;
            result.ok = vpk::inspect(path, platform::dataFolder() + "/scratch", result.info,
                                     result.error);
            if (result.ok) {
                result.installed = platform::appInstalled(result.info.titleId);
            }
            std::lock_guard<std::mutex> lock(state.inspectMutex);
            state.inspectDone.emplace_back(path, result);
        }
        return nullptr;
    }

    void startInspector()
    {
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, 256 * 1024);
        inspectRunning = pthread_create(&inspectThread, &attributes, inspectLoop, this) == 0;
        pthread_attr_destroy(&attributes);
    }

    void stopInspector()
    {
        if (inspectRunning) {
            inspectStop = true;
            pthread_join(inspectThread, nullptr);
            inspectRunning = false;
        }
    }

    void takeInspected()
    {
        std::lock_guard<std::mutex> lock(inspectMutex);
        for (auto &done : inspectDone) {
            inspectPending.erase(done.first);
            if (done.second.ok) {
                vpkInfo[done.first] = done.second.info;
                installedCache[done.second.info.titleId] = done.second.installed;
            } else {
                vpkError[done.first] = done.second.error;
            }
        }
        inspectDone.clear();
    }

    void inspectIfDue()
    {
        if (focusedPath.empty() || !isVpk(focusedPath) || now - focusSince < 0.15 ||
            vpkInfo.count(focusedPath) || vpkError.count(focusedPath) ||
            inspectPending.count(focusedPath)) {
            return;
        }
        inspectPending.insert(focusedPath);
        std::lock_guard<std::mutex> lock(inspectMutex);
        inspectQueue.push_back(focusedPath);
    }

    bool installedNow(const std::string &titleId)
    {
        const auto found = installedCache.find(titleId);
        if (found != installedCache.end()) {
            return found->second;
        }
        return installedCache[titleId] = platform::appInstalled(titleId);
    }

    std::string pkgFolder() const { return join(platform::mainRoot(), "data/pkg"); }

    void installVpk(const std::string &path)
    {
        vpk::Info info;
        std::string error;
        const auto cached = vpkInfo.find(path);
        if (cached != vpkInfo.end()) {
            info = cached->second;
        } else if (!vpk::inspect(path, platform::dataFolder() + "/scratch", info, error)) {
            tell(L("Not a Vita app", "Não é um app de Vita"), translated(error), false);
            return;
        } else {
            vpkInfo[path] = info;
        }
        if (info.titleId == "EXPV00001") {
            // An app cannot replace itself while it runs (VitaShell has the
            // same limit): the install would not take, and nothing would say so.
            tell(L("Update EXP VITA from VitaShell", "Atualize o EXP VITA pelo VitaShell"),
                 std::string(L("This is EXP VITA ", "Este é o EXP VITA ")) + info.version +
                     L(" (this one is ", " (o aberto agora é o ") + std::string(EXPVITA_VERSION) +
                     L("). An app cannot replace itself while it is open, so install this VPK "
                       "from VitaShell: open the file there and choose Install. Your settings stay.",
                       "). Um app não consegue se substituir enquanto está aberto, então instale "
                       "este VPK pelo VitaShell: abra o arquivo lá e escolha Instalar. Seus "
                       "ajustes continuam."),
                 false);
            return;
        }
        std::string body = info.title + "\n" + info.titleId + "  ·  " +
                           L("version ", "versão ") + info.version + "  ·  " +
                           sizeText(info.unpackedSize);
        if (platform::appInstalled(info.titleId)) {
            body += L("\nAlready installed: it will be updated, keeping its data.",
                      "\nJá instalado: será atualizado, mantendo os dados.");
        }
        const bool warn = info.extendedPermissions && settings.warnInstall;
        if (warn) {
            body += L("\n\nThis app asks for extended system access. Install it only "
                      "if it comes from someone you trust.",
                      "\n\nEste app pede acesso estendido ao sistema. Instale só se "
                      "vier de alguém em quem você confia.");
        }
        ask(L("Install this app?", "Instalar este app?"), body,
            {L("Install", "Instalar"), L("Cancel", "Cancelar")},
            [this, path](int choice) {
                if (choice != 0) {
                    return;
                }
                const std::string work = pkgFolder();
                auto installed = std::make_shared<vpk::Info>();
                run(L("Installing", "Instalando"),
                    [path, work, installed](Job &job) {
                        vpk::Progress progress;
                        progress.cancel = &job.cancel;
                        progress.report = [&job](const std::string &step, uint64_t done,
                                                 uint64_t total) {
                            job.progress(done, total,
                                         step == "install"
                                             ? L("Handing over to the system…",
                                                 "Entregando ao sistema…")
                                             : L("Unpacking…", "Descompactando…"));
                        };
                        job.ok = vpk::install(path, work, *installed, progress, job.message);
                    },
                    [this, path, installed](Job &job) {
                        if (!job.ok) {
                            tell(L("Not installed", "Não instalado"), translated(job.message), false);
                            return;
                        }
                        installedCache[installed->titleId] = true;
                        ask(L("Installed", "Instalado"),
                            "\"" + installed->title + "\"" +
                                L(" is on the LiveArea. Delete the VPK file to free space?",
                                  " já está na LiveArea. Apagar o arquivo VPK para liberar espaço?"),
                            {L("Keep", "Manter"), L("Delete VPK", "Apagar VPK")},
                            [this, path](int choice) {
                                if (choice == 1) {
                                    fs::removeFile(path);
                                    say(L("VPK deleted.", "VPK apagado."));
                                    if (screen == Screen::Files) {
                                        reload();
                                    }
                                    findVpks();
                                }
                            },
                            "circle-check", pal::Good);
                    },
                    false);
            },
            warn ? "triangle-exclamation-point" : "package", warn ? pal::Warn : pal::Accent);
    }

    // The search for VPKs lists a few folders on every partition: done on the
    // inspector's thread, and the list swapped in when it is ready.
    bool vpkScanRequested = false;
    bool vpkScanning = false;
    std::vector<FoundVpk> vpkScanResult;
    bool vpkScanReady = false;

    static std::vector<FoundVpk> searchVpks()
    {
        std::vector<FoundVpk> list;
        std::vector<std::string> folders;
        for (const platform::Partition &part : platform::partitions()) {
            if (readOnlyPath(part.name)) {
                continue;
            }
            folders.push_back(part.path);
            folders.push_back(join(part.path, "vpk"));
            folders.push_back(join(part.path, "download"));
            folders.push_back(join(part.path, "downloads"));
        }
        std::set<std::string> seen;
        for (const std::string &folder : folders) {
            bool ok = false;
            for (const fs::Entry &e : fs::listEntries(folder, &ok, false, false)) {
                const std::string path = join(folder, e.name);
                if (!e.folder && isVpk(e.name) && seen.insert(path).second) {
                    list.push_back({path, e.size > 0 ? static_cast<uint64_t>(e.size) : 0});
                }
            }
        }
        return list;
    }

    void findVpks()
    {
        vpksScanned = true;
        if (vpkScanning) {
            return;
        }
        vpkScanning = true;
        std::lock_guard<std::mutex> lock(inspectMutex);
        vpkScanRequested = true;
    }

    void takeVpkScan()
    {
        std::lock_guard<std::mutex> lock(inspectMutex);
        if (!vpkScanReady) {
            return;
        }
        found.swap(vpkScanResult);
        vpkScanResult.clear();
        vpkScanReady = false;
        vpkScanning = false;
        installFocus = std::min(installFocus, std::max(0, static_cast<int>(found.size()) - 1));
    }

    // ------------------------------------------------------------ organize

    void buildOrgRows()
    {
        orgRows.clear();
        const struct {
            organize::Kind kind;
            const char *en, *pt;
        } sections[] = {
            {organize::Kind::LooseFile, "Loose files", "Arquivos soltos"},
            {organize::Kind::EmptyFolder, "Empty folders", "Pastas vazias"},
            {organize::Kind::MissingData, "Apps missing their data", "Apps sem os dados"},
            {organize::Kind::EmptyData, "Apps with an empty data folder",
             "Apps com a pasta de dados vazia"},
        };
        for (const auto &section : sections) {
            const size_t count = report.count(section.kind);
            if (count == 0) {
                continue;
            }
            orgRows.push_back({std::string(L(section.en, section.pt)) + " (" +
                                   std::to_string(count) + ")",
                               -1});
            for (int i = 0; i < static_cast<int>(report.findings.size()); ++i) {
                if (report.findings[i].kind == section.kind) {
                    orgRows.push_back({"", i});
                }
            }
        }
        orgFocus = 0;
        while (orgFocus < static_cast<int>(orgRows.size()) && orgRows[orgFocus].finding < 0) {
            ++orgFocus;
        }
    }

    void scanOrganize()
    {
        auto result = std::make_shared<organize::Report>();
        run(L("Analyzing", "Analisando"),
            [result](Job &job) {
                *result = organize::scan(
                    platform::mainRoot(),
                    [&job](const std::string &step, unsigned done, unsigned total) {
                        std::string label;
                        if (step == "apps") {
                            label = std::string(L("Checking apps… ", "Verificando apps… ")) +
                                    std::to_string(done) + L(" of ", " de ") +
                                    std::to_string(total);
                        } else if (step == "files") {
                            label = L("Loose files…", "Arquivos soltos…");
                        } else {
                            label = std::string(L("Looking for empty folders… ",
                                                  "Procurando pastas vazias… ")) +
                                    std::to_string(done) + L(" checked", " verificadas");
                        }
                        job.progress(done, total, label);
                    },
                    &job.cancel);
                job.ok = !job.cancel;
            },
            [this, result](Job &job) {
                if (!job.ok) {
                    if (!job.message.empty()) {
                        tell(L("Analysis stopped", "Análise interrompida"), job.message, false);
                    }
                    return;
                }
                report = *result;
                organized = true;
                buildOrgRows();
            });
    }

    void applyOrganize()
    {
        size_t chosen = 0;
        for (const auto &f : report.findings) {
            if (f.selected && (f.kind == organize::Kind::LooseFile ||
                               f.kind == organize::Kind::EmptyFolder)) {
                ++chosen;
            }
        }
        if (chosen == 0) {
            say(L("Nothing selected to change.", "Nada selecionado para mudar."), false);
            return;
        }
        ask(L("Organize now?", "Organizar agora?"),
            std::to_string(chosen) +
                L(" changes: loose files are moved and empty folders deleted.",
                  " mudanças: arquivos soltos são movidos e pastas vazias apagadas."),
            {L("Organize", "Organizar"), L("Cancel", "Cancelar")},
            [this](int choice) {
                if (choice != 0) {
                    return;
                }
                const organize::Report copy = report;
                auto applied = std::make_shared<organize::Applied>();
                run(L("Organizing", "Organizando"),
                    [copy, applied](Job &job) {
                        *applied = organize::apply(copy, organizeLog());
                        job.ok = applied->failed.empty();
                    },
                    [this, applied](Job &) {
                        say(std::to_string(applied->moved) + L(" moved, ", " movido(s), ") +
                                std::to_string(applied->removed) + L(" deleted", " apagada(s)") +
                                (applied->failed.empty()
                                     ? ""
                                     : ", " + std::to_string(applied->failed.size()) +
                                           L(" failed", " falharam")),
                            applied->failed.empty());
                        scanOrganize();
                    },
                    false);
            },
            "wand-sparkles");
    }

    // ------------------------------------------------------------ drawing

    void drawTopBar(const std::string &title)
    {
        if (screen == Screen::Home) {
            g.image("brand/logo-icon.png", 30, 14, 42, 29);
            g.text("EXP VITA", 80, 17, Heading, pal::Text);
        } else {
            g.icon(tileOf(screen).icon, 30, 16, 26, pal::Text);
            g.text(title, 66, 16, Heading, pal::Text);
        }
        float x = Gfx::Width - 30;
        x -= g.text(clock, x, 18, BodyStrong, pal::Text, Align::Right);
        x -= 22;
        const bool online = !ip.empty();
        x -= g.text(online ? ip : L("No Wi-Fi", "Sem Wi-Fi"), x, 19, Small,
                    online ? pal::Muted : pal::Bad, Align::Right);
        g.icon("wifi", x - 26, 17, 20, online ? pal::Muted : pal::Bad);
        if (player.active() && screen != Screen::Player) {
            // Music on: a note that opens the player.
            const float mx = x - 26 - 30 - 40;
            g.icon("file-music", mx, 17, 20, player.paused() ? pal::Muted : pal::Accent);
            hit(mx - 10, 6, 44, 44, [this] {
                playerFrom = screen;
                screen = Screen::Player;
            });
            x = mx + 26 + 30;
            x -= 44;
        }
        app::Activity active;
        if (service.current(active) && active.total > 0) {
            const int pct = static_cast<int>(active.done * 100 / active.total);
            const float bx = x - 26 - 30 - 70;
            g.icon("download", bx, 17, 20, pal::Accent);
            g.text(std::to_string(pct) + "%", bx + 26, 19, SmallStrong, pal::Accent);
        }
    }

    struct Hint {
        uint32_t button;
        std::string label;
    };

    void drawGlyph(uint32_t button, float x, float y)
    {
        g.round(x, y, 26, 26, 13, rgb(255, 255, 255, 34));
        const char *icon = button == Button::Cross      ? "x"
                           : button == Button::Circle   ? "circle"
                           : button == Button::Triangle ? "triangle"
                           : button == Button::Square   ? "square"
                                                        : nullptr;
        if (icon != nullptr) {
            g.icon(icon, x + 5, y + 5, 16, pal::Text);
        } else {
            const char *label = button == Button::L ? "L" : button == Button::R ? "R"
                                                         : button == Button::Start ? "ST" : "SE";
            g.text(label, x + 13, y + 4, SmallStrong, pal::Text, Align::Center);
        }
    }

    void drawHints(const std::vector<Hint> &hints)
    {
        float x = Gfx::Width - 30;
        for (auto it = hints.rbegin(); it != hints.rend(); ++it) {
            const int w = g.textWidth(it->label, Small);
            x -= w;
            g.text(it->label, x, 515, Small, pal::Muted);
            x -= 32;
            drawGlyph(it->button, x, 511);
            const uint32_t button = it->button;
            hit(x - 10, 496, w + 52, 48, [this, button] { inject(button); });
            x -= 22;
        }
    }

    void focusBox(float x, float y, float w, float h, float radius)
    {
        g.glow(x, y, w, h, radius, pal::Accent, 10);
        g.round(x, y, w, h, radius, rgb(255, 255, 255, 30));
        g.outline(x, y, w, h, radius, 2, rgb(255, 255, 255, 235));
    }

    // A scrolling list: draws rows [first, last) around focus.
    void drawList(int count, int &focus, float &scroll, float x, float y, float w, float h,
                  const std::function<void(int, float, float, float, bool)> &row)
    {
        const float target = std::max(0.0f, std::min(focus * RowHeight - h / 2 + RowHeight / 2,
                                                       count * RowHeight - h));
        scroll = approach(scroll, std::max(0.0f, target), dt);
        SDL_Rect clip{static_cast<int>(x - 14), static_cast<int>(y - 2),
                      static_cast<int>(w + 28), static_cast<int>(h + 4)};
        SDL_RenderSetClipRect(g.renderer(), &clip);
        const int first = std::max(0, static_cast<int>(scroll / RowHeight) - 1);
        const int last = std::min(count, first + static_cast<int>(h / RowHeight) + 3);
        for (int i = first; i < last; ++i) {
            const float ry = y + i * RowHeight - scroll;
            if (i == focus) {
                focusBox(x, ry + 2, w, RowHeight - 4, 12);
            }
            row(i, x, ry, w, i == focus);
            const float top = std::max(ry, y), bottom = std::min(ry + RowHeight, y + h);
            if (bottom > top) {
                hit(x, top, w, bottom - top, [this, &focus, i] {
                    focus = i;
                    inject(confirmButton());
                });
            }
        }
        SDL_RenderSetClipRect(g.renderer(), nullptr);
        if (count * RowHeight > h) {
            const float trackH = h - 8;
            const float thumbH = std::max(24.0f, trackH * h / (count * RowHeight));
            const float thumbY = y + 4 + (trackH - thumbH) * scroll /
                                             std::max(1.0f, count * RowHeight - h);
            g.round(x + w + 8, y + 4, 4, trackH, 2, rgb(255, 255, 255, 20));
            g.round(x + w + 8, thumbY, 4, thumbH, 2, rgb(255, 255, 255, 110));
        }
    }

    void card(float x, float y, float w, float h)
    {
        g.round(x, y, w, h, 18, pal::Card);
    }

    void drawPartitionUsage(const platform::Partition &part, float x, float y, float w)
    {
        g.icon("hard-drive", x, y, 22, pal::Muted);
        g.text(part.name, x + 32, y + 1, BodyStrong, pal::Text);
        g.text(part.label, x + 32 + g.textWidth(part.name, BodyStrong) + 10, y + 3, Small,
               pal::Muted);
        if (part.totalBytes > 0) {
            const float used = 1.0f - float(part.freeBytes) / float(part.totalBytes);
            g.bar(x, y + 32, w, 6, used, rgb(255, 255, 255, 30),
                  used > 0.9f ? pal::Warn : pal::Accent);
            g.text(sizeText(part.freeBytes) + L(" free of ", " livres de ") +
                       sizeText(part.totalBytes),
                   x, y + 44, Tiny, pal::Faint);
        }
    }

    // ------------------------------------------------------------ devices

    // A phone or computer opened the page and wants the files: the Vita asks.
    void askAboutDevice()
    {
        const auto gate = service.gate();
        if (!gate || dialog.open || job || typing) return;
        devices::Request request;
        if (!gate->nextRequest(request)) return;
        const std::string name = request.name.empty() ? L("A device", "Um aparelho") : request.name;
        ask(L("Allow this device?", "Liberar este aparelho?"),
            name + " (" + request.address + L(") opened the web page and wants to see and change the files on the Vita.",
                                               ") abriu a página web e quer ver e mudar os arquivos do Vita."),
            {L("Allow", "Liberar"), L("Don't allow", "Não liberar")},
            [this, gate, request](int choice) {
                gate->answer(request.address, choice == 0, platform::randomHex(16));
                say(choice == 0 ? L("Device allowed.", "Aparelho liberado.")
                                : L("Device not allowed.", "Aparelho não liberado."),
                    choice == 0);
            },
            "wifi");
    }

    // ------------------------------------------------------------ player

    static std::string clockOf(double seconds)
    {
        if (seconds < 0) return "--:--";
        const int total = static_cast<int>(seconds);
        char text[16];
        if (total >= 3600) {
            std::snprintf(text, sizeof text, "%d:%02d:%02d", total / 3600, total / 60 % 60, total % 60);
        } else {
            std::snprintf(text, sizeof text, "%d:%02d", total / 60, total % 60);
        }
        return text;
    }

    // The audio files of the folder, from this one on.
    void playFolder(const std::string &path)
    {
        std::vector<std::string> list;
        int index = 0;
        const std::string folder = parentOf(path);
        for (const fs::Entry &e : entries) {
            if (e.folder || !audio::isAudio(e.name)) continue;
            const std::string file = join(folder, e.name);
            if (file == path) index = static_cast<int>(list.size());
            list.push_back(file);
        }
        if (list.empty()) list.push_back(path);
        std::string error;
        if (!player.play(list, index, error)) {
            tell(baseName(path), std::string(L("It could not be played. ", "Não deu para tocar. ")) + error, false);
            return;
        }
        playerFrom = screen == Screen::Player ? playerFrom : screen;
        screen = Screen::Player;
    }

    void playerInput()
    {
        if (pressed(backButton())) {
            screen = playerFrom;
            return;
        }
        if (pressed(confirmButton())) player.toggle();
        if (pressed(Button::R)) player.next();
        if (pressed(Button::L)) player.previous();
        if (repeated(Button::Right)) player.seek(10);
        if (repeated(Button::Left)) player.seek(-10);
        if (pressed(Button::Triangle)) {
            player.stop();
            screen = playerFrom;
        }
    }

    void drawPlayer()
    {
        drawTopBar(L("Music", "Música"));
        const std::string path = player.current();
        if (!player.active()) {
            g.icon("file-music", 44, 120, 48, pal::Faint);
            g.paragraph(L("Nothing playing. In Files, choose an MP3, FLAC, WAV or OGG file.",
                          "Nada tocando. Em Arquivos, escolha um arquivo MP3, FLAC, WAV ou OGG."),
                        110, 124, Body, pal::Muted, 760, 3);
            drawHints({{backButton(), L("Back", "Voltar")}});
            return;
        }
        // A big disc on the left, the track on the right.
        const float art = 260, ax = 70, ay = 110;
        g.glow(ax, ay, art, art, 40, pal::Accent, 18);
        g.round(ax, ay, art, art, 40, rgb(255, 255, 255, 26));
        g.icon("file-music", ax + art / 2 - 60, ay + art / 2 - 60, 120, player.paused() ? pal::Muted : pal::Text);
        const float tx = 380, tw = 520;
        float ty = 130;
        ty += g.paragraph(stemOf(baseName(path)), tx, ty, Title, pal::Text, static_cast<int>(tw), 2, 1.1f) + 10;
        g.text(baseName(parentOf(path)), tx, ty, Body, pal::Muted, Align::Left, static_cast<int>(tw));
        ty += 30;
        g.text(std::to_string(player.index() + 1) + " / " + std::to_string(player.count()), tx, ty, Small, pal::Faint);
        const double at = player.position(), length = player.duration();
        const float barY = 330;
        g.bar(tx, barY, tw, 8, length > 0 ? static_cast<float>(at / length) : 0.0f, rgb(255, 255, 255, 30), pal::Accent);
        g.text(clockOf(at), tx, barY + 16, SmallStrong, pal::Text);
        g.text(clockOf(length), tx + tw, barY + 16, Small, pal::Muted, Align::Right);
        // Buttons, also for touch.
        float bx = tx;
        const struct {
            const char *icon;
            uint32_t button;
        } controls[] = {{"skip-back", Button::L}, {player.paused() ? "play" : "pause", 0}, {"skip-forward", Button::R}};
        for (const auto &c : controls) {
            const bool main = c.button == 0;
            const float size = main ? 64 : 52;
            const float by = 400 + (64 - size) / 2;
            g.round(bx, by, size, size, size / 2, main ? rgb(255, 255, 255) : rgb(255, 255, 255, 30));
            g.icon(c.icon, bx + size / 2 - 14, by + size / 2 - 14, 28, main ? rgb(10, 20, 40) : pal::Text);
            const uint32_t button = main ? confirmButton() : c.button;
            hit(bx, by, size, size, [this, button] { inject(button); });
            bx += size + 22;
        }
        drawHints({{confirmButton(), player.paused() ? L("Play", "Tocar") : L("Pause", "Pausar")},
                   {Button::R, L("Next", "Próxima")},
                   {Button::Triangle, L("Stop", "Parar")},
                   {backButton(), L("Back (keeps playing)", "Voltar (continua tocando)")}});
    }

    // ------------------------------------------------------------ viewers
    //
    // From Files: pictures (zoom, turn, the folder's other pictures on L/R),
    // text, and any file in hexadecimal (read a page at a time, so even a
    // 4 GB file opens at once).

    enum class ViewMode { Image, Text, Hex };

    struct Viewer {
        ViewMode mode = ViewMode::Image;
        std::string path;
        Screen from = Screen::Files;
        // Image
        std::vector<std::string> pictures; // the folder's pictures, for L/R
        int index = 0;
        int zoom = 0; // 0 fit, 1 x2, 2 x4
        int turn = 0; // quarter turns
        float panX = 0, panY = 0;
        // Text
        std::vector<std::string> lines;
        int top = 0;
        bool cut = false; // the file was longer than what was read
        // Hex
        uint64_t size = 0;
        uint64_t row = 0; // first row shown (16 bytes each)
        std::string window; // bytes from windowStart
        uint64_t windowStart = UINT64_MAX;
    };
    Viewer viewer;
    audio::Player player;
    Screen playerFrom = Screen::Files;

    static constexpr size_t TextLimit = 1u << 20; // 1 MB of text is shown
    static constexpr int HexRows = 20;
    static constexpr float TextLineHeight = 24;

    static bool isTextFile(const std::string &name)
    {
        return filetype::fromName(name) == filetype::Kind::Text;
    }

    void openViewer(const std::string path, ViewMode mode) // a copy: path may be viewer.path
    {
        const Screen from = screen == Screen::Viewer ? viewer.from : screen;
        viewer = Viewer();
        viewer.mode = mode;
        viewer.path = path;
        viewer.from = from;
        if (mode == ViewMode::Image) {
            const std::string folder = parentOf(path);
            for (const fs::Entry &e : entries) {
                if (!e.folder && isPicture(e.name)) viewer.pictures.push_back(join(folder, e.name));
            }
            for (size_t i = 0; i < viewer.pictures.size(); ++i) {
                if (viewer.pictures[i] == path) viewer.index = static_cast<int>(i);
            }
            if (viewer.pictures.empty()) viewer.pictures.push_back(path);
        } else if (mode == ViewMode::Text) {
            std::string data;
            FILE *file = std::fopen(path.c_str(), "rb");
            if (file != nullptr) {
                data.resize(TextLimit + 1);
                data.resize(std::fread(&data[0], 1, data.size(), file));
                std::fclose(file);
            }
            viewer.cut = data.size() > TextLimit;
            if (viewer.cut) data.resize(TextLimit);
            // A byte-order mark, and Windows line ends.
            if (data.compare(0, 3, "\xEF\xBB\xBF") == 0) data.erase(0, 3);
            std::string line;
            const int width = Gfx::Width - 80;
            auto flush = [this, &line, width]() {
                for (char &c : line) {
                    if (c == '\t') c = ' ';
                    else if (static_cast<unsigned char>(c) < 32) c = '?';
                }
                if (line.empty()) {
                    viewer.lines.push_back("");
                } else if (line.size() < 60) {
                    viewer.lines.push_back(line);
                } else {
                    for (const std::string &part : g.wrap(line, Small, width)) viewer.lines.push_back(part);
                }
                line.clear();
            };
            for (char c : data) {
                if (c == '\r') continue;
                if (c == '\n') {
                    flush();
                    if (viewer.lines.size() > 60000) break;
                } else {
                    line += c;
                }
            }
            if (!line.empty()) flush();
        } else {
            viewer.size = static_cast<uint64_t>(std::max<int64_t>(0, fs::fileSize(path)));
        }
        screen = Screen::Viewer;
    }

    // The bytes of the rows on screen, read when they are not in memory.
    void hexRead()
    {
        const uint64_t start = viewer.row * 16;
        const uint64_t end = std::min(viewer.size, start + HexRows * 16);
        if (viewer.windowStart != UINT64_MAX && start >= viewer.windowStart &&
            end <= viewer.windowStart + viewer.window.size()) {
            return;
        }
        // A 16 KB window around the rows shown (64-bit offsets: files past 2 GB).
        const uint64_t from = start >= 8192 ? (start - 8192) & ~uint64_t(15) : 0;
        viewer.windowStart = from;
        viewer.window.clear();
        std::ifstream file(viewer.path, std::ios::binary);
        if (!file) return;
        file.seekg(static_cast<std::streamoff>(from));
        viewer.window.resize(16384);
        file.read(&viewer.window[0], static_cast<std::streamsize>(viewer.window.size()));
        viewer.window.resize(static_cast<size_t>(std::max<std::streamsize>(0, file.gcount())));
    }

    void viewerInput()
    {
        if (pressed(backButton())) {
            screen = viewer.from;
            return;
        }
        Viewer &v = viewer;
        if (v.mode == ViewMode::Image) {
            const int count = static_cast<int>(v.pictures.size());
            auto show = [&v](int index) {
                v.index = index;
                v.zoom = 0;
                v.turn = 0;
                v.panX = v.panY = 0;
            };
            if (count > 1 && pressed(Button::L)) show((v.index + count - 1) % count);
            if (count > 1 && pressed(Button::R)) show((v.index + 1) % count);
            if (pressed(confirmButton())) {
                v.zoom = (v.zoom + 1) % 3;
                if (v.zoom == 0) v.panX = v.panY = 0;
            }
            if (pressed(Button::Triangle)) v.turn = (v.turn + 1) % 4;
            if (pressed(Button::Square)) {
                const std::string path = v.pictures[v.index];
                useWallpaper(path);
            }
            if (v.zoom > 0) {
                const float step = 40;
                if (input.held & Button::Left) v.panX += step * dt * 8;
                if (input.held & Button::Right) v.panX -= step * dt * 8;
                if (input.held & Button::Up) v.panY += step * dt * 8;
                if (input.held & Button::Down) v.panY -= step * dt * 8;
            } else {
                if (count > 1 && repeated(Button::Left)) show((v.index + count - 1) % count);
                if (count > 1 && repeated(Button::Right)) show((v.index + 1) % count);
            }
            return;
        }
        if (v.mode == ViewMode::Text) {
            const int page = static_cast<int>((ListBottom - 70) / TextLineHeight);
            const int last = std::max(0, static_cast<int>(v.lines.size()) - page);
            if (repeated(Button::Down)) v.top = std::min(last, v.top + 1);
            if (repeated(Button::Up)) v.top = std::max(0, v.top - 1);
            if (repeated(Button::R) || repeated(Button::Right)) v.top = std::min(last, v.top + page);
            if (repeated(Button::L) || repeated(Button::Left)) v.top = std::max(0, v.top - page);
            if (pressed(Button::Triangle)) openViewer(v.path, ViewMode::Hex);
            return;
        }
        const uint64_t rows = (v.size + 15) / 16;
        const uint64_t last = rows > HexRows ? rows - HexRows : 0;
        if (repeated(Button::Down)) v.row = std::min(last, v.row + 1);
        if (repeated(Button::Up) && v.row > 0) v.row -= 1;
        if (repeated(Button::R) || repeated(Button::Right)) v.row = std::min(last, v.row + HexRows);
        if (repeated(Button::L) || repeated(Button::Left)) v.row = v.row > HexRows ? v.row - HexRows : 0;
        if (pressed(Button::Square)) {
            // Jump to an offset, typed in hexadecimal.
            type(L("Go to offset (hex)", "Ir para a posição (hex)"), "", platform::Keyboard::Text,
                 [this, last](const std::string &text) {
                     const uint64_t at = std::strtoull(text.c_str(), nullptr, 16);
                     viewer.row = std::min(last, at / 16);
                 });
        }
    }

    void drawViewer()
    {
        Viewer &v = viewer;
        if (v.mode == ViewMode::Image) {
            const std::string &path = v.pictures[v.index];
            int w = 0, h = 0;
            SDL_Texture *picture = g.picture(path, 1600, w, h);
            g.round(0, 0, Gfx::Width, Gfx::Height, 0, rgb(0, 0, 0, 235));
            if (picture != nullptr && w > 0 && h > 0) {
                const bool sideways = v.turn % 2 == 1;
                const float fw = sideways ? h : w, fh = sideways ? w : h;
                float scale = std::min(Gfx::Width / fw, (Gfx::Height - 0.0f) / fh);
                scale *= v.zoom == 0 ? 1.0f : v.zoom == 1 ? 2.0f : 4.0f;
                // Panning stays inside the picture.
                const float limitX = std::max(0.0f, (fw * scale - Gfx::Width) / 2);
                const float limitY = std::max(0.0f, (fh * scale - Gfx::Height) / 2);
                v.panX = std::max(-limitX, std::min(limitX, v.panX));
                v.panY = std::max(-limitY, std::min(limitY, v.panY));
                const float dw = w * scale, dh = h * scale;
                SDL_FRect box{Gfx::Width / 2.0f - dw / 2 + v.panX, Gfx::Height / 2.0f - dh / 2 + v.panY, dw, dh};
                SDL_SetTextureAlphaMod(picture, 255);
                SDL_SetTextureColorMod(picture, 255, 255, 255);
                SDL_RenderCopyExF(g.renderer(), picture, nullptr, &box, 90.0 * v.turn, nullptr, SDL_FLIP_NONE);
            } else {
                g.text(L("Opening…", "Abrindo…"), Gfx::Width / 2, Gfx::Height / 2 - 10, Body, pal::Muted,
                       Align::Center);
            }
            // The name and the place in the folder, on a band at the top.
            g.round(0, 0, Gfx::Width, 50, 0, rgb(0, 0, 0, 150));
            g.text(baseName(path), 24, 14, BodyStrong, pal::Text, Align::Left, 700);
            if (v.pictures.size() > 1) {
                g.text(std::to_string(v.index + 1) + " / " + std::to_string(v.pictures.size()), Gfx::Width - 24, 15,
                       Small, pal::Muted, Align::Right);
            }
            hit(0, 60, Gfx::Width / 3, Gfx::Height - 120, [this] { inject(Button::L); });
            hit(Gfx::Width * 2 / 3, 60, Gfx::Width / 3, Gfx::Height - 120, [this] { inject(Button::R); });
            hit(Gfx::Width / 3, 60, Gfx::Width / 3, Gfx::Height - 120, [this] { inject(confirmButton()); });
            drawHints({{confirmButton(), L("Zoom", "Zoom")},
                       {Button::Triangle, L("Turn", "Girar")},
                       {Button::Square, L("Wallpaper", "Papel de parede")},
                       {backButton(), L("Back", "Voltar")}});
            return;
        }
        drawTopBar(baseName(v.path));
        card(20, 62, Gfx::Width - 40, ListBottom - 54);
        if (v.mode == ViewMode::Text) {
            const int page = static_cast<int>((ListBottom - 70) / TextLineHeight);
            float y = 74;
            for (int i = v.top; i < std::min(static_cast<int>(v.lines.size()), v.top + page); ++i) {
                g.text(v.lines[i], 40, y, Small, pal::Text, Align::Left, Gfx::Width - 80);
                y += TextLineHeight;
            }
            if (v.lines.empty()) g.text(L("(empty)", "(vazio)"), 40, 74, Small, pal::Faint);
            std::string where = std::string(L("Line ", "Linha ")) + std::to_string(v.top + 1) + " / " +
                                std::to_string(v.lines.size());
            if (v.cut) where += L("  ·  only the first 1 MB", "  ·  só o primeiro 1 MB");
            g.text(where, 30, ListBottom + 14, Tiny, pal::Faint);
            drawHints({{Button::L, L("Page", "Página")},
                       {Button::Triangle, L("Hexadecimal", "Hexadecimal")},
                       {backButton(), L("Back", "Voltar")}});
            return;
        }
        hexRead();
        static const char digits[] = "0123456789ABCDEF";
        float y = 74;
        for (int r = 0; r < HexRows; ++r) {
            const uint64_t offset = (v.row + r) * 16;
            if (offset >= v.size && !(v.size == 0 && r == 0)) break;
            char text[16];
            std::snprintf(text, sizeof text, "%08llX", static_cast<unsigned long long>(offset));
            g.text(text, 34, y, SmallStrong, pal::Accent);
            std::string ascii;
            for (int c = 0; c < 16; ++c) {
                const uint64_t at = offset + c;
                if (at >= v.size || at < v.windowStart || at - v.windowStart >= v.window.size()) break;
                const unsigned char b = static_cast<unsigned char>(v.window[at - v.windowStart]);
                const char pair[3] = {digits[b >> 4], digits[b & 15], 0};
                g.text(pair, 150 + c * 30 + (c >= 8 ? 10 : 0), y, Small, b ? pal::Text : pal::Faint);
                ascii += b >= 32 && b < 127 ? static_cast<char>(b) : '.';
            }
            g.text(ascii, 650, y, Small, pal::Muted);
            y += 21;
        }
        g.text(sizeText(v.size) + "  ·  " + std::to_string(v.size) + L(" bytes", " bytes"), 30, ListBottom + 14, Tiny,
               pal::Faint);
        drawHints({{Button::L, L("Page", "Página")},
                   {Button::Square, L("Go to", "Ir para")},
                   {backButton(), L("Back", "Voltar")}});
    }

    // ------------------------------------------------------------ home
    //
    // Two areas, as on the PS5: Games (the library and the games played
    // last) and Store and tools. L and R switch between them.

    std::vector<int> toolTiles() const
    {
        std::vector<int> list;
        for (int i = 0; i < TileCount; ++i) {
            if (Tiles[i].screen != Screen::Games) list.push_back(i);
        }
        return list;
    }

    // The games after the library on the home row: the ones played last,
    // or (before any) the first ones of the library.
    std::vector<GameRef> homeGames() const
    {
        const int room = HomeGameSlots - 1;
        std::vector<GameRef> list;
        for (const std::string &key : book.recent()) {
            const auto found = gameByKey.find(key);
            if (found != gameByKey.end()) list.push_back(found->second);
            if (static_cast<int>(list.size()) == room) return list;
        }
        if (list.empty()) {
            for (int s = 0; s < static_cast<int>(systems.size()); ++s) {
                for (int i = 0; i < static_cast<int>(systems[s].games.size()); ++i) {
                    if (static_cast<int>(list.size()) == room) return list;
                    list.push_back({s, i});
                }
            }
        }
        return list;
    }

    std::string playedText(const std::string &key) const
    {
        const int64_t when = book.lastPlayed(key);
        if (when <= 0) return "";
        const int64_t days = (static_cast<int64_t>(std::time(nullptr)) - when) / 86400;
        if (days <= 0) return L("Played today", "Jogado hoje");
        if (days == 1) return L("Played yesterday", "Jogado ontem");
        return std::string(L("Played ", "Jogado há ")) + std::to_string(days) + L(" days ago", " dias");
    }

    void homeInput()
    {
        takeLibrary();
        if (!libraryScanned && !libraryScanning) {
            scanLibrary();
        }
        if (pressed(Button::L)) homeArea = 0;
        if (pressed(Button::R)) homeArea = 1;
        if (homeArea == 0) {
            const std::vector<GameRef> games = homeGames();
            const int count = 1 + static_cast<int>(games.size());
            homeGameFocus = std::max(0, std::min(homeGameFocus, count - 1));
            if (repeated(Button::Left) && homeGameFocus > 0) --homeGameFocus;
            if (repeated(Button::Right) && homeGameFocus < count - 1) ++homeGameFocus;
            if (pressed(confirmButton())) {
                if (homeGameFocus == 0) {
                    go(Screen::Games);
                } else {
                    const GameRef ref = games[homeGameFocus - 1];
                    launchGame(systems[ref.system], systems[ref.system].games[ref.game]);
                }
                return;
            }
            if (pressed(Button::Triangle) && homeGameFocus > 0) {
                openDetails(games[homeGameFocus - 1], Screen::Home);
                return;
            }
        } else {
            const std::vector<int> tools = toolTiles();
            homeFocus = std::max(0, std::min(homeFocus, static_cast<int>(tools.size()) - 1));
            if (repeated(Button::Left) && homeFocus > 0) --homeFocus;
            if (repeated(Button::Right) && homeFocus < static_cast<int>(tools.size()) - 1) ++homeFocus;
            if (pressed(confirmButton())) {
                go(Tiles[tools[homeFocus]].screen);
                return;
            }
        }
        if (pressed(Button::Start)) {
            ask(L("Close EXP VITA?", "Fechar o EXP VITA?"),
                L("Files stop arriving once it is closed.",
                  "Os arquivos param de chegar quando ele fecha."),
                {L("Close", "Fechar"), L("Cancel", "Cancelar")},
                [this](int choice) { quit = choice == 0; }, "x");
        }
    }

    // The area names beside the logo, L and R.
    void drawAreaTabs()
    {
        const char *names[2] = {L("Games", "Jogos"), L("Store and tools", "Loja e ferramentas")};
        float x = 222;
        drawGlyph(Button::L, x, 15);
        hit(x - 6, 6, 38, 44, [this] { inject(Button::L); });
        x += 40;
        for (int i = 0; i < 2; ++i) {
            const int w = g.textWidth(names[i], Heading);
            const bool on = i == homeArea;
            g.text(names[i], x, 16, Heading, on ? pal::Text : pal::Faint);
            if (on) g.round(x, 46, w, 3, 1.5f, pal::Accent);
            hit(x - 10, 6, w + 20, 46, [this, i] { homeArea = i; });
            x += w + 28;
        }
        drawGlyph(Button::R, x - 8, 15);
        hit(x - 14, 6, 38, 44, [this] { inject(Button::R); });
    }

    // A row of tiles; the focused one is bigger and lit. draw fills a tile.
    void drawTileRow(int count, int focus, float *anim,
                     const std::function<void(int, float, float, float, bool)> &draw,
                     const std::function<void(int)> &touched)
    {
        const float small = 82, big = 114, gap = 14; // nine tiles fit
        float x = 40;
        const float rowY = 78;
        for (int i = 0; i < count; ++i) {
            anim[i] = approach(anim[i], i == focus ? 1.0f : 0.0f, dt, 14);
            const float size = small + (big - small) * anim[i];
            const float ty = rowY + (big - size) / 2;
            if (i == focus) {
                g.glow(x, ty, size, size, 22, pal::Accent, 14);
            }
            g.round(x, ty, size, size, 22, rgb(255, 255, 255, static_cast<uint8_t>(22 + 26 * anim[i])));
            draw(i, x, ty, size, i == focus);
            if (i == focus) {
                g.outline(x, ty, size, size, 22, 3, rgb(255, 255, 255, 240));
            }
            hit(x, ty, size, size, [touched, i] { touched(i); });
            x += size + gap;
        }
    }

    // A game's picture fitted in a square, or an icon when it has none.
    void drawCover(const library::Game &game, library::Kind kind, float x, float y, float size,
                   bool titleWhenBare)
    {
        int w = 0, h = 0;
        SDL_Texture *cover = game.cover.empty() ? nullptr : g.picture(game.cover, 192, w, h);
        if (cover != nullptr && w > 0 && h > 0) {
            const float inner = size - size * 0.08f;
            const float scale = std::min(inner / w, inner / h);
            g.drawPicture(cover, x + (size - w * scale) / 2, y + (size - h * scale) / 2, w * scale, h * scale);
            return;
        }
        const float icon = size * 0.42f;
        g.icon(kind == library::Kind::RetroArch ? "gamepad-2" : "joystick", x + (size - icon) / 2,
               y + (size - icon) / 2 - (titleWhenBare ? size * 0.1f : 0), icon, pal::Faint);
        if (titleWhenBare) {
            g.paragraph(game.title, x + 10, y + size - 42, Tiny, pal::Muted, static_cast<int>(size - 20), 2);
        }
    }

    void pill(const std::string &label, float x, float y, bool filled, std::function<void()> touched,
              float *width = nullptr)
    {
        const float pw = g.textWidth(label, BodyStrong) + 64;
        if (filled) {
            g.glow(x, y, pw, 46, 23, rgb(255, 255, 255), 8);
            g.round(x, y, pw, 46, 23, rgb(255, 255, 255));
        } else {
            g.round(x, y, pw, 46, 23, rgb(255, 255, 255, 26));
            g.outline(x, y, pw, 46, 23, 2, rgb(255, 255, 255, 120));
        }
        g.text(label, x + pw / 2, y + 11, BodyStrong, filled ? rgb(10, 20, 40) : pal::Text, Align::Center);
        hit(x, y, pw, 46, std::move(touched));
        if (width != nullptr) *width = pw;
    }

    void drawHome()
    {
        takeLibrary();
        drawTopBar("");
        drawAreaTabs();
        const float heroY = 236;
        const float cx = 520, cy = heroY - 6, cw = 400, ch = 236;
        if (homeArea == 0) {
            const std::vector<GameRef> games = homeGames();
            const int count = 1 + static_cast<int>(games.size());
            homeGameFocus = std::max(0, std::min(homeGameFocus, count - 1));
            drawTileRow(count, homeGameFocus, homeGameAnim,
                        [this, &games](int i, float x, float y, float size, bool focused) {
                            if (i == 0) {
                                const float icon = size * 0.46f;
                                g.icon("layout-grid", x + (size - icon) / 2, y + (size - icon) / 2, icon,
                                       focused ? pal::Text : pal::Muted);
                                return;
                            }
                            const GameRef ref = games[i - 1];
                            drawCover(systems[ref.system].games[ref.game], systems[ref.system].kind, x, y,
                                      size, false);
                        },
                        [this](int i) {
                            if (homeGameFocus == i) inject(confirmButton());
                            else homeGameFocus = i;
                        });
            if (homeGameFocus == 0) {
                g.text(L("Library", "Biblioteca"), 40, heroY, Title, pal::Text);
                g.paragraph(L("Every game: PS Vita, PSP, PS1, ports, retro systems and homebrew, "
                              "with Favorites and your own collections.",
                              "Todos os jogos: PS Vita, PSP, PS1, ports, retrô e homebrews, com "
                              "Favoritos e suas próprias coleções."),
                            40, heroY + 50, Body, pal::Muted, 430, 3);
                pill(L("Open", "Abrir"), 40, 412, true, [this] { inject(confirmButton()); });
                card(cx, cy, cw, ch);
                drawHomeCard(Screen::Games, cx + 24, cy + 22, cw - 48, ch - 44);
                drawHints({{confirmButton(), L("Open", "Abrir")}, {Button::Start, L("Close", "Fechar")}});
            } else {
                const GameRef ref = games[homeGameFocus - 1];
                const library::System &system = systems[ref.system];
                const library::Game &game = system.games[ref.game];
                float ty = heroY - 4;
                ty += g.paragraph(game.title, 40, ty, Title, pal::Text, 450, 2, 1.1f) + 8;
                std::string sub = system.label;
                const std::string played = playedText(library::keyOf(system, game));
                if (!played.empty()) sub += "  ·  " + played;
                g.text(sub, 40, ty, Body, pal::Muted, Align::Left, 450);
                float pw = 0;
                pill(L("Play", "Jogar"), 40, 412, true, [this] { inject(confirmButton()); }, &pw);
                pill(L("Details", "Detalhes"), 40 + pw + 14, 412, false, [this] { inject(Button::Triangle); });
                card(cx, cy, cw, ch);
                drawCover(game, system.kind, cx + (cw - (ch - 24)) / 2, cy + 12, ch - 24, true);
                drawHints({{confirmButton(), L("Play", "Jogar")},
                           {Button::Triangle, L("Details", "Detalhes")},
                           {Button::Start, L("Close", "Fechar")}});
            }
            return;
        }

        const std::vector<int> tools = toolTiles();
        homeFocus = std::max(0, std::min(homeFocus, static_cast<int>(tools.size()) - 1));
        drawTileRow(static_cast<int>(tools.size()), homeFocus, homeAnim,
                    [this, &tools](int i, float x, float y, float size, bool focused) {
                        const float iconSize = size * 0.46f;
                        g.icon(Tiles[tools[i]].icon, x + (size - iconSize) / 2, y + (size - iconSize) / 2,
                               iconSize, focused ? pal::Text : pal::Muted);
                    },
                    [this](int i) {
                        homeFocus = i;
                        inject(confirmButton());
                    });
        const Tile &tile = Tiles[tools[homeFocus]];
        g.text(L(tile.en, tile.pt), 40, heroY, Title, pal::Text);
        g.paragraph(L(tile.aboutEn, tile.aboutPt), 40, heroY + 50, Body, pal::Muted, 430, 3);
        pill(L("Open", "Abrir"), 40, 412, true, [this] { inject(confirmButton()); });
        card(cx, cy, cw, ch);
        drawHomeCard(tile.screen, cx + 24, cy + 22, cw - 48, ch - 44);
        drawHints({{confirmButton(), L("Open", "Abrir")}, {Button::Start, L("Close", "Fechar")}});
    }

    void drawHomeCard(Screen which, float x, float y, float w, float h)
    {
        switch (which) {
        case Screen::Games: {
            takeLibrary();
            if (!libraryScanned && !libraryScanning) {
                scanLibrary();
            }
            if (libraryScanning && systems.empty()) {
                g.text(L("Looking for games…", "Procurando jogos…"), x, y, Body, pal::Muted);
                break;
            }
            int total = 0;
            for (const library::System &sys : systems) total += static_cast<int>(sys.games.size());
            g.text(std::to_string(total), x, y - 6, Title, pal::Text);
            g.text(total == 1 ? L("game", "jogo") : L("games", "jogos"),
                   x + g.textWidth(std::to_string(total), Title) + 10, y + 10, Body, pal::Muted);
            float ry = y + 52;
            for (size_t i = 0; i < systems.size() && i < 4; ++i) {
                g.text(systems[i].label, x, ry, Body, pal::Muted, Align::Left,
                       static_cast<int>(w - 60));
                g.text(std::to_string(systems[i].games.size()), x + w, ry, BodyStrong, pal::Text,
                       Align::Right);
                ry += 32;
            }
            if (systems.size() > 4) {
                g.text("+" + std::to_string(systems.size() - 4) + L(" systems", " sistemas"), x,
                       ry, Small, pal::Faint);
            }
            break;
        }
        case Screen::Files: {
            if (parts.empty()) {
                parts = platform::partitions();
            }
            float py = y;
            for (const platform::Partition &part : parts) {
                if (readOnlyPath(part.name) || py > y + h - 60) {
                    continue;
                }
                drawPartitionUsage(part, x, py, w);
                py += 70;
            }
            break;
        }
        case Screen::Downloads: {
            app::Activity active;
            if (service.current(active)) {
                g.text(L("Downloading", "Baixando"), x, y, SmallStrong, pal::Accent);
                g.text(active.name, x, y + 24, BodyStrong, pal::Text, Align::Left, int(w));
                const float part = active.total > 0 ? float(active.done) / active.total : 0;
                g.bar(x, y + 58, w, 8, part, rgb(255, 255, 255, 30), pal::Accent);
                g.text(sizeText(active.done) +
                           (active.total > 0 ? " / " + sizeText(active.total) : ""),
                       x, y + 74, Small, pal::Muted);
            } else {
                g.text(L("Nothing downloading now", "Nada baixando agora"), x, y, Body,
                       pal::Muted);
            }
            const auto history = service.history();
            float hy = y + 112;
            g.text(L("Recent", "Recentes"), x, hy, SmallStrong, pal::Faint);
            hy += 26;
            for (size_t i = 0; i < history.size() && i < 3; ++i) {
                g.icon(history[i].ok ? "circle-check" : "circle-x", x, hy + 1, 18,
                       history[i].ok ? pal::Good : pal::Bad);
                g.text(history[i].name, x + 28, hy, Small, pal::Text, Align::Left, int(w - 28));
                hy += 26;
            }
            if (history.empty()) {
                g.text(L("No downloads yet.", "Nenhum download ainda."), x, hy, Small,
                       pal::Faint);
            }
            break;
        }
        case Screen::Receive: {
            const std::string url = address();
            if (url.empty()) {
                g.icon("wifi", x, y, 40, pal::Bad);
                g.paragraph(L("Connect the Vita to Wi-Fi to receive files.",
                              "Conecte o Vita ao Wi-Fi para receber arquivos."),
                            x, y + 56, Body, pal::Muted, int(w), 3);
                break;
            }
            g.qr(url, x, y, 150);
            g.text(L("Address", "Endereço"), x + 170, y + 4, SmallStrong, pal::Faint);
            g.paragraph(url, x + 170, y + 28, Heading, pal::Text, int(w - 170), 3, 1.2f);
            g.paragraph(L("Scan with your phone or type it on a computer.",
                          "Escaneie com o celular ou digite no computador."),
                        x + 170, y + 100, Small, pal::Muted, int(w - 170), 3);
            break;
        }
        case Screen::Install: {
            if (!vpksScanned) {
                findVpks();
            }
            g.text(std::to_string(found.size()), x, y - 6, Huge, pal::Text);
            g.text(found.size() == 1 ? L("VPK found", "VPK encontrado")
                                     : L("VPKs found", "VPKs encontrados"),
                   x + g.textWidth(std::to_string(found.size()), Huge) + 12, y + 16, Body,
                   pal::Muted);
            float vy = y + 70;
            for (size_t i = 0; i < found.size() && i < 4; ++i) {
                g.icon("package", x, vy + 1, 18, pal::Muted);
                g.text(baseName(found[i].path), x + 28, vy, Small, pal::Text, Align::Left,
                       int(w - 28));
                vy += 28;
            }
            break;
        }
        case Screen::Organize: {
            if (!organized) {
                g.icon("sparkles", x, y, 40, pal::Accent);
                g.paragraph(L("Not analyzed yet. Open it to check the memory card.",
                              "Ainda não analisado. Abra para verificar o cartão."),
                            x, y + 56, Body, pal::Muted, int(w), 3);
                break;
            }
            const struct {
                organize::Kind kind;
                const char *en, *pt;
                Color color;
            } rows[] = {
                {organize::Kind::LooseFile, "Loose files", "Arquivos soltos", pal::Accent},
                {organize::Kind::EmptyFolder, "Empty folders", "Pastas vazias", pal::Accent},
                {organize::Kind::MissingData, "Apps missing data", "Apps sem dados", pal::Warn},
                {organize::Kind::EmptyData, "Empty app data", "Dados de app vazios", pal::Warn},
            };
            float ry = y;
            for (const auto &row : rows) {
                const size_t n = report.count(row.kind);
                g.text(std::to_string(n), x, ry, Heading, n ? row.color : pal::Faint);
                g.text(L(row.en, row.pt), x + 48, ry + 3, Body, pal::Muted);
                ry += 44;
            }
            break;
        }
        case Screen::Settings: {
            const std::string lang = settings.language == "auto" ? L("Automatic", "Automático")
                                     : settings.language == "pt" ? "Português"
                                                                 : "English";
            const std::pair<std::string, std::string> rows[] = {
                {L("Language", "Idioma"), lang},
                {L("Hidden files", "Arquivos ocultos"),
                 settings.showHidden ? L("Shown", "Visíveis") : L("Hidden", "Escondidos")},
                {L("Install warning", "Aviso de instalação"),
                 settings.warnInstall ? L("On", "Ligado") : L("Off", "Desligado")},
            };
            float ry = y;
            for (const auto &row : rows) {
                g.text(row.first, x, ry, Body, pal::Muted);
                g.text(row.second, x + w, ry, BodyStrong, pal::Text, Align::Right);
                ry += 44;
            }
            break;
        }
        case Screen::Store: {
            if (!storeLoaded) {
                g.text(L("Reading the catalogs…", "Lendo os catálogos…"), x, y, Body, pal::Muted);
                break;
            }
            size_t ports = 0;
            for (const catalog::Entry &e : storeVita) ports += e.type == catalog::Type::Port;
            const size_t total = storeVita.size() + storePsp.size();
            if (total == 0) {
                g.icon("shopping-bag", x, y, 40, pal::Accent);
                g.paragraph(L("Open it to read the catalogs (it needs Wi-Fi the first time).",
                              "Abra para ler os catálogos (na primeira vez precisa de Wi-Fi)."),
                            x, y + 56, Body, pal::Muted, int(w), 3);
                break;
            }
            g.text(std::to_string(total), x, y - 6, Huge, pal::Text);
            g.text(L("apps", "apps"), x + g.textWidth(std::to_string(total), Huge) + 12, y + 16, Body, pal::Muted);
            const std::pair<std::string, size_t> rows[] = {
                {L("Vita homebrew and tools", "Homebrews e ferramentas de Vita"), storeVita.size() - ports},
                {L("Ports", "Ports"), ports},
                {L("PSP homebrew", "Homebrews de PSP"), storePsp.size()},
            };
            float ry = y + 62;
            for (const auto &row : rows) {
                g.text(row.first, x, ry, Body, pal::Muted);
                g.text(std::to_string(row.second), x + w, ry, BodyStrong, pal::Text, Align::Right);
                ry += 34;
            }
            break;
        }
        case Screen::About: {
            const SDL_Point size = g.imageSize("brand/logo-full.png");
            if (size.x > 0) {
                const float scale = std::min(w / size.x, h / size.y);
                const float iw = size.x * scale, ih = size.y * scale;
                g.image("brand/logo-full.png", x + (w - iw) / 2, y + (h - ih) / 2, iw, ih);
            }
            break;
        }
        default:
            break;
        }
    }

    std::string address() const
    {
        if (ip.empty() || service.port() == 0) {
            return "";
        }
        std::string url = "http://" + ip;
        if (service.port() != 80) {
            url += ":" + std::to_string(service.port());
        }
        return url;
    }

    // ------------------------------------------------------------ files screen

    void filesInput()
    {
        const int count = fileCount();
        if (repeated(Button::Up) && fileFocus > 0) --fileFocus;
        if (repeated(Button::Down) && fileFocus < count - 1) ++fileFocus;
        if (repeated(Button::L)) fileFocus = std::max(0, fileFocus - 8);
        if (repeated(Button::R)) fileFocus = std::min(count - 1, fileFocus + 8);
        if (pressed(confirmButton())) openFocused();
        if (pressed(backButton())) up();
        if (pressed(Button::Triangle)) fileOptions();
        if (pressed(Button::Square) && !cwd.empty() && count > 0) {
            const std::string path = pathAt(fileFocus);
            if (!marks.erase(path)) {
                marks.insert(path);
            }
            if (fileFocus < count - 1) ++fileFocus;
        }
        inspectLater(pathAt(fileFocus));
        inspectIfDue();
    }

    void drawFiles()
    {
        drawTopBar(L("Files", "Arquivos"));
        // Where we are.
        g.icon(cwd.empty() ? "layers" : "hard-drive", 30, 66, 20, pal::Accent);
        int pathRoom = 538;
        if (!cwd.empty()) {
            const std::string count = std::to_string(entries.size()) + L(" items", " itens");
            pathRoom -= g.text(count, 596, 67, Small, pal::Faint, Align::Right) + 14;
        }
        // A long path is cut with "…" before it reaches the item count.
        g.text(prettyPath(cwd), 58, 66, SmallStrong, pal::Text, Align::Left, pathRoom);

        const float lx = 28, lw = 568;
        const int count = fileCount();
        if (count == 0) {
            g.text(L("This folder is empty.", "Esta pasta está vazia."), lx + 14, ListTop + 14,
                   Body, pal::Muted);
        }
        drawList(count, fileFocus, fileScroll, lx, ListTop, lw, ListBottom - ListTop,
                 [this](int i, float x, float y, float w, bool focused) {
                     if (cwd.empty()) {
                         const platform::Partition &part = parts[i];
                         g.icon("hard-drive", x + 14, y + 11, 24,
                                focused ? pal::Text : pal::Muted);
                         g.text(part.name, x + 50, y + 12, BodyStrong, pal::Text);
                         g.text(part.label, x + 50 + g.textWidth(part.name, BodyStrong) + 10,
                                y + 14, Small, pal::Muted);
                         if (part.totalBytes > 0) {
                             g.text(sizeText(part.freeBytes) + L(" free", " livres"), x + w - 14,
                                    y + 14, Small, pal::Muted, Align::Right);
                         }
                         return;
                     }
                     const fs::Entry &e = entries[i];
                     const bool marked = marks.count(join(cwd, e.name)) != 0;
                     g.icon(marked ? "square-check" : iconFor(e), x + 14, y + 11, 24,
                            marked ? pal::Accent : (focused ? pal::Text : pal::Muted));
                     const std::string right =
                         e.folder ? "" : (e.size >= 0 ? sizeText(static_cast<uint64_t>(e.size)) : "");
                     const int rw = right.empty() ? 0 : g.textWidth(right, Small) + 24;
                     g.text(e.name, x + 50, y + 12, focused ? BodyStrong : Body, pal::Text,
                            Align::Left, int(w - 64 - rw));
                     if (!right.empty()) {
                         g.text(right, x + w - 14, y + 14, Small, pal::Muted, Align::Right);
                     }
                 });

        drawFileDetails(620, ListTop, 312, ListBottom - ListTop);

        std::vector<Hint> hints = {{confirmButton(), L("Open", "Abrir")},
                                   {backButton(), L("Back", "Voltar")},
                                   {Button::Triangle, L("Options", "Opções")}};
        if (!cwd.empty()) {
            hints.push_back({Button::Square, L("Mark", "Marcar")});
        }
        drawHints(hints);
    }

    void drawFileDetails(float x, float y, float w, float h)
    {
        card(x, y, w, h);
        const float px = x + 22, pw = w - 44;
        float py = y + 22;
        if (fileCount() == 0) {
            return;
        }
        if (cwd.empty()) {
            const platform::Partition &part = parts[fileFocus];
            g.icon("hard-drive", px, py, 56, pal::Accent);
            py += 76;
            drawPartitionUsage(part, px, py, pw);
            if (readOnlyPath(part.name)) {
                g.paragraph(L("System partition: shown, never changed.",
                              "Partição do sistema: só leitura."),
                            px, py + 80, Small, pal::Warn, int(pw), 3);
            }
            return;
        }
        const fs::Entry &e = entries[fileFocus];
        const std::string path = join(cwd, e.name);
        g.icon(iconFor(e), px, py, 56, pal::Accent);
        py += 74;
        py += g.paragraph(e.name, px, py, Heading, pal::Text, int(pw), 3, 1.2f) + 8;
        const auto fact = [&](const std::string &label, const std::string &value) {
            if (value.empty()) {
                return;
            }
            g.text(label, px, py, Small, pal::Faint);
            g.text(value, px + pw, py, Small, pal::Text, Align::Right, int(pw - 90));
            py += 26;
        };
        if (e.folder) {
            fact(L("Type", "Tipo"), L("Folder", "Pasta"));
        } else {
            fact(L("Size", "Tamanho"), e.size >= 0 ? sizeText(static_cast<uint64_t>(e.size)) : "");
            const std::string ext = extOf(e.name);
            fact(L("Type", "Tipo"), isVpk(e.name)       ? L("Vita app (VPK)", "App de Vita (VPK)")
                                    : isArchive(e.name) ? L("Archive", "Arquivo compactado")
                                                        : (ext.empty() ? "" : upper(ext)));
        }
        if (e.modified == 0) {
            // Read only for the entry with the focus: one look per file at
            // the memory card would slow every folder down.
            auto found = modifiedCache.find(path);
            if (found == modifiedCache.end()) {
                found = modifiedCache.emplace(path, fileops::modifiedTime(path)).first;
            }
            fact(L("Modified", "Modificado"), dateText(found->second));
        } else {
            fact(L("Modified", "Modificado"), dateText(e.modified));
        }
        if (!e.folder && isVpk(e.name)) {
            const auto info = vpkInfo.find(path);
            if (info != vpkInfo.end()) {
                py += 6;
                fact(L("App", "App"), info->second.title);
                fact(L("Title ID", "Title ID"), info->second.titleId);
                fact(L("Version", "Versão"), info->second.version);
                if (info->second.extendedPermissions) {
                    g.icon("triangle-exclamation-point", px, py + 2, 18, pal::Warn);
                    g.paragraph(L("Asks for extended access.", "Pede acesso estendido."),
                                px + 26, py, Small, pal::Warn, int(pw - 26), 2);
                    py += 26;
                }
            } else if (vpkError.count(path)) {
                g.paragraph(vpkError[path], px, py + 6, Small, pal::Bad, int(pw), 3);
            }
        }
        // What is waiting to be pasted, or marked.
        float by = y + h - 22;
        if (!clipboard.empty()) {
            by -= 24;
            g.icon("clipboard-paste", px, by + 1, 18, pal::Accent);
            g.text(std::to_string(clipboard.size()) +
                       (clipboardCut ? L(" to move", " para mover") : L(" to copy", " para copiar")),
                   px + 26, by, Small, pal::Accent);
        }
        if (!marks.empty()) {
            by -= 24;
            g.icon("square-check", px, by + 1, 18, pal::Accent);
            g.text(std::to_string(marks.size()) + L(" marked", " marcado(s)"), px + 26, by, Small,
                   pal::Accent);
        }
    }

    // ------------------------------------------------------------ downloads

    void downloadsInput()
    {
        if (pressed(Button::L) || pressed(Button::R) || pressed(Button::Left) ||
            pressed(Button::Right)) {
            downloadTab = 1 - downloadTab;
            downloadFocus = 0;
        }
        const auto history = service.history();
        const auto queue = service.queuedLinks();
        app::Activity active;
        const bool busy = service.current(active);
        const int count = downloadTab == 0 ? static_cast<int>(queue.size()) + (busy ? 1 : 0)
                                           : static_cast<int>(history.size());
        if (repeated(Button::Up) && downloadFocus > 0) --downloadFocus;
        if (repeated(Button::Down) && downloadFocus < count - 1) ++downloadFocus;
        downloadFocus = std::max(0, std::min(downloadFocus, count - 1));
        if (pressed(backButton())) screen = Screen::Home;
        if (pressed(Button::Square)) addUrl();
        if (downloadTab == 0 && busy && downloadFocus == 0 &&
            (pressed(confirmButton()) || pressed(Button::Triangle))) {
            openMenu(L("Download", "Download"),
                     {{L("Stop this download", "Parar este download"), "x", true,
                       [this] { service.cancelCurrent(); }},
                      {L("Add a link", "Adicionar link"), "link", true, [this] { addUrl(); }}});
        }
        if (downloadTab == 1 && count > 0 &&
            (pressed(confirmButton()) || pressed(Button::Triangle))) {
            historyOptions(history[downloadFocus], downloadFocus, pressed(confirmButton()));
        }
    }

    void addUrl()
    {
        type(L("Link to download", "Link para baixar"), "https://", platform::Keyboard::Url,
             [this](const std::string &link) {
                 std::string url = text::trim(link);
                 if (url.empty() || url == "https://" || url == "http://") {
                     return;
                 }
                 if (url.find("://") == std::string::npos) {
                     url = "https://" + url;
                 }
                 service.enqueue(url);
                 downloadTab = 0;
                 say(L("Added to the queue.", "Adicionado à fila."));
             });
    }

    void historyOptions(const app::HistoryEntry &entry, int index, bool quick)
    {
        const bool there = entry.ok && fileops::exists(entry.path);
        if (quick && there && isVpk(entry.path)) {
            installVpk(entry.path);
            return;
        }
        std::vector<MenuItem> items;
        if (there && isVpk(entry.path)) {
            items.push_back({L("Install", "Instalar"), "package", true,
                             [this, entry] { installVpk(entry.path); }});
        }
        if (there) {
            items.push_back({L("Show in Files", "Mostrar em Arquivos"), "folder-open", true,
                             [this, entry] {
                                 screen = Screen::Files;
                                 parts = platform::partitions();
                                 cwd = parentOf(entry.path);
                                 reload(baseName(entry.path));
                                 fileScroll = fileFocus * RowHeight;
                             }});
        }
        items.push_back({L("Download again", "Baixar de novo"), "refresh-cw", true,
                         [this, entry] {
                             service.enqueue(entry.url);
                             downloadTab = 0;
                             say(L("Added to the queue.", "Adicionado à fila."));
                         }});
        items.push_back({L("Remove from history", "Remover do histórico"), "x", true,
                         [this, index] { service.removeHistory(static_cast<size_t>(index)); }});
        items.push_back({L("Clear history", "Limpar histórico"), "trash", true, [this] {
                             ask(L("Clear history?", "Limpar o histórico?"),
                                 L("The downloaded files stay where they are.",
                                   "Os arquivos baixados continuam onde estão."),
                                 {L("Clear", "Limpar"), L("Cancel", "Cancelar")},
                                 [this](int c) {
                                     if (c == 0) service.clearHistory();
                                 });
                         }});
        openMenu(entry.name, items);
    }

    void drawTabs(const std::vector<std::string> &tabs, int active, float x, float y)
    {
        for (size_t i = 0; i < tabs.size(); ++i) {
            const float w = g.textWidth(tabs[i], BodyStrong) + 36;
            if (static_cast<int>(i) == active) {
                g.round(x, y, w, 36, 18, rgb(255, 255, 255));
                g.text(tabs[i], x + w / 2, y + 8, BodyStrong, rgb(10, 20, 40), Align::Center);
            } else {
                g.round(x, y, w, 36, 18, pal::Card);
                g.text(tabs[i], x + w / 2, y + 8, Body, pal::Muted, Align::Center);
            }
            x += w + 10;
        }
    }

    void drawDownloads()
    {
        drawTopBar(L("Downloads", "Downloads"));
        drawTabs({L("Queue", "Fila"), L("History", "Histórico")}, downloadTab, 28, 60);
        const auto history = service.history();
        const auto queue = service.queuedLinks();
        app::Activity active;
        const bool busy = service.current(active);
        const float lx = 28, lw = 600, top = ListTop + 6;
        if (downloadTab == 0) {
            const int count = static_cast<int>(queue.size()) + (busy ? 1 : 0);
            if (count == 0) {
                g.icon("download", lx + 14, top + 20, 40, pal::Faint);
                g.paragraph(L("Nothing in the queue. Press □ to type a link, or send links "
                              "from the web page.",
                              "Nada na fila. Aperte □ para digitar um link, ou envie links "
                              "pela página web."),
                            lx + 70, top + 22, Body, pal::Muted, 520, 3);
            }
            drawList(count, downloadFocus, downloadScroll, lx, top, lw, ListBottom - top,
                     [&](int i, float x, float y, float w, bool focused) {
                         if (busy && i == 0) {
                             g.icon("download", x + 14, y + 11, 24, pal::Accent);
                             g.text(active.name, x + 50, y + 6, focused ? BodyStrong : Body,
                                    pal::Text, Align::Left, int(w - 200));
                             const float part = active.total > 0 ? float(active.done) / active.total : 0;
                             g.bar(x + 50, y + 32, w - 210, 5, part, rgb(255, 255, 255, 30),
                                   pal::Accent);
                             g.text(sizeText(active.done) +
                                        (active.total ? " / " + sizeText(active.total) : ""),
                                    x + w - 14, y + 14, Small, pal::Muted, Align::Right);
                             return;
                         }
                         const std::string &link = queue[i - (busy ? 1 : 0)];
                         g.icon("link", x + 14, y + 11, 24, pal::Muted);
                         g.text(link, x + 50, y + 12, Body, pal::Text, Align::Left, int(w - 160));
                         g.text(L("Waiting", "Na fila"), x + w - 14, y + 14, Small, pal::Faint,
                                Align::Right);
                     });
        } else {
            const int count = static_cast<int>(history.size());
            if (count == 0) {
                g.text(L("No downloads yet.", "Nenhum download ainda."), lx + 14, top + 14, Body,
                       pal::Muted);
            }
            drawList(count, downloadFocus, downloadScroll, lx, top, lw, ListBottom - top,
                     [&](int i, float x, float y, float w, bool focused) {
                         const app::HistoryEntry &e = history[i];
                         g.icon(e.ok ? (isVpk(e.name) ? "package" : "circle-check") : "circle-x",
                                x + 14, y + 11, 24, e.ok ? pal::Good : pal::Bad);
                         g.text(e.name.empty() ? e.url : e.name, x + 50, y + 12,
                                focused ? BodyStrong : Body, pal::Text, Align::Left, int(w - 210));
                         g.text(dateText(e.time, true), x + w - 14, y + 14, Small, pal::Faint,
                                Align::Right);
                     });
        }
        // The side card: about the row with the focus.
        const float cx = 652, cw = 280;
        card(cx, ListTop + 6, cw, ListBottom - ListTop - 6);
        float py = ListTop + 28;
        const float px = cx + 22, pw = cw - 44;
        if (downloadTab == 1 && !history.empty()) {
            const app::HistoryEntry &e = history[std::min<size_t>(downloadFocus, history.size() - 1)];
            g.text(e.ok ? L("Saved", "Salvo") : L("Failed", "Falhou"), px, py, SmallStrong,
                   e.ok ? pal::Good : pal::Bad);
            py += 28;
            py += g.paragraph(e.name.empty() ? e.url : e.name, px, py, BodyStrong, pal::Text,
                              int(pw), 3, 1.2f) + 10;
            py += g.paragraph(e.ok ? prettyPath(e.path) : translated(e.error), px, py, Small,
                              e.ok ? pal::Muted : pal::Bad, int(pw), 4) + 10;
            g.paragraph(e.url, px, py, Tiny, pal::Faint, int(pw), 5);
        } else {
            g.icon("link", px, py, 30, pal::Accent);
            g.paragraph(L("Links sent from the web page also land here, and the files go to "
                          "ux0:/download.",
                          "Links enviados pela página web também caem aqui, e os arquivos vão "
                          "para ux0:/download."),
                        px, py + 46, Small, pal::Muted, int(pw), 7);
        }
        drawHints({{confirmButton(), downloadTab == 1 ? L("Open", "Abrir") : L("Options", "Opções")},
                   {Button::Square, L("Add link", "Adicionar link")},
                   {Button::L, L("Tab", "Aba")},
                   {backButton(), L("Back", "Voltar")}});
    }

    // ------------------------------------------------------------ receive

    void toggleFtp()
    {
        if (service.ftpOn()) {
            service.stopFtp();
            say(L("FTP off.", "FTP desligado."));
            return;
        }
        std::vector<net::FtpRoot> roots;
        for (const platform::Partition &part : platform::partitions()) {
            roots.push_back({part.name, part.path, readOnlyPath(part.name)});
        }
        std::string error;
        if (!service.startFtp(roots, error)) {
            tell("FTP", std::string(L("It did not start: ", "Não ligou: ")) + error, false);
            return;
        }
        say(L("FTP on, port 1337.", "FTP ligado, porta 1337."));
    }

    void drawReceive()
    {
        drawTopBar(L("Receive", "Receber"));
        const std::string url = address();
        card(28, 66, 904, 214);
        if (url.empty()) {
            g.icon("wifi", 60, 110, 60, pal::Bad);
            g.text(L("No Wi-Fi", "Sem Wi-Fi"), 150, 108, Title, pal::Text);
            g.paragraph(L("Connect the Vita to Wi-Fi in Settings > Network. The address "
                          "appears here by itself.",
                          "Conecte o Vita ao Wi-Fi em Configurações > Rede. O endereço "
                          "aparece aqui sozinho."),
                        150, 154, Body, pal::Muted, 700, 3);
        } else {
            g.qr(url, 52, 84, 178);
            g.text(L("Open on a computer or phone on the same Wi-Fi",
                     "Abra no computador ou celular no mesmo Wi-Fi"),
                   258, 96, Body, pal::Muted);
            g.text(url, 258, 128, Huge, pal::Text);
            g.paragraph(L("Drag files onto the page to copy them to the memory card, or paste "
                          "links for the Vita to download.",
                          "Arraste arquivos para a página para copiar ao cartão, ou cole "
                          "links para o Vita baixar."),
                        258, 196, Body, pal::Muted, 640, 2);
            const std::string note = service.portNote();
            if (service.ftpOn()) {
                g.icon("hard-drive", 258, 248, 18, pal::Good);
                g.text("FTP: ftp://" + ip + ":" + std::to_string(service.ftpPort()) +
                           L("  (FileZilla, WinSCP; no password)", "  (FileZilla, WinSCP; sem senha)"),
                       284, 248, SmallStrong, pal::Good, Align::Left, 620);
            } else if (!note.empty()) {
                g.text(note, 258, 252, Tiny, pal::Warn, Align::Left, 650);
            }
        }
        g.text(L("ACTIVITY", "ATIVIDADE"), 30, 296, SmallStrong, pal::Faint);
        const auto list = service.activities();
        if (list.empty()) {
            g.text(L("Nothing yet.", "Nada ainda."), 30, 326, Body, pal::Muted);
        }
        float y = 322;
        for (size_t i = 0; i < list.size() && i < 4; ++i) {
            const app::Activity &a = list[i];
            g.round(28, y, 904, 40, 12, pal::Card);
            const Color color = a.state == app::Activity::State::Failed ? pal::Bad
                                : a.state == app::Activity::State::Done  ? pal::Good
                                                                         : pal::Accent;
            const char *icon = a.kind == app::Activity::Kind::Download ? "download"
                               : a.kind == app::Activity::Kind::Sent   ? "arrow-down-to-line"
                                                                       : "hard-drive-download";
            g.icon(icon, 44, y + 10, 20, color);
            g.text(a.name, 76, y + 10, Body, pal::Text, Align::Left, 560);
            std::string right = a.state == app::Activity::State::Failed
                                    ? L("Failed", "Falhou")
                                    : sizeText(a.done) + (a.total && a.state == app::Activity::State::Running
                                                              ? " / " + sizeText(a.total)
                                                              : "");
            g.text(right, 916, y + 11, Small, a.state == app::Activity::State::Failed ? pal::Bad : pal::Muted,
                   Align::Right);
            if (a.state == app::Activity::State::Running && a.total > 0) {
                g.bar(76, y + 34, 820, 3, float(a.done) / a.total, rgb(255, 255, 255, 20), pal::Accent);
            }
            y += 46;
        }
        drawHints({{Button::Square, service.ftpOn() ? L("Turn FTP off", "Desligar FTP") : L("Turn FTP on", "Ligar FTP")},
                   {backButton(), L("Back", "Voltar")}});
    }

    // ------------------------------------------------------------ wallpaper and autoboot

    void useWallpaper(const std::string &path)
    {
        std::string data;
        if (!fs::readFile(path, data)) {
            tell(L("Wallpaper", "Papel de parede"),
                 L("The picture could not be read.", "Não deu para ler a imagem."), false);
            return;
        }
        // A copy of its own, so the wallpaper stays when the picture is moved.
        const std::string kept = platform::dataFolder() + "/wallpaper." + extOf(path);
        fs::makeDirectories(platform::dataFolder());
        if (!settings.wallpaper.empty() && settings.wallpaper != kept) {
            fs::removeFile(settings.wallpaper);
        }
        std::string error;
        if (!fs::writeFile(kept, data) || !g.setWallpaper(kept, error)) {
            fs::removeFile(kept);
            tell(L("Wallpaper", "Papel de parede"),
                 L("This picture cannot be used. PNG, JPG or BMP, up to 4096 x 4096.",
                   "Esta imagem não pode ser usada. PNG, JPG ou BMP, até 4096 x 4096."),
                 false);
            return;
        }
        settings.wallpaper = kept;
        settings.save();
        say(L("Wallpaper set.", "Papel de parede definido."));
    }

    static shellplugin::Places pluginPlaces()
    {
        return {platform::mainRoot(), platform::systemRoot(),
                platform::asset(std::string("plugin/") + shellplugin::FileName)};
    }

    // The old way (0.3.x) was the AutoBoot plugin's boot.cfg; with our own
    // plugin, that would open EXP VITA twice, so it is put back as it was.
    void retireAutoboot()
    {
        const std::string ux0 = platform::mainRoot();
        if (autoboot::status(ux0, platform::systemRoot()).bootsTitleId == "EXPV00001") {
            std::string error;
            autoboot::disable(ux0, platform::dataFolder() + "/autoboot_previous.txt", error);
        }
    }

    std::string pluginError(const std::string &code)
    {
        if (code == "noconfig")
            return L("This Vita has no tai/config.txt, so plugins are not set up here.",
                     "Este Vita não tem tai/config.txt, então plugins não estão configurados aqui.");
        if (code == "odd")
            return L("The config file is not plain text (UTF-16 or stray bytes), so EXP VITA left it "
                     "alone. Nothing was changed.",
                     "O config.txt não é texto comum (UTF-16 ou bytes estranhos), então o EXP VITA não "
                     "mexeu nele. Nada foi alterado.");
        if (code == "bundled")
            return L("This EXP VITA package has no plugin inside.",
                     "Este pacote do EXP VITA não tem o plugin dentro.");
        if (code.rfind("stranded:", 0) == 0)
            return L("The config could not be put back. It is safe as ", "Não deu para devolver o config. Ele está a salvo como ") +
                   code.substr(9) +
                   L(": rename it to config.txt in VitaShell before restarting.",
                     ": renomeie para config.txt no VitaShell antes de reiniciar.");
        return L("The config file could not be changed, so nothing was changed.",
                 "Não deu para alterar o config.txt, então nada foi alterado.");
    }

    void togglePlugin()
    {
        pluginState = shellplugin::state(pluginPlaces());
        if (pluginState.listed) {
            ask(L("Stop opening EXP VITA at power-on?", "Parar de abrir o EXP VITA ao ligar?"),
                L("The plugin line comes out of ", "A linha do plugin sai do ") + pluginState.config +
                    L(". Games will end on LiveArea again. Restart the Vita afterwards.",
                      ". Os jogos voltam a terminar na LiveArea. Reinicie o Vita depois."),
                {L("Turn off", "Desligar"), L("Cancel", "Cancelar")},
                [this](int choice) {
                    if (choice != 0) return;
                    std::string error;
                    if (!shellplugin::remove(pluginPlaces(), error)) {
                        tell(L("Open when the Vita starts", "Abrir ao ligar o Vita"), pluginError(error), false);
                    } else {
                        tell(L("Restart the Vita", "Reinicie o Vita"),
                             L("Turned off. It takes effect when the Vita restarts.",
                               "Desligado. Vale a partir da próxima vez que o Vita ligar."),
                             true);
                    }
                    pluginState = shellplugin::state(pluginPlaces());
                });
            return;
        }
        if (pluginState.config.empty() || pluginState.odd || !pluginState.bundled) {
            tell(L("Open when the Vita starts", "Abrir ao ligar o Vita"),
                 pluginError(pluginState.config.empty() ? "noconfig" : pluginState.odd ? "odd" : "bundled"),
                 false);
            return;
        }
        ask(L("Open EXP VITA when the Vita starts?", "Abrir o EXP VITA ao ligar o Vita?"),
            L("EXP VITA puts its small plugin (expvita_ps.suprx) in ur0:tai and adds one line under "
              "*main in ",
              "O EXP VITA coloca o plugin dele (expvita_ps.suprx) em ur0:tai e acrescenta uma linha "
              "sob *main em ") +
                pluginState.config +
                L(". The original is kept as config.txt.before-expvita.\n\nThen the Vita starts in EXP "
                  "VITA, and a game started here comes back here when it ends.\n\nIf the Vita ever "
                  "starts badly, hold L while turning it on: that skips every plugin.",
                  ". O original fica guardado como config.txt.before-expvita.\n\nDepois disso o Vita "
                  "liga no EXP VITA, e um jogo aberto daqui volta para cá quando termina.\n\nSe o Vita "
                  "algum dia ligar com problema, segure L ao ligar: isso pula todos os plugins."),
            {L("Turn on", "Ligar"), L("Cancel", "Cancelar")},
            [this](int choice) {
                if (choice != 0) return;
                std::string error;
                if (!shellplugin::install(pluginPlaces(), error)) {
                    tell(L("Open when the Vita starts", "Abrir ao ligar o Vita"), pluginError(error), false);
                } else {
                    retireAutoboot();
                    fs::removeFile(platform::dataFolder() + "/boot.off");
                    tell(L("Restart the Vita", "Reinicie o Vita"),
                         L("Done. Restart the Vita for the plugin to load.",
                           "Pronto. Reinicie o Vita para o plugin carregar."),
                         true);
                }
                pluginState = shellplugin::state(pluginPlaces());
            });
    }

    // ------------------------------------------------------------ games

    static void *libraryLoop(void *self)
    {
        State &state = *static_cast<State *>(self);
        std::vector<library::System> list;
        try {
            library::Places places{platform::mainRoot(), platform::systemRoot(), "EXPV00001", {}};
            places.pspemu.push_back(platform::mainRoot() + "/pspemu");
            // A second memory card (SD2Vita in the game-card slot, or the
            // Sony card next to an SD2Vita) can hold Adrenaline games too.
            for (const std::string &other : {std::string("uma0:"), std::string("imc0:")}) {
                if (other != platform::mainRoot() && fs::directoryExists(other + "/pspemu")) {
                    places.pspemu.push_back(other + "/pspemu");
                }
            }
            list = library::scan(places, &state.libraryStop);
        } catch (...) {
        }
        std::lock_guard<std::mutex> lock(state.libraryMutex);
        state.libraryResult.swap(list);
        state.libraryReady = true;
        return nullptr;
    }

    void scanLibrary()
    {
        if (libraryScanning) {
            return;
        }
        if (libraryThreadStarted) {
            pthread_join(libraryThread, nullptr);
            libraryThreadStarted = false;
        }
        libraryScanning = true;
        libraryReady = false;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, 512 * 1024);
        libraryThreadStarted =
            pthread_create(&libraryThread, &attributes, libraryLoop, this) == 0;
        pthread_attr_destroy(&attributes);
        if (!libraryThreadStarted) {
            libraryScanning = false;
        }
    }

    void takeLibrary()
    {
        if (!libraryScanning) {
            return;
        }
        std::lock_guard<std::mutex> lock(libraryMutex);
        if (!libraryReady) {
            return;
        }
        const std::string keep = systemFocus < static_cast<int>(systems.size())
                                     ? systems[systemFocus].id
                                     : "";
        systems.swap(libraryResult);
        libraryResult.clear();
        libraryScanning = false;
        libraryScanned = true;
        systemFocus = 0;
        for (size_t i = 0; i < systems.size(); ++i) {
            if (systems[i].id == keep) systemFocus = static_cast<int>(i);
        }
        gameByKey.clear();
        for (int s = 0; s < static_cast<int>(systems.size()); ++s) {
            for (int i = 0; i < static_cast<int>(systems[s].games.size()); ++i) {
                gameByKey[library::keyOf(systems[s], systems[s].games[i])] = {s, i};
            }
        }
        gameViewDirty = true;
        // The details screen points into the old list: find its game again.
        if (screen == Screen::GameInfo) {
            const auto found = gameByKey.find(detail.key);
            if (found != gameByKey.end()) {
                detailRef = found->second;
                loadDetail();
            } else {
                screen = detailFrom;
            }
        }
    }

    static constexpr int GameColumns = 5;

    void launchGame(const library::System &system, const library::Game &game)
    {
        if (system.kind == library::Kind::RetroArch &&
            !platform::appInstalled(library::RetroArchTitleId)) {
            tell(L("RetroArch is not installed", "O RetroArch não está instalado"),
                 L("Games of this system open in RetroArch (RETROVITA). Install it and "
                   "try again.",
                   "Os jogos deste sistema abrem no RetroArch (RETROVITA). Instale e "
                   "tente de novo."),
                 false);
            return;
        }
        if (system.kind == library::Kind::RetroArch && game.path.find('&') != std::string::npos) {
            // RetroArch cuts the game's path at the first "&".
            tell(game.title,
                 L("RetroArch cannot open a file whose name has \"&\". Rename it (in Files, "
                   "\u25b3 \u2192 Rename) without that character, then try again.",
                   "O RetroArch não abre arquivos com \"&\" no nome. Renomeie (em Arquivos, "
                   "\u25b3 \u2192 Renomear) sem esse caractere e tente de novo."),
                 false);
            return;
        }
        std::string error;
        std::string uri = library::launchUri(system, game);
        if (system.kind == library::Kind::Psp) {
            // RetroFlow's launcher boots this very game. Without it,
            // Adrenaline opens and the game is picked there: Adrenaline
            // takes no game to start from another app.
            if (!psp::writeLauncherBoot(platform::mainRoot(), game.path, error)) {
                if (!platform::appInstalled(library::AdrenalineTitleId)) {
                    tell(L("Adrenaline is not installed", "O Adrenaline não está instalado"),
                         L("PSP and PS1 games open in Adrenaline. Install it and try again.",
                           "Jogos de PSP e PS1 abrem no Adrenaline. Instale e tente de novo."),
                         false);
                    return;
                }
                uri = std::string("psgm:play?titleid=") + library::AdrenalineTitleId;
                if (!settings.toldAdrenalinePick) {
                    settings.toldAdrenalinePick = true;
                    settings.save();
                    ask(L("Pick the game in Adrenaline", "Escolha o jogo no Adrenaline"),
                        L("To start a PSP game directly, EXP VITA uses RetroFlow's Adrenaline "
                          "launcher, which is not installed here. Adrenaline opens instead: "
                          "choose the game in its menu.",
                          "Para abrir um jogo de PSP direto, o EXP VITA usa o lançador do "
                          "Adrenaline do RetroFlow, que não está instalado aqui. O Adrenaline "
                          "abre e você escolhe o jogo no menu dele."),
                        {L("Open Adrenaline", "Abrir o Adrenaline"), L("Cancel", "Cancelar")},
                        [this, system, game](int choice) {
                            if (choice == 0) launchGame(system, game);
                        });
                    return;
                }
                error.clear();
            }
        }
        book.played(library::keyOf(system, game), static_cast<int64_t>(std::time(nullptr)));
        // For the shell plugin: this game was started from EXP VITA, so its
        // end brings EXP VITA back.
        fs::makeDirectories(platform::dataFolder());
        fs::writeFile(platform::dataFolder() + "/launch.flag", "1");
        if (!platform::launchUri(uri, error)) {
            fs::removeFile(platform::dataFolder() + "/launch.flag");
            tell(game.title, L("It could not be opened. ", "Não deu para abrir. ") + error, false);
            return;
        }
        // The game takes over: EXP VITA steps aside, as RetroFlow does.
        quit = true;
    }

    void downloadCovers(const std::vector<library::System> &which)
    {
        const auto wanted = covers::missing(which);
        if (wanted.empty()) {
            say(L("Every game here already has its cover.",
                  "Todos os jogos daqui já têm capa."));
            return;
        }
        auto summary = std::make_shared<covers::Summary>();
        const std::string caFile = service.caFile();
        run(L("Downloading covers", "Baixando capas"),
            [wanted, caFile, summary](Job &job) {
                *summary = covers::download(
                    wanted, caFile, job.cancel,
                    [&job](size_t done, size_t total, const std::string &title) {
                        // The Vita would sleep in the middle of a long list.
                        platform::keepAwake();
                        job.progress(done, total,
                                     title.empty() ? "" : std::to_string(done + 1) + "/" +
                                                              std::to_string(total) + "  " +
                                                              title);
                    });
                job.ok = !summary->offline;
            },
            [this, summary](Job &job) {
                const covers::Summary &r = *summary;
                if (r.saved == 0 && (r.offline || (r.failed > 0 && r.notFound == 0))) {
                    tell(L("No connection", "Sem conexão"),
                         L("GitHub could not be reached. Check the Wi-Fi and try again. (",
                           "Não deu para acessar o GitHub. Confira o Wi-Fi e tente de novo. (") +
                             r.lastError + ")",
                         false);
                } else {
                    std::string text = std::to_string(r.saved) +
                                       L(" cover(s) downloaded", " capa(s) baixada(s)");
                    if (r.notFound > 0) {
                        text += ", " + std::to_string(r.notFound) +
                                L(" not found online", " não encontrada(s) online");
                    }
                    if (r.failed > 0) {
                        text += ", " + std::to_string(r.failed) + L(" failed", " com erro");
                    }
                    if (job.cancel) {
                        text += L(" (stopped)", " (interrompido)");
                    }
                    say(text + ".", r.saved > 0);
                }
                scanLibrary();
            });
    }

    // ------------------------------------------------------------ games tabs
    //
    // Recent, Favorites, the person's collections, then PS Vita, PSP, PS1,
    // Ports, Retro and Homebrew (each only when it has games). A port is a
    // homebrew the catalogs call a port.

    struct GamesTab {
        std::string key, label;
    };

    bool isPort(const library::Game &game) const
    {
        return !game.titleId.empty() && portIds.count(game.titleId) != 0;
    }

    std::vector<GamesTab> gamesTabs() const
    {
        std::vector<GamesTab> tabs{{"recent", L("Recent", "Recentes")}, {"fav", L("Favorites", "Favoritos")}};
        for (const std::string &name : book.names()) tabs.push_back({"c:" + name, name});
        bool vita = false, psp = false, ps1 = false, retro = false, ports = false, homebrew = false;
        for (const library::System &system : systems) {
            if (system.id == "PSVITA") vita = true;
            if (system.id == "PSP") psp = true;
            if (system.id == "PS1_ADRENALINE") ps1 = true;
            if (system.kind == library::Kind::RetroArch) retro = true;
            if (system.id == "HOMEBREW") {
                for (const library::Game &game : system.games) (isPort(game) ? ports : homebrew) = true;
            }
        }
        if (vita) tabs.push_back({"vita", "PS Vita"});
        if (psp) tabs.push_back({"psp", "PSP"});
        if (ps1) tabs.push_back({"ps1", "PS1"});
        if (ports) tabs.push_back({"ports", "Ports"});
        if (retro) tabs.push_back({"retro", L("Retro", "Retrô")});
        if (homebrew) tabs.push_back({"homebrew", "Homebrew"});
        return tabs;
    }

    int gamesTabIndex(const std::vector<GamesTab> &tabs) const
    {
        for (size_t i = 0; i < tabs.size(); ++i) {
            if (tabs[i].key == gamesTabKey) return static_cast<int>(i);
        }
        return 0;
    }

    void rebuildGameView()
    {
        gameViewDirty = false;
        gameView.clear();
        retroSystems.clear();
        auto addKeys = [this](const std::vector<std::string> &keys) {
            for (const std::string &key : keys) {
                const auto found = gameByKey.find(key);
                if (found != gameByKey.end()) gameView.push_back(found->second);
            }
        };
        const std::string &key = gamesTabKey;
        if (key == "recent") {
            addKeys(book.recent());
        } else if (key == "fav") {
            addKeys(book.keys(collections::Favorites));
        } else if (key.compare(0, 2, "c:") == 0) {
            addKeys(book.keys(key.substr(2)));
        } else {
            for (int s = 0; s < static_cast<int>(systems.size()); ++s) {
                const library::System &system = systems[s];
                bool take = false;
                if (key == "vita") take = system.id == "PSVITA";
                if (key == "psp") take = system.id == "PSP";
                if (key == "ps1") take = system.id == "PS1_ADRENALINE";
                if (key == "retro" && system.kind == library::Kind::RetroArch) {
                    retroSystems.push_back(s);
                    take = retroFilter == 0 || static_cast<int>(retroSystems.size()) == retroFilter;
                }
                if ((key == "ports" || key == "homebrew") && system.id == "HOMEBREW") {
                    for (int i = 0; i < static_cast<int>(system.games.size()); ++i) {
                        if (isPort(system.games[i]) == (key == "ports")) gameView.push_back({s, i});
                    }
                    continue;
                }
                if (!take) continue;
                for (int i = 0; i < static_cast<int>(system.games.size()); ++i) gameView.push_back({s, i});
            }
        }
        gameFocus = std::max(0, std::min(gameFocus, static_cast<int>(gameView.size()) - 1));
    }

    void chooseGamesTab(const std::string &key)
    {
        if (gamesTabKey == key) return;
        gamesTabKey = key;
        gameFocus = 0;
        gameScroll = 0;
        retroFilter = 0;
        gameViewDirty = true;
    }

    // Where a game's saves are, for the details screen.
    static std::string pspemuOf(const std::string &path)
    {
        const size_t at = path.find("/pspemu/");
        return at == std::string::npos ? platform::mainRoot() + "/pspemu" : path.substr(0, at + 7);
    }

    void gamesInput()
    {
        takeLibrary();
        if (pressed(backButton())) {
            screen = Screen::Home;
            return;
        }
        const std::vector<GamesTab> tabs = gamesTabs();
        const int tab = gamesTabIndex(tabs);
        if (gamesTabKey != tabs[tab].key) chooseGamesTab(tabs[tab].key);
        const int tabCount = static_cast<int>(tabs.size());
        if (pressed(Button::L)) chooseGamesTab(tabs[(tab + tabCount - 1) % tabCount].key);
        if (pressed(Button::R)) chooseGamesTab(tabs[(tab + 1) % tabCount].key);
        if (gameViewDirty) rebuildGameView();
        const int count = static_cast<int>(gameView.size());
        if (count > 0) {
            if (repeated(Button::Left) && gameFocus % GameColumns > 0) --gameFocus;
            if (repeated(Button::Right) && gameFocus % GameColumns < GameColumns - 1 && gameFocus < count - 1)
                ++gameFocus;
            if (repeated(Button::Up) && gameFocus >= GameColumns) gameFocus -= GameColumns;
            if (repeated(Button::Down) && gameFocus / GameColumns < (count - 1) / GameColumns)
                gameFocus = std::min(count - 1, gameFocus + GameColumns);
        }
        if (count > 0 && pressed(confirmButton())) {
            const GameRef ref = gameView[gameFocus];
            launchGame(systems[ref.system], systems[ref.system].games[ref.game]);
            return;
        }
        if (count > 0 && pressed(Button::Triangle)) {
            openDetails(gameView[gameFocus], Screen::Games);
            return;
        }
        if (pressed(Button::Square) && gamesTabKey == "retro" && retroSystems.size() > 1) {
            retroFilter = (retroFilter + 1) % (static_cast<int>(retroSystems.size()) + 1);
            gameFocus = 0;
            gameScroll = 0;
            gameViewDirty = true;
        }
        if (pressed(Button::Start)) {
            std::vector<MenuItem> items;
            if (count > 0) {
                const GameRef ref = gameView[gameFocus];
                const library::System &system = systems[ref.system];
                const library::Game game = system.games[ref.game];
                if (!game.coverUrl.empty() && !fileops::exists(game.coverFile)) {
                    const library::System one{system.id, "", "", "", system.kind, {game}};
                    items.push_back({L("Download this cover", "Baixar a capa deste jogo"), "image", true,
                                     [this, one] { downloadCovers({one}); }});
                }
            }
            items.push_back({L("Get covers: all games", "Baixar capas de todos os jogos"), "download",
                             !systems.empty(), [this] { downloadCovers(systems); }});
            items.push_back({L("New collection…", "Nova coleção…"), "list-plus", true, [this] { newCollection(""); }});
            if (gamesTabKey.compare(0, 2, "c:") == 0) {
                const std::string name = gamesTabKey.substr(2);
                items.push_back({std::string(L("Delete the collection ", "Apagar a coleção ")) + "“" + name + "”",
                                 "trash", true, [this, name] {
                                     ask(L("Delete the collection?", "Apagar a coleção?"),
                                         std::string("“") + name + "”. " +
                                             L("The games stay installed.", "Os jogos continuam instalados."),
                                         {L("Delete", "Apagar"), L("Cancel", "Cancelar")},
                                         [this, name](int choice) {
                                             if (choice != 0) return;
                                             book.remove(name);
                                             chooseGamesTab("fav");
                                         },
                                         "trash", pal::Bad);
                                 }});
            }
            items.push_back({L("Search again", "Procurar de novo"), "refresh-cw", true, [this] { scanLibrary(); }});
            openMenu(L("Games", "Jogos"), items);
        }
    }

    // Asks for a name; a game key, when given, goes into the new collection.
    void newCollection(const std::string &gameKey)
    {
        type(L("Name of the collection", "Nome da coleção"), "", platform::Keyboard::Text,
             [this, gameKey](const std::string &text) {
                 std::string name = text;
                 while (!name.empty() && name.back() == ' ') name.pop_back();
                 if (!book.create(name)) {
                     say(L("That name cannot be used (empty or taken).",
                           "Esse nome não serve (vazio ou já usado)."),
                         false);
                     return;
                 }
                 if (!gameKey.empty()) book.toggle(name, gameKey);
                 gameViewDirty = true;
                 say(std::string(L("Collection created: ", "Coleção criada: ")) + name);
             });
    }

    void drawGames()
    {
        takeLibrary();
        if (systems.empty()) {
            drawTopBar(L("Games", "Jogos"));
            if (libraryScanning || !libraryScanned) {
                g.text(L("Looking for games…", "Procurando jogos…"), 44, 120, Body, pal::Muted);
            } else {
                g.icon("gamepad-2", 44, 120, 48, pal::Faint);
                g.paragraph(L("No games found. Put ROMs in ux0:data/RetroFlow/ROMS/<system> "
                              "(the same folders RetroFlow uses) and press START to look again.",
                              "Nenhum jogo encontrado. Coloque ROMs em "
                              "ux0:data/RetroFlow/ROMS/<sistema> (as mesmas pastas do "
                              "RetroFlow) e aperte START para procurar de novo."),
                            110, 124, Body, pal::Muted, 760, 4);
            }
            drawHints({{Button::Start, L("Options", "Opções")}, {backButton(), L("Back", "Voltar")}});
            return;
        }
        const std::vector<GamesTab> tabs = gamesTabs();
        const int tab = gamesTabIndex(tabs);
        if (gamesTabKey != tabs[tab].key) chooseGamesTab(tabs[tab].key);
        if (gameViewDirty) rebuildGameView();
        {
            const size_t n = gameView.size();
            std::string title = std::string(L("Games", "Jogos")) + "  ·  " + std::to_string(n) +
                                (n == 1 ? L(" game", " jogo") : L(" games", " jogos"));
            if (gamesTabKey == "retro" && retroFilter > 0 && retroFilter <= static_cast<int>(retroSystems.size())) {
                title += "  ·  " + systems[retroSystems[retroFilter - 1]].label;
            }
            drawTopBar(title);
        }
        // The tabs, as a row of pills: L and R move between them.
        float pillsWidth = 0;
        std::vector<float> widths;
        for (const GamesTab &t : tabs) {
            widths.push_back(g.textWidth(t.label, BodyStrong) + 36);
            pillsWidth += widths.back() + 10;
        }
        float focusX = 0;
        for (int i = 0; i < tab; ++i) focusX += widths[i] + 10;
        const float railW = 840;
        const float wanted = std::max(0.0f, std::min(focusX + widths[tab] / 2 - railW / 2, pillsWidth - railW));
        systemScroll = approach(systemScroll, wanted, dt);
        SDL_Rect clip{60, 60, static_cast<int>(railW), 50};
        SDL_RenderSetClipRect(g.renderer(), &clip);
        float px = 60 - systemScroll;
        for (size_t i = 0; i < tabs.size(); ++i) {
            const bool focused = static_cast<int>(i) == tab;
            g.round(px, 66, widths[i], 38, 19, focused ? rgb(255, 255, 255) : rgb(255, 255, 255, 26));
            g.text(tabs[i].label, px + widths[i] / 2, 74, BodyStrong, focused ? rgb(10, 20, 40) : pal::Muted,
                   Align::Center);
            const float left = std::max(px, 60.0f), right = std::min(px + widths[i], 60 + railW);
            if (right > left) {
                const std::string key = tabs[i].key;
                hit(left, 62, right - left, 46, [this, key] { chooseGamesTab(key); });
            }
            px += widths[i] + 10;
        }
        SDL_RenderSetClipRect(g.renderer(), nullptr);
        drawGlyph(Button::L, 26, 74);
        drawGlyph(Button::R, 912, 74);
        hit(10, 60, 50, 50, [this] { inject(Button::L); });
        hit(900, 60, 60, 50, [this] { inject(Button::R); });

        const int count = static_cast<int>(gameView.size());
        if (count == 0) {
            const char *en = "Nothing here yet.", *pt = "Nada aqui ainda.";
            if (gamesTabKey == "recent") {
                en = "Games you open from EXP VITA show up here, the last one first.";
                pt = "Os jogos que você abrir pelo EXP VITA aparecem aqui, o último primeiro.";
            } else if (gamesTabKey == "fav" || gamesTabKey.compare(0, 2, "c:") == 0) {
                en = "Empty. On a game, press △ (details) → Collections to add it.";
                pt = "Vazia. Num jogo, aperte △ (detalhes) → Coleções para adicionar.";
            }
            g.icon(gamesTabKey == "fav" ? "star" : gamesTabKey == "recent" ? "clock" : "layout-grid", 44, 140,
                   40, pal::Faint);
            g.paragraph(L(en, pt), 100, 146, Body, pal::Muted, 760, 3);
        }

        // The covers.
        const float top = 122, bottom = 500, tile = 140, gapX = 34, rowH = 184;
        const float left = (960 - (GameColumns * tile + (GameColumns - 1) * gapX)) / 2;
        const int focusRow = gameFocus / GameColumns;
        const float wantedScroll = std::max(
            0.0f, std::min(focusRow * rowH - (bottom - top - rowH) / 2,
                           ((count - 1) / GameColumns + 1) * rowH - (bottom - top)));
        gameScroll = approach(gameScroll, std::max(0.0f, wantedScroll), dt);
        SDL_Rect area{0, static_cast<int>(top) - 10, 960, static_cast<int>(bottom - top) + 20};
        SDL_RenderSetClipRect(g.renderer(), &area);
        const int firstRow = std::max(0, static_cast<int>(gameScroll / rowH) - 1);
        const int lastRow = firstRow + static_cast<int>((bottom - top) / rowH) + 3;
        for (int i = firstRow * GameColumns; i < std::min(count, lastRow * GameColumns); ++i) {
            const GameRef ref = gameView[i];
            const library::System &system = systems[ref.system];
            const library::Game &game = system.games[ref.game];
            const float x = left + (i % GameColumns) * (tile + gapX);
            const float y = top + 6 + (i / GameColumns) * rowH - gameScroll;
            const bool focused = i == gameFocus;
            {
                // Touch: the first touch picks the game, a second one plays it
                // (opening a game closes EXP VITA, so never by accident).
                const float top2 = std::max(y, top - 10), bottom2 = std::min(y + tile + 34, bottom + 10);
                if (bottom2 > top2) {
                    hit(x, top2, tile, bottom2 - top2, [this, i] {
                        if (gameFocus == i) inject(confirmButton());
                        else gameFocus = i;
                    });
                }
            }
            if (focused) g.glow(x, y, tile, tile, 16, pal::Accent, 14);
            g.round(x, y, tile, tile, 16, rgb(255, 255, 255, focused ? 40 : 18));
            drawCover(game, system.kind, x, y, tile, game.cover.empty());
            if (focused) g.outline(x, y, tile, tile, 16, 3, rgb(255, 255, 255, 240));
            g.text(game.title, x + tile / 2, y + tile + 10, focused ? BodyStrong : Small,
                   focused ? pal::Text : pal::Muted, Align::Center, static_cast<int>(tile + gapX));
        }
        SDL_RenderSetClipRect(g.renderer(), nullptr);

        std::vector<Hint> hints;
        if (count > 0) {
            hints.push_back({confirmButton(), L("Play", "Jogar")});
            hints.push_back({Button::Triangle, L("Details", "Detalhes")});
        }
        if (gamesTabKey == "retro" && retroSystems.size() > 1) {
            hints.push_back({Button::Square, L("System", "Sistema")});
        }
        hints.push_back({Button::Start, L("Options", "Opções")});
        hints.push_back({backButton(), L("Back", "Voltar")});
        drawHints(hints);
    }

    // ------------------------------------------------------------ game details
    //
    // △ on a game: About (play, what it needs), Performance (VitaGrafix,
    // PSVshell), Saves (copies kept by EXP VITA, Apollo) and Collections.

    struct Detail {
        library::System system; // without its games
        library::Game game;
        std::string key;
        bool vitaApp = false; // installed on the Vita (has a title ID of its own)
        bool hasEntry = false;
        catalog::Entry entry;
        std::vector<requirements::Item> needs;
        // VitaGrafix: 0 not for this game, 1 not installed, 2 game not in its list, 3 ready
        int vgState = 0;
        bool vgEnabled = false;
        vitagrafix::Support vgSupport;
        vitagrafix::Settings vgSettings;
        // PSVshell: 0 not for this game, 1 not installed, 2 a profile of another version, 3 ready
        int shellState = 0;
        psvshell::Profile profile;
        // Saves
        bool savesSupported = false;
        std::string saveId, saveRoot;
        std::vector<std::string> saveFolders;
        std::vector<saves::Copy> copies;
    };

    Detail detail;

    struct DetailRow {
        std::string icon, label, value;
        Color valueColor = pal::Muted;
        int status = 0; // 1 there, -1 missing: the icon and label are lit
        bool header = false;
        std::function<void()> confirm, left, right;
        bool selectable() const { return !header && (confirm || left || right); }
    };

    static std::string vitaGrafixFolder() { return platform::mainRoot() + "/data/VitaGrafix"; }
    static std::string psvshellFolder() { return platform::systemRoot() + "/data/PSVshell"; }
    static std::string savesFolder() { return platform::dataFolder() + "/saves"; }
    static constexpr const char *ApolloTitleId = "NP0APOLLO";

    // "ux0:data/x" as a path this program can open (a folder on a PC).
    static std::string realPath(const std::string &path)
    {
        if (path.compare(0, 4, "ux0:") == 0) {
            std::string rest = path.substr(4);
            while (!rest.empty() && rest[0] == '/') rest.erase(0, 1);
            return platform::mainRoot() + "/" + rest;
        }
        return path;
    }

    void openDetails(const GameRef &ref, Screen from)
    {
        if (ref.system < 0 || ref.system >= static_cast<int>(systems.size())) return;
        detailRef = ref;
        detailFrom = from;
        detailTab = 0;
        detailFocus = 0;
        detailScroll = 0;
        loadDetail();
        screen = Screen::GameInfo;
    }

    void loadDetail()
    {
        Detail d;
        const library::System &system = systems[detailRef.system];
        d.system = library::System{system.id, system.label, system.folder, system.core, system.kind, {}};
        d.game = system.games[detailRef.game];
        d.key = library::keyOf(system, d.game);
        d.vitaApp = system.kind == library::Kind::Vita || system.kind == library::Kind::Homebrew;
        if (d.vitaApp) {
            for (const catalog::Entry &e : storeVita) {
                if (!e.titleId.empty() && e.titleId == d.game.titleId) {
                    d.entry = e;
                    d.hasEntry = true;
                    break;
                }
            }
        }
        std::string config;
        const std::string configPath = requirements::activeConfig(platform::mainRoot(), platform::systemRoot());
        if (!configPath.empty()) fs::readFile(configPath, config);
        const std::set<std::string> plugins = requirements::enabledPlugins(config);
        if (d.hasEntry && !d.entry.requirements.empty()) {
            d.needs = requirements::check(d.entry.requirements, plugins, platform::systemRoot(),
                                          [](const std::string &path) { return fileops::exists(realPath(path)); });
        }
        if (d.vitaApp) {
            // VitaGrafix: its list of games is read once.
            const std::string patchlist = vitaGrafixFolder() + "/patchlist.txt";
            if (!vgListRead && fs::fileExists(patchlist)) {
                std::string text;
                fs::readFile(patchlist, text);
                vgList = vitagrafix::parsePatchlist(text);
                vgListRead = true;
            }
            if (!fs::fileExists(patchlist)) {
                d.vgState = 1;
            } else {
                const auto found = vgList.find(d.game.titleId);
                d.vgState = found == vgList.end() ? 2 : 3;
                if (found != vgList.end()) d.vgSupport = found->second;
                d.vgEnabled = plugins.count("vitagrafix.suprx") != 0;
                std::string text;
                fs::readFile(vitaGrafixFolder() + "/config.txt", text);
                d.vgSettings = vitagrafix::read(text, d.game.titleId);
            }
            // PSVshell
            if (plugins.count("psvshell.skprx") == 0 && !fs::directoryExists(psvshellFolder())) {
                d.shellState = 1;
            } else {
                std::string bytes;
                const std::string file = psvshellFolder() + "/profiles/" + d.game.titleId;
                d.shellState = 3;
                if (fs::readFile(file, bytes) && !psvshell::decode(bytes, d.profile)) d.shellState = 2;
            }
            d.savesSupported = true;
            d.saveId = d.game.titleId;
            d.saveRoot = platform::mainRoot() + "/user/00/savedata";
        } else if (system.kind == library::Kind::Psp && !d.game.titleId.empty()) {
            d.savesSupported = true;
            d.saveId = d.game.titleId;
            d.saveRoot = pspemuOf(d.game.path) + "/PSP/SAVEDATA";
        }
        if (d.savesSupported) {
            d.saveFolders = saves::folders(d.saveRoot, d.saveId, system.kind == library::Kind::Psp);
            d.copies = saves::copies(savesFolder(), d.saveId);
        }
        detail = d;
    }

    static const char *detailTabName(int tab)
    {
        switch (tab) {
        case 0: return L("About", "Sobre");
        case 1: return L("Performance", "Desempenho");
        case 2: return "Saves";
        default: return L("Collections", "Coleções");
        }
    }
    static constexpr int DetailTabs = 4;

    // Picks the value after (step 1) or before (-1) current in a list.
    static std::string cycle(const std::vector<std::string> &list, const std::string &current, int step)
    {
        int at = -1;
        for (size_t i = 0; i < list.size(); ++i) {
            if (list[i] == current) at = static_cast<int>(i);
        }
        if (at < 0) return list[0];
        const int n = static_cast<int>(list.size());
        return list[((at + step) % n + n) % n];
    }

    void saveVitaGrafix(const vitagrafix::Settings &settings)
    {
        const std::string path = vitaGrafixFolder() + "/config.txt";
        std::string text;
        fs::readFile(path, text);
        if (!fs::writeFile(path, vitagrafix::write(text, detail.game.titleId, settings, detail.vgSupport))) {
            say(L("Could not save VitaGrafix's settings.", "Não deu para salvar os ajustes do VitaGrafix."), false);
            return;
        }
        detail.vgSettings = settings;
        say(L("Saved. It counts the next time the game opens.", "Salvo. Vale na próxima vez que o jogo abrir."));
    }

    void savePsvshell(const psvshell::Profile &profile)
    {
        const std::string folder = psvshellFolder() + "/profiles";
        const std::string file = folder + "/" + detail.game.titleId;
        bool any = false;
        for (int mhz : profile.mhz) any = any || mhz > 0;
        bool ok = true;
        if (!any) {
            if (fs::fileExists(file)) ok = fs::removeFile(file);
        } else {
            fs::makeDirectories(folder);
            ok = fs::writeFile(file, psvshell::encode(profile));
        }
        if (!ok) {
            say(L("Could not save the PSVshell profile.", "Não deu para salvar o perfil do PSVshell."), false);
            return;
        }
        detail.profile = profile;
        say(L("Saved. It counts the next time the game opens.", "Salvo. Vale na próxima vez que o jogo abrir."));
    }

    void backupSaves()
    {
        const std::vector<std::string> folders = detail.saveFolders;
        const std::string id = detail.saveId;
        const std::string stamp = saves::stamp(static_cast<int64_t>(std::time(nullptr)) + platform::utcOffsetSeconds());
        run(L("Copying the saves", "Copiando os saves"),
            [folders, id, stamp](Job &job) {
                FileProgress observer(job);
                const auto result = saves::backup(folders, savesFolder(), id, stamp, observer);
                job.ok = result.status == fileops::Status::Ok;
                job.message = result.status == fileops::Status::Cancelled ? L("Stopped.", "Interrompido.") : result.message;
            },
            [this](Job &job) {
                loadDetail();
                if (job.ok) say(L("Copy made.", "Cópia feita."));
                else tell(L("No copy made", "Cópia não feita"), job.message, false);
            });
    }

    void copyOptions(const saves::Copy &copy)
    {
        ask(copy.name,
            std::string(L("Put this copy back? The game's current save is replaced by it. Close the game first.",
                          "Voltar esta cópia? O save atual do jogo é trocado por ela. Feche o jogo antes.")) +
                (detail.vitaApp ? L("\n\nA Vita save only works on this console and account.",
                                    "\n\nSave de Vita só funciona neste console e nesta conta.")
                                : ""),
            {L("Restore", "Restaurar"), L("Delete the copy", "Apagar a cópia"), L("Cancel", "Cancelar")},
            [this, copy](int choice) {
                if (choice == 0) {
                    const std::string root = detail.saveRoot;
                    run(L("Restoring the save", "Restaurando o save"),
                        [copy, root](Job &job) {
                            FileProgress observer(job);
                            const auto result = saves::restore(copy, root, observer);
                            job.ok = result.status == fileops::Status::Ok;
                            job.message = result.message;
                        },
                        [this](Job &job) {
                            loadDetail();
                            if (job.ok) say(L("Save restored.", "Save restaurado."));
                            else tell(L("Not restored", "Não restaurado"), job.message, false);
                        });
                } else if (choice == 1) {
                    run(L("Deleting the copy", "Apagando a cópia"),
                        [copy](Job &job) {
                            FileProgress observer(job);
                            uint64_t done = 0;
                            job.ok = fileops::remove(copy.path, observer, done, 0).status == fileops::Status::Ok;
                        },
                        [this](Job &) { loadDetail(); });
                }
            },
            "save");
    }

    std::vector<DetailRow> detailRows()
    {
        std::vector<DetailRow> rows;
        const Detail &d = detail;
        auto header = [&rows](const std::string &label) {
            DetailRow row;
            row.header = true;
            row.label = label;
            rows.push_back(row);
        };
        auto info = [&rows](const std::string &icon, const std::string &label, const std::string &value = "",
                            Color color = pal::Muted, std::function<void()> confirm = nullptr, int status = 0) {
            DetailRow row;
            row.status = status;
            row.icon = icon;
            row.label = label;
            row.value = value;
            row.valueColor = color;
            row.confirm = std::move(confirm);
            rows.push_back(row);
        };
        if (detailTab == 0) {
            const library::System system = d.system;
            const library::Game game = d.game;
            info("play", L("Play", "Jogar"), "", pal::Muted, [this, system, game] { launchGame(system, game); });
            const std::string where = !game.path.empty() ? game.path
                                      : d.vitaApp         ? platform::mainRoot() + "/app/" + game.titleId
                                                          : "";
            if (!where.empty() && fileops::exists(where)) {
                info("folder-open", L("Show in Files", "Mostrar em Arquivos"), "", pal::Muted, [this, where] {
                    screen = Screen::Files;
                    parts = platform::partitions();
                    cwd = parentOf(where);
                    reload(baseName(where));
                    fileScroll = fileFocus * RowHeight;
                });
            }
            if (!game.coverUrl.empty() && !fileops::exists(game.coverFile)) {
                const library::System one{system.id, "", "", "", system.kind, {game}};
                info("image", L("Download the cover", "Baixar a capa"), "", pal::Muted,
                     [this, one] { downloadCovers({one}); });
            }
            if (!d.needs.empty()) {
                header(L("What it needs", "O que ele precisa"));
                bool missingPlugin = false;
                for (const requirements::Item &item : d.needs) {
                    missingPlugin = missingPlugin || (item.plugin && !item.present);
                    info(item.present ? "circle-check" : "circle-x", item.label,
                         item.present ? (item.plugin ? L("Enabled", "Ativo") : L("Found", "Encontrado"))
                                      : (item.plugin ? L("Not enabled", "Não ativo") : L("Missing", "Falta")),
                         item.present ? pal::Good : pal::Bad, nullptr, item.present ? 1 : -1);
                }
                if (missingPlugin) {
                    info("info", L("How to add plugins", "Como instalar plugins"), "", pal::Muted, [this] {
                        tell(L("Plugins", "Plugins"),
                             L("Install them with AutoPlugin II (in the Store) or as their authors explain, "
                               "then restart the Vita. EXP VITA does not edit the kernel section of "
                               "taiHEN's config.",
                               "Instale pelo AutoPlugin II (na Loja) ou como os autores explicam, e reinicie "
                               "o Vita. O EXP VITA não mexe na parte de kernel do config do taiHEN."),
                             true);
                    });
                }
            }
        } else if (detailTab == 1) {
            if (!d.vitaApp) {
                info("info", L("Only for games and apps installed on the Vita.",
                               "Só para jogos e apps instalados no Vita."));
                return rows;
            }
            header(L("VitaGrafix: resolution and frame rate", "VitaGrafix: resolução e FPS"));
            if (d.vgState == 1) {
                info("circle-x", L("VitaGrafix is not installed", "O VitaGrafix não está instalado"));
            } else if (d.vgState == 2) {
                info("info", L("This game is not in VitaGrafix's list", "Este jogo não está na lista do VitaGrafix"));
            } else {
                if (!d.vgEnabled) {
                    info("triangle-exclamation-point", L("The plugin is not enabled in taiHEN's config",
                                                         "O plugin não está ativo no config do taiHEN"),
                         "", pal::Warn);
                }
                auto option = [this, &rows](const std::string &label, const std::vector<std::string> &list,
                                            std::string vitagrafix::Settings::*field) {
                    DetailRow row;
                    row.icon = "gauge";
                    row.label = label;
                    const std::string value = detail.vgSettings.*field;
                    row.value = value.empty() ? L("Game's own", "Do jogo") : value;
                    row.valueColor = value.empty() ? pal::Muted : pal::Accent;
                    auto step = [this, list, field](int by) {
                        vitagrafix::Settings next = detail.vgSettings;
                        next.*field = cycle(list, next.*field, by);
                        saveVitaGrafix(next);
                    };
                    row.left = [step] { step(-1); };
                    row.right = [step] { step(1); };
                    row.confirm = row.right;
                    rows.push_back(row);
                };
                if (d.vgSupport.ib || d.vgSupport.fb)
                    option(L("Resolution", "Resolução"), vitagrafix::resolutions(), &vitagrafix::Settings::resolution);
                if (d.vgSupport.fps) option("FPS", vitagrafix::framerates(), &vitagrafix::Settings::fps);
                if (d.vgSupport.msaa) option("MSAA", vitagrafix::msaaModes(), &vitagrafix::Settings::msaa);
            }
            header(L("PSVshell: clocks", "PSVshell: clock"));
            if (d.shellState == 1) {
                info("circle-x", L("PSVshell is not installed", "O PSVshell não está instalado"));
            } else if (d.shellState == 2) {
                info("info", L("Its profile is from another PSVshell version: change it in PSVshell",
                               "O perfil é de outra versão do PSVshell: ajuste pelo próprio PSVshell"));
            } else {
                const char *names[] = {"CPU", "GPU", "BUS", "XBAR"};
                for (int device = 0; device < psvshell::DeviceCount; ++device) {
                    DetailRow row;
                    row.icon = "cpu";
                    row.label = names[device];
                    const int mhz = d.profile.mhz[device];
                    const auto dev = static_cast<psvshell::Device>(device);
                    row.value = mhz > 0 ? std::to_string(mhz) + " MHz"
                                        : std::string(L("Default", "Padrão")) + " (" +
                                              std::to_string(psvshell::defaultMhz(dev)) + ")";
                    if (dev == psvshell::Cpu && mhz == 500) row.value += L(" overclock", " overclock");
                    row.valueColor = mhz > 0 ? pal::Accent : pal::Muted;
                    auto step = [this, device](int by) {
                        std::vector<int> choices{0};
                        const auto &list = psvshell::steps(static_cast<psvshell::Device>(device));
                        choices.insert(choices.end(), list.begin(), list.end());
                        int at = 0;
                        for (size_t i = 0; i < choices.size(); ++i) {
                            if (choices[i] == detail.profile.mhz[device]) at = static_cast<int>(i);
                        }
                        const int n = static_cast<int>(choices.size());
                        psvshell::Profile next = detail.profile;
                        next.mhz[device] = choices[((at + by) % n + n) % n];
                        savePsvshell(next);
                    };
                    row.left = [step] { step(-1); };
                    row.right = [step] { step(1); };
                    row.confirm = row.right;
                    rows.push_back(row);
                }
            }
        } else if (detailTab == 2) {
            if (!d.savesSupported) {
                info("info", d.system.kind == library::Kind::RetroArch
                                 ? L("RetroArch keeps its saves in ux0:data/retroarch/savefiles.",
                                     "O RetroArch guarda os saves em ux0:data/retroarch/savefiles.")
                                 : L("No save folder known for this game.", "Pasta de save desconhecida para este jogo."));
            } else {
                info("save", L("Make a copy now", "Fazer uma cópia agora"),
                     d.saveFolders.empty() ? L("No save yet", "Ainda sem save") : "", pal::Faint,
                     d.saveFolders.empty() ? std::function<void()>() : std::function<void()>([this] { backupSaves(); }));
                if (!d.copies.empty()) header(L("Copies", "Cópias"));
                for (const saves::Copy &copy : d.copies) {
                    info("rotate-ccw-clock", copy.name, sizeText(copy.bytes), pal::Muted,
                         [this, copy] { copyOptions(copy); });
                }
            }
            header("Apollo Save Tool");
            if (platform::appInstalled(ApolloTitleId)) {
                info("app-window", L("Open Apollo Save Tool", "Abrir o Apollo Save Tool"), "", pal::Muted, [this] {
                    std::string error;
                    if (platform::launchUri(std::string("psgm:play?titleid=") + ApolloTitleId, error)) quit = true;
                    else say(error, false);
                });
            } else {
                info("shopping-bag", L("Find it in the Store", "Procurar na Loja"),
                     L("for cheats, import and export", "para cheats, importar e exportar"), pal::Faint, [this] {
                         storeSearch = "Apollo";
                         storeTab = 0;
                         storeFocus = 0;
                         storeViewDirty = true;
                         go(Screen::Store);
                     });
            }
        } else {
            const std::string key = d.key;
            auto member = [this, &rows, key](const std::string &name, const std::string &label, const std::string &icon) {
                DetailRow row;
                const bool in = book.contains(name, key);
                row.icon = icon;
                row.label = label;
                row.value = in ? L("In it", "Está nela") : "";
                row.valueColor = pal::Good;
                row.confirm = [this, name, key] {
                    book.toggle(name, key);
                    gameViewDirty = true;
                };
                rows.push_back(row);
            };
            member(collections::Favorites, L("Favorites", "Favoritos"), "star");
            for (const std::string &name : book.names()) {
                member(name, name, book.contains(name, key) ? "square-check" : "square");
            }
            info("list-plus", L("New collection…", "Nova coleção…"), "", pal::Muted, [this, key] { newCollection(key); });
        }
        return rows;
    }

    void detailInput()
    {
        if (pressed(backButton())) {
            screen = detailFrom;
            gameViewDirty = true;
            return;
        }
        int nextTab = detailTab;
        if (pressed(Button::L)) nextTab = (detailTab + DetailTabs - 1) % DetailTabs;
        if (pressed(Button::R)) nextTab = (detailTab + 1) % DetailTabs;
        if (nextTab != detailTab) {
            detailTab = nextTab;
            detailFocus = 0;
            detailScroll = 0;
        }
        std::vector<DetailRow> rows = detailRows();
        const int count = static_cast<int>(rows.size());
        auto selectable = [&rows](int i) { return rows[i].selectable(); };
        // The focus is always on a row that does something, when there is one.
        // (A touch on a section title lands on it: nothing is chosen then.)
        if (detailFocus >= count || (count > 0 && !selectable(detailFocus))) {
            const bool touchedTitle = detailFocus < count && pressed(confirmButton());
            int found = -1;
            for (int i = std::max(0, std::min(detailFocus, count - 1)); i < count && found < 0; ++i)
                if (selectable(i)) found = i;
            for (int i = std::min(detailFocus, count - 1); i >= 0 && found < 0; --i)
                if (selectable(i)) found = i;
            detailFocus = std::max(0, found);
            if (touchedTitle) return;
        }
        if (repeated(Button::Down)) {
            for (int i = detailFocus + 1; i < count; ++i)
                if (selectable(i)) { detailFocus = i; break; }
        }
        if (repeated(Button::Up)) {
            for (int i = detailFocus - 1; i >= 0; --i)
                if (selectable(i)) { detailFocus = i; break; }
        }
        if (count == 0 || !selectable(detailFocus)) return;
        const DetailRow &row = rows[detailFocus];
        if (repeated(Button::Left) && row.left) { row.left(); return; }
        if (repeated(Button::Right) && row.right) { row.right(); return; }
        if (pressed(confirmButton()) && row.confirm) { row.confirm(); return; }
        if (pressed(Button::Square)) launchGame(detail.system, detail.game);
    }

    void drawGameInfo()
    {
        const Detail &d = detail;
        drawTopBar(d.game.title);
        // The game, on the left.
        const float lx = 30, ly = 70, cs = 240;
        g.round(lx, ly, cs, cs, 18, rgb(255, 255, 255, 18));
        drawCover(d.game, d.system.kind, lx, ly, cs, false);
        float ty = ly + cs + 14;
        ty += g.paragraph(d.game.title, lx, ty, Heading, pal::Text, static_cast<int>(cs), 2, 1.15f) + 4;
        std::string sub = d.system.label;
        if (d.vitaApp && !d.game.titleId.empty()) sub += "  ·  " + d.game.titleId;
        g.text(sub, lx, ty, Small, pal::Muted, Align::Left, static_cast<int>(cs));
        ty += 24;
        const std::string played = playedText(d.key);
        if (!played.empty()) g.text(played, lx, ty, Small, pal::Faint);
        pill(L("Play", "Jogar"), lx, 440, true, [this] { launchGame(detail.system, detail.game); });

        // The tabs and their rows, on the right.
        const float cx = 296, cy = 66, cw = 636, ch = 428;
        card(cx, cy, cw, ch);
        float tx = cx + 52;
        drawGlyph(Button::L, cx + 18, cy + 18);
        hit(cx + 8, cy + 8, 40, 46, [this] { inject(Button::L); });
        for (int i = 0; i < DetailTabs; ++i) {
            const std::string name = detailTabName(i);
            const float w = g.textWidth(name, BodyStrong) + 30;
            const bool on = i == detailTab;
            g.round(tx, cy + 16, w, 34, 17, on ? rgb(255, 255, 255) : rgb(255, 255, 255, 26));
            g.text(name, tx + w / 2, cy + 22, BodyStrong, on ? rgb(10, 20, 40) : pal::Muted, Align::Center);
            hit(tx, cy + 12, w, 42, [this, i] {
                detailTab = i;
                detailFocus = 0;
                detailScroll = 0;
            });
            tx += w + 8;
        }
        drawGlyph(Button::R, tx + 4, cy + 18);
        hit(tx - 4, cy + 8, 40, 46, [this] { inject(Button::R); });

        const float px = cx + 22, pw = cw - 44;
        float top = cy + 66;
        if (detailTab == 0) {
            if (d.hasEntry) {
                std::string facts = d.entry.author;
                if (!d.entry.version.empty()) facts += (facts.empty() ? "" : "  ·  ") + d.entry.version;
                if (!d.entry.genres.empty()) facts += "  ·  " + d.entry.genres;
                g.text(facts, px, top, SmallStrong, pal::Text, Align::Left, static_cast<int>(pw));
                top += 24;
                if (!d.entry.description.empty()) {
                    top += g.paragraph(d.entry.description, px, top, Small, pal::Muted, static_cast<int>(pw), 2) + 4;
                }
                g.text(std::string(L("Catalog: ", "Catálogo: ")) + d.entry.sources, px, top, Tiny, pal::Faint);
                top += 22;
            } else if (d.system.kind == library::Kind::RetroArch) {
                top += g.paragraph(std::string(L("Opens in RetroArch with ", "Abre no RetroArch com ")) + d.system.core +
                                       ".\n" + d.game.path,
                                   px, top, Small, pal::Muted, static_cast<int>(pw), 3) + 8;
            } else if (!d.game.path.empty()) {
                top += g.paragraph(d.game.path, px, top, Small, pal::Muted, static_cast<int>(pw), 2) + 8;
            }
        } else {
            const char *en = "", *pt = "";
            if (detailTab == 1) {
                en = "Changes are saved in the plugins' own settings and count the next time the game opens. ◄ ► change a value.";
                pt = "As mudanças vão para os ajustes dos próprios plugins e valem na próxima vez que o jogo abrir. ◄ ► mudam o valor.";
            } else if (detailTab == 2) {
                en = "Copies are kept in ux0:data/EXPVITA/saves. Close the game before restoring one.";
                pt = "As cópias ficam em ux0:data/EXPVITA/saves. Feche o jogo antes de restaurar.";
            } else {
                en = "Collections show up as tabs in Games.";
                pt = "As coleções aparecem como abas em Jogos.";
            }
            top += g.paragraph(L(en, pt), px, top, Small, pal::Muted, static_cast<int>(pw), 2) + 10;
        }
        std::vector<DetailRow> rows = detailRows();
        const int count = static_cast<int>(rows.size());
        detailFocus = std::max(0, std::min(detailFocus, count - 1));
        bool anySelectable = false;
        for (const DetailRow &row : rows) anySelectable = anySelectable || row.selectable();
        noFocus = -1;
        drawList(count, anySelectable ? detailFocus : noFocus, detailScroll, px - 6, top, pw - 6, cy + ch - 14 - top,
                 [this, &rows](int i, float x, float y, float w, bool focused) {
                     const DetailRow &row = rows[i];
                     if (row.header) {
                         g.text(row.label, x + 10, y + 18, SmallStrong, pal::Faint);
                         return;
                     }
                     if (!row.icon.empty()) {
                         g.icon(row.icon, x + 12, y + 12, 22,
                                row.status != 0 ? row.valueColor : focused ? pal::Text : pal::Muted);
                     }
                     const bool actionable = row.selectable();
                     g.text(row.label, x + 46, y + 11, focused ? BodyStrong : Body,
                            actionable || row.status != 0 ? pal::Text : pal::Muted,
                            Align::Left, static_cast<int>(w * 0.62f));
                     std::string value = row.value;
                     if (row.left && focused) value = "‹  " + value + "  ›";
                     g.text(value, x + w - 14, y + 13, Small, row.valueColor, Align::Right, static_cast<int>(w * 0.4f));
                 });
        drawHints({{confirmButton(), L("Choose", "Escolher")},
                   {Button::Square, L("Play", "Jogar")},
                   {backButton(), L("Back", "Voltar")}});
    }

    // ------------------------------------------------------------ store

    static const char *storeTabName(int tab)
    {
        switch (tab) {
        case 0: return L("All", "Todos");
        case 1: return L("Games", "Jogos");
        case 2: return L("Ports", "Ports");
        case 3: return L("Utilities", "Utilitários");
        case 4: return L("Emulators", "Emuladores");
        default: return "PSP";
        }
    }
    static constexpr int StoreTabs = 6;

    const char *storeSortName() const
    {
        switch (storeSort) {
        case 1: return L("newest", "mais novos");
        case 2: return L("A to Z", "A a Z");
        case 3: return L("smallest", "menores");
        default: return L("most downloaded", "mais baixados");
        }
    }

    // The three Vita catalogs (and VitaHomebrewDB's PSP list) as one store.
    // Without network, only the copies saved last time are read: that is
    // what opening EXP VITA does, for the Ports tab; the Store itself asks
    // the network once a session.
    static void *storeLoop(void *self)
    {
        State &state = *static_cast<State *>(self);
        const std::string folder = platform::dataFolder() + "/store";
        fs::makeDirectories(folder);
        const bool network = state.storeNetwork;
        const std::string ca = state.service.caFile();
        std::string error;
        bool anyCached = false, anyOk = false;
        auto one = [&](store::Source source, const std::string &url, const std::string &cache,
                       std::vector<catalog::Entry> &apps) {
            bool cached = false;
            bool ok;
            if (network) {
                ok = store::load(source, url, cache, ca, apps, error, cached);
            } else {
                std::string text;
                ok = fs::readFile(cache, text) && store::read(source, text, apps);
                cached = ok;
            }
            anyOk = anyOk || ok;
            anyCached = anyCached || cached;
        };
        store::loadAliveAuthors(folder + "/alive_authors.json", ca, network);
        std::vector<catalog::Entry> vhdb, neo, alivelist, pspApps;
        one(store::Source::VitaHomebrewDB, store::VitaListUrl, folder + "/apps.json", vhdb);
        one(store::Source::NeoVitaDB, catalog::listUrl(), folder + "/neovitadb.json", neo);
        one(store::Source::PSVitaAlive, alive::CatalogUrl, folder + "/psvitaalive.json", alivelist);
        one(store::Source::VitaHomebrewDB, store::PspListUrl, folder + "/psp_apps.json", pspApps);
        std::vector<catalog::Entry> vita = store::merge({vhdb, neo, alivelist});
        std::lock_guard<std::mutex> lock(state.storeMutex);
        state.storeVitaResult.swap(vita);
        state.storePspResult.swap(pspApps);
        state.storeErrorResult = anyOk ? "" : (error.empty() ? "catalog" : error);
        state.storeFromCache = network && anyCached;
        state.storeReady = true;
        return nullptr;
    }

    void loadStore(bool network)
    {
        if (storeLoading) return;
        storeNetwork = network;
        if (network) storeOnline = true;
        if (storeThreadStarted) {
            pthread_join(storeThread, nullptr);
            storeThreadStarted = false;
        }
        if (!storeIcons) {
            storeIcons.reset(new store::Icons(platform::dataFolder() + "/store/icons", service.caFile()));
        }
        storeLoading = true;
        storeReady = false;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, 512 * 1024);
        storeThreadStarted = pthread_create(&storeThread, &attributes, storeLoop, this) == 0;
        pthread_attr_destroy(&attributes);
        if (!storeThreadStarted) storeLoading = false;
    }

    void takeStore()
    {
        if (!storeLoading) return;
        std::lock_guard<std::mutex> lock(storeMutex);
        if (!storeReady) return;
        storeVita.swap(storeVitaResult);
        storePsp.swap(storePspResult);
        storeVitaResult.clear();
        storePspResult.clear();
        storeError = storeErrorResult;
        storeLoading = false;
        storeLoaded = true;
        storeViewDirty = true;
        // Which installed homebrews are ports, for the Games tabs.
        portIds.clear();
        for (const catalog::Entry &e : storeVita) {
            if (e.type == catalog::Type::Port && !e.titleId.empty()) portIds.insert(e.titleId);
        }
        gameViewDirty = true;
        if (screen == Screen::GameInfo) loadDetail();
        if (storeWantNetwork) {
            storeWantNetwork = false;
            loadStore(true);
        }
    }

    const std::vector<catalog::Entry> &storeList() const { return storeTab == 5 ? storePsp : storeVita; }

    void rebuildStoreView()
    {
        storeViewDirty = false;
        storeView.clear();
        const auto &list = storeList();
        std::string needle = storeSearch;
        for (char &c : needle) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        static const catalog::Type tabType[] = {catalog::Type::Other, catalog::Type::Game,
                                                catalog::Type::Port, catalog::Type::Utility,
                                                catalog::Type::Emulator};
        for (size_t i = 0; i < list.size(); ++i) {
            const catalog::Entry &e = list[i];
            if (storeTab >= 1 && storeTab <= 4 && e.type != tabType[storeTab]) continue;
            if (!needle.empty()) {
                std::string hay = e.name + " " + e.author;
                for (char &c : hay) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (hay.find(needle) == std::string::npos) continue;
            }
            storeView.push_back(static_cast<int>(i));
        }
        // The lists come sorted by downloads (popular); the other orders.
        if (storeSort == 1) {
            std::stable_sort(storeView.begin(), storeView.end(),
                             [&list](int a, int b) { return list[a].date > list[b].date; });
        } else if (storeSort == 2) {
            std::stable_sort(storeView.begin(), storeView.end(), [&list](int a, int b) {
                return text::lower(list[a].name) < text::lower(list[b].name);
            });
        } else if (storeSort == 3) {
            std::stable_sort(storeView.begin(), storeView.end(), [&list](int a, int b) {
                const uint64_t x = list[a].size ? list[a].size : UINT64_MAX, y = list[b].size ? list[b].size : UINT64_MAX;
                return x < y;
            });
        }
        storeFocus = std::min(storeFocus, std::max(0, static_cast<int>(storeView.size()) - 1));
    }

    static const char *typeName(catalog::Type type)
    {
        switch (type) {
        case catalog::Type::Game: return L("Game", "Jogo");
        case catalog::Type::Port: return L("Port", "Port");
        case catalog::Type::Utility: return L("Utility", "Utilitário");
        case catalog::Type::Emulator: return L("Emulator", "Emulador");
        default: return L("Homebrew", "Homebrew");
        }
    }

    void storeDetails(const catalog::Entry &app, bool pspApp)
    {
        std::string body = app.author.empty() ? "" : std::string(L("By ", "Por ")) + app.author + "\n";
        body += typeName(app.type);
        if (!app.version.empty()) body += "  ·  " + app.version;
        if (app.size) body += "  ·  " + sizeText(app.size);
        body += "\n\n";
        std::string about = app.description;
        if (about.size() > 200) about = about.substr(0, 197) + "...";
        body += about;
        if (!app.requirements.empty()) {
            // The first lines only: the details screen of the game has them all.
            std::string needs;
            std::istringstream lines(app.requirements);
            std::string line;
            int count = 0;
            while (std::getline(lines, line) && count < 3) {
                if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
                if (line.size() > 90) line = line.substr(0, 87) + "...";
                needs += (count ? "\n" : "") + line;
                ++count;
            }
            if (std::getline(lines, line)) needs += "\n...";
            body += std::string(L("\n\nIt needs:\n", "\n\nPrecisa de:\n")) + needs;
        } else if (!pspApp && app.type == catalog::Type::Port) {
            body += L("\n\nA port: it also needs the original game's files, which only you can supply.",
                      "\n\nPort: também precisa dos arquivos do jogo original, que só você pode fornecer.");
        } else if (!app.data.empty()) {
            body += L("\n\nIt needs a data pack too: after installing, Auto Organize → Find data on GitHub.",
                      "\n\nTambém precisa de um pacote de dados: depois de instalar, Auto Organizar → Buscar dados no GitHub.");
        }
        if (pspApp) {
            body += L("\n\nGoes to ux0:pspemu/PSP/GAME, for Adrenaline.",
                      "\n\nVai para ux0:pspemu/PSP/GAME, para o Adrenaline.");
        }
        const catalog::Entry copy = app;
        ask(app.name, body, {L("Download and install", "Baixar e instalar"), L("Cancel", "Cancelar")},
            [this, copy, pspApp](int choice) {
                if (choice == 0) storeInstall(copy, pspApp);
            },
            "shopping-bag");
    }

    void storeInstall(const catalog::Entry &app, bool pspApp)
    {
        const std::string folder = platform::dataFolder() + "/store";
        std::string ext = extOf(app.url.substr(0, app.url.find('?')));
        if (ext.empty() || ext.size() > 4) ext = pspApp ? "zip" : "vpk";
        const std::string file = folder + "/download." + ext;
        const std::string caFile = service.caFile();
        const std::string url = app.url;
        const std::string name = app.name;
        auto outcome = std::make_shared<std::string>(); // PSP: where it went
        run(L("Downloading ", "Baixando ") + app.name,
            [url, file, caFile, name, pspApp, outcome](Job &job) {
                fs::makeDirectories(file.substr(0, file.find_last_of('/')));
                std::string error;
                if (!http::getToFile(url, file, caFile, job.cancel,
                                     [&job, &name](uint64_t done, uint64_t total) {
                                         platform::keepAwake();
                                         job.progress(done, total, name);
                                     },
                                     error)) {
                    job.message = job.cancel ? L("Stopped.", "Interrompido.") : error;
                    fs::removeFile(file);
                    return;
                }
                if (!pspApp) {
                    job.ok = true;
                    return;
                }
                // PSP homebrew: an EBOOT.PBP as it is, or an archive with
                // one (or more) game folders.
                const std::string gameRoot = platform::mainRoot() + "/pspemu/PSP/GAME";
                const std::string fallback = store::safeName(name);
                if (extOf(file) == "pbp") {
                    fs::makeDirectories(gameRoot + "/" + fallback);
                    std::string moveError;
                    job.ok = fileops::move(file, gameRoot + "/" + fallback + "/EBOOT.PBP", moveError);
                    if (!job.ok) job.message = moveError;
                    *outcome = fallback;
                    return;
                }
                archives::Listing listing;
                if (!archives::read(file, archives::Scan::Full, listing, error)) {
                    job.message = error.empty() ? L("Stopped.", "Interrompido.") : error;
                    fs::removeFile(file);
                    return;
                }
                std::vector<std::string> paths;
                for (const archives::Entry &e : listing.entries) {
                    if (!e.directory && !e.path.empty()) paths.push_back(e.path);
                }
                const auto folders = store::ebootFolders(paths);
                if (folders.empty()) {
                    job.message = L("No EBOOT.PBP in this download: it is not set up as a PSP homebrew.",
                                    "Nenhum EBOOT.PBP neste download: não está no formato de homebrew de PSP.");
                    fs::removeFile(file);
                    return;
                }
                fs::makeDirectories(gameRoot);
                ArchiveProgress observer(job, listing.totalSize);
                archives::Options options;
                options.existing = archives::Existing::Overwrite; // an update replaces the old files
                options.place = [folders, fallback](const std::string &entry, bool directory) -> std::string {
                    if (directory) return "";
                    return store::pspPlace(folders, entry, fallback);
                };
                const auto result = archives::extract(file, listing, gameRoot + "/", options, observer);
                fs::removeFile(file);
                job.ok = result.ok;
                job.message = result.cancelled ? L("Stopped.", "Interrompido.") : result.message;
                const std::string first = store::pspPlace(folders, folders[0].empty() ? "EBOOT.PBP" : folders[0] + "/EBOOT.PBP", fallback);
                *outcome = first.substr(0, first.find('/'));
            },
            [this, file, pspApp, outcome, name](Job &job) {
                if (!job.ok) {
                    tell(L("Not installed", "Não instalado"), job.message, false);
                    return;
                }
                if (pspApp) {
                    libraryScanned = false;
                    tell(name,
                         std::string(L("Installed in ux0:pspemu/PSP/GAME/", "Instalado em ux0:pspemu/PSP/GAME/")) +
                             *outcome + L(". Open it in Adrenaline.", ". Abra pelo Adrenaline."),
                         true);
                    return;
                }
                installVpk(file); // the usual install, with its own check of the app
            });
    }

    void storeInput()
    {
        takeStore();
        if (pressed(backButton())) {
            screen = Screen::Home;
            return;
        }
        int nextTab = storeTab;
        if (pressed(Button::L)) nextTab = (storeTab + StoreTabs - 1) % StoreTabs;
        if (pressed(Button::R)) nextTab = (storeTab + 1) % StoreTabs;
        if (nextTab != storeTab) {
            storeTab = nextTab;
            storeFocus = 0;
            storeScroll = 0;
            storeViewDirty = true;
        }
        if (storeViewDirty) rebuildStoreView();
        const int count = static_cast<int>(storeView.size());
        if (repeated(Button::Up) && storeFocus > 0) --storeFocus;
        if (repeated(Button::Down) && storeFocus < count - 1) ++storeFocus;
        if (repeated(Button::Left)) storeFocus = std::max(0, storeFocus - 8);
        if (repeated(Button::Right)) storeFocus = std::min(std::max(0, count - 1), storeFocus + 8);
        if (count > 0 && pressed(confirmButton())) {
            storeDetails(storeList()[storeView[storeFocus]], storeTab == 5);
            return;
        }
        if (pressed(Button::Square)) {
            storeSort = (storeSort + 1) % 4;
            storeFocus = 0;
            storeScroll = 0;
            storeViewDirty = true;
            say(std::string(L("Order: ", "Ordem: ")) + storeSortName());
        }
        if (pressed(Button::Triangle)) {
            std::vector<MenuItem> items;
            items.push_back({L("Search", "Buscar"), "search", true, [this] {
                                 type(L("Search the store", "Buscar na loja"), storeSearch,
                                      platform::Keyboard::Text, [this](const std::string &text) {
                                          storeSearch = text;
                                          storeFocus = 0;
                                          storeScroll = 0;
                                          storeViewDirty = true;
                                      });
                             }});
            if (!storeSearch.empty()) {
                items.push_back({L("Clear the search", "Limpar a busca"), "x", true, [this] {
                                     storeSearch.clear();
                                     storeViewDirty = true;
                                 }});
            }
            items.push_back({L("Refresh the catalog", "Atualizar o catálogo"), "refresh-cw",
                             !storeLoading, [this] { loadStore(true); }});
            openMenu(L("Store", "Loja"), items);
        }
    }

    void drawStore()
    {
        takeStore();
        if (storeViewDirty && storeLoaded) rebuildStoreView();
        std::string title = L("Store", "Loja");
        if (!storeSearch.empty()) title += "  ·  “" + storeSearch + "”";
        drawTopBar(title);

        // Tabs, L and R.
        float tx = 60;
        for (int i = 0; i < StoreTabs; ++i) {
            const std::string name = storeTabName(i);
            const float w = g.textWidth(name, BodyStrong) + 30;
            const bool on = i == storeTab;
            g.round(tx, 60, w, 34, 17, on ? rgb(255, 255, 255) : rgb(255, 255, 255, 26));
            g.text(name, tx + w / 2, 66, BodyStrong, on ? rgb(10, 20, 40) : pal::Muted, Align::Center);
            hit(tx, 58, w, 38, [this, i] {
                if (storeTab != i) {
                    storeTab = i;
                    storeFocus = 0;
                    storeScroll = 0;
                    storeViewDirty = true;
                }
            });
            tx += w + 8;
        }
        drawGlyph(Button::L, 26, 66);
        drawGlyph(Button::R, tx + 6, 66);

        const int count = static_cast<int>(storeView.size());
        if (!storeLoaded || (count == 0 && (storeLoading || storeWantNetwork))) {
            g.icon("download", 44, ListTop + 20, 40, pal::Accent);
            g.paragraph(L("Downloading the catalogs (about 9 MB: up to a minute the first time; after that "
                          "they are kept on the memory card)…",
                          "Baixando os catálogos (uns 9 MB: até um minuto na primeira vez; depois ficam "
                          "guardados no cartão)…"),
                        100, ListTop + 24, Body, pal::Muted, 460, 4);
        } else if (count == 0) {
            g.icon("shopping-bag", 44, ListTop + 20, 40, pal::Faint);
            g.paragraph(!storeError.empty() && storeVita.empty()
                            ? std::string(L("The catalog could not be read. Check the Wi-Fi and press △ → Refresh. (",
                                            "Não deu para ler o catálogo. Confira o Wi-Fi e aperte △ → Atualizar. (")) +
                                  storeError + ")"
                            : std::string(L("Nothing here.", "Nada aqui.")),
                        100, ListTop + 24, Body, pal::Muted, 460, 4);
        }
        const auto &list = storeList();
        drawList(count, storeFocus, storeScroll, 28, ListTop, 568, ListBottom - ListTop,
                 [this, &list](int i, float x, float y, float w, bool focused) {
                     const catalog::Entry &app = list[storeView[i]];
                     const std::string iconFile = storeIcons ? storeIcons->file(app.icon) : "";
                     int iw = 0, ih = 0;
                     SDL_Texture *icon = iconFile.empty() ? nullptr : g.picture(iconFile, 64, iw, ih);
                     if (icon != nullptr) {
                         g.drawPicture(icon, x + 10, y + 6, 34, 34);
                     } else {
                         g.icon(storeTab == 5 ? "gamepad-2" : "package", x + 15, y + 11, 24,
                                focused ? pal::Text : pal::Muted);
                     }
                     g.text(app.name, x + 54, y + 5, focused ? BodyStrong : Body, pal::Text,
                            Align::Left, int(w - 160));
                     g.text(app.author, x + 54, y + 27, Tiny, pal::Faint, Align::Left, int(w - 160));
                     const bool installed = storeTab != 5 && !app.titleId.empty() && installedNow(app.titleId);
                     g.text(installed ? std::string(L("Installed", "Instalado"))
                                      : (app.size ? sizeText(app.size) : std::string()),
                            x + w - 14, y + 14, Small, installed ? pal::Good : pal::Muted, Align::Right);
                 });
        // Details.
        const float cx = 620, cw = 312;
        card(cx, ListTop, cw, ListBottom - ListTop);
        if (count > 0) {
            const catalog::Entry &app = list[storeView[storeFocus]];
            const float px = cx + 22, pw = cw - 44;
            float py = ListTop + 22;
            const std::string iconFile = storeIcons ? storeIcons->file(app.icon) : "";
            int iw = 0, ih = 0;
            SDL_Texture *icon = iconFile.empty() ? nullptr : g.picture(iconFile, 128, iw, ih);
            if (icon != nullptr) {
                g.drawPicture(icon, px, py, 72, 72);
            } else {
                g.icon(storeTab == 5 ? "gamepad-2" : "package", px, py + 8, 56, pal::Accent);
            }
            py += 86;
            py += g.paragraph(app.name, px, py, Heading, pal::Text, int(pw), 2, 1.2f) + 4;
            g.text(app.author, px, py, Small, pal::Muted, Align::Left, int(pw));
            py += 26;
            const std::pair<std::string, std::string> facts[] = {
                {L("Type", "Tipo"), typeName(app.type)},
                {L("Version", "Versão"), app.version},
                {L("Size", "Tamanho"), app.size ? sizeText(app.size) : "-"},
                {L("Catalog", "Catálogo"), app.sources},
            };
            for (const auto &f : facts) {
                g.text(f.first, px, py, Small, pal::Faint);
                g.text(f.second, px + pw, py, Small, pal::Text, Align::Right, int(pw - 80));
                py += 24;
            }
            py += 6;
            if (!app.requirements.empty()) {
                g.text(L("Needs", "Precisa de"), px, py, SmallStrong, pal::Warn);
                py += 22;
                py += g.paragraph(app.requirements, px, py, Tiny, pal::Muted, int(pw), 3) + 6;
            }
            g.paragraph(app.description, px, py, Small, pal::Muted, int(pw), app.requirements.empty() ? 5 : 2);
        }
        if (storeLoaded && storeFromCache) {
            g.text(L("Offline: the catalog saved last time", "Sem conexão: catálogo salvo da última vez"),
                   30, ListBottom + 2, Tiny, pal::Warn);
        }
        drawHints({{confirmButton(), L("Install", "Instalar")},
                   {Button::Square, std::string(L("Order: ", "Ordem: ")) + storeSortName()},
                   {Button::Triangle, L("Search", "Buscar")},
                   {backButton(), L("Back", "Voltar")}});
    }

    // ------------------------------------------------------------ install screen

    void installInput()
    {
        const int count = static_cast<int>(found.size());
        if (repeated(Button::Up) && installFocus > 0) --installFocus;
        if (repeated(Button::Down) && installFocus < count - 1) ++installFocus;
        if (pressed(backButton())) screen = Screen::Home;
        if (count == 0) {
            if (pressed(Button::Triangle)) findVpks();
            return;
        }
        const std::string path = found[installFocus].path;
        inspectLater(path);
        inspectIfDue();
        if (pressed(confirmButton())) installVpk(path);
        if (pressed(Button::Triangle)) {
            openMenu(baseName(path),
                     {{L("Install", "Instalar"), "package", true, [this, path] { installVpk(path); }},
                      {L("Show in Files", "Mostrar em Arquivos"), "folder-open", true,
                       [this, path] {
                           screen = Screen::Files;
                           parts = platform::partitions();
                           cwd = parentOf(path);
                           reload(baseName(path));
                           fileScroll = fileFocus * RowHeight;
                       }},
                      {L("Delete VPK", "Apagar VPK"), "trash", true,
                       [this, path] {
                           remove({path});
                       }},
                      {L("Search again", "Procurar de novo"), "refresh-cw", true,
                       [this] { findVpks(); }}});
        }
    }

    void drawInstall()
    {
        drawTopBar(L("Install VPK", "Instalar VPK"));
        g.text(L("From ux0:, ux0:/vpk and ux0:/download (and the same folders on other "
                 "partitions)",
                 "De ux0:, ux0:/vpk e ux0:/download (e as mesmas pastas nas outras "
                 "partições)"),
               30, 66, Small, pal::Muted);
        const int count = static_cast<int>(found.size());
        if (count == 0 && vpkScanning) {
            g.text(L("Searching…", "Procurando…"), 44, ListTop + 20, Body, pal::Muted);
        } else if (count == 0) {
            g.icon("package", 44, ListTop + 20, 40, pal::Faint);
            g.paragraph(L("No VPK found. Send one from the web page or download a link.",
                          "Nenhum VPK encontrado. Envie um pela página web ou baixe um link."),
                        100, ListTop + 24, Body, pal::Muted, 480, 3);
        }
        drawList(count, installFocus, installScroll, 28, ListTop, 568, ListBottom - ListTop,
                 [this](int i, float x, float y, float w, bool focused) {
                     const FoundVpk &v = found[i];
                     const auto info = vpkInfo.find(v.path);
                     g.icon("package", x + 14, y + 11, 24, focused ? pal::Text : pal::Muted);
                     const std::string name = info != vpkInfo.end() && !info->second.title.empty()
                                                  ? info->second.title
                                                  : baseName(v.path);
                     g.text(name, x + 50, y + 12, focused ? BodyStrong : Body, pal::Text,
                            Align::Left, int(w - 170));
                     g.text(sizeText(v.size), x + w - 14, y + 14, Small, pal::Muted, Align::Right);
                 });
        // Details.
        const float cx = 620, cw = 312;
        card(cx, ListTop, cw, ListBottom - ListTop);
        if (count > 0) {
            const FoundVpk &v = found[installFocus];
            const float px = cx + 22, pw = cw - 44;
            float py = ListTop + 22;
            g.icon("package", px, py, 56, pal::Accent);
            py += 74;
            const auto info = vpkInfo.find(v.path);
            if (info != vpkInfo.end()) {
                py += g.paragraph(info->second.title, px, py, Heading, pal::Text, int(pw), 3, 1.2f) + 8;
                const std::pair<std::string, std::string> facts[] = {
                    {L("Title ID", "Title ID"), info->second.titleId},
                    {L("Version", "Versão"), info->second.version},
                    {L("Unpacked", "Descompactado"), sizeText(info->second.unpackedSize)},
                    {L("Installed", "Instalado"), installedNow(info->second.titleId)
                                                      ? L("Yes (update)", "Sim (atualiza)")
                                                      : L("No", "Não")},
                };
                for (const auto &f : facts) {
                    g.text(f.first, px, py, Small, pal::Faint);
                    g.text(f.second, px + pw, py, Small, pal::Text, Align::Right);
                    py += 26;
                }
                if (info->second.extendedPermissions) {
                    py += 6;
                    g.icon("triangle-exclamation-point", px, py + 2, 18, pal::Warn);
                    g.paragraph(L("Asks for extended system access.", "Pede acesso estendido ao sistema."),
                                px + 26, py, Small, pal::Warn, int(pw - 26), 2);
                }
            } else if (vpkError.count(v.path)) {
                g.paragraph(vpkError[v.path], px, py, Small, pal::Bad, int(pw), 4);
            } else {
                g.text(L("Reading…", "Lendo…"), px, py, Small, pal::Muted);
            }
            g.text(prettyPath(v.path), px, ListBottom - 40, Tiny, pal::Faint, Align::Left, int(pw));
        }
        drawHints({{confirmButton(), L("Install", "Instalar")},
                   {Button::Triangle, L("Options", "Opções")},
                   {backButton(), L("Back", "Voltar")}});
    }

    // ------------------------------------------------------------ organize screen


    // ------------------------------------------------------------ data packs
    //
    // Homebrew (never ports) whose data folder is missing can get it from
    // the NeoVitaDB catalog, when its author publishes a data pack on the
    // project's own GitHub releases.

    struct DataPack {
        std::string app;    // the installed app's name
        std::string titleId;
        std::string folder; // the folder it asked for
        catalog::Entry entry;
    };

    void findDataPacks(const std::vector<organize::Finding> &wanting)
    {
        if (ip.empty()) {
            tell(L("No connection", "Sem conexão"),
                 L("Connect the Vita to Wi-Fi to look for data on GitHub.",
                   "Conecte o Vita ao Wi-Fi para buscar dados no GitHub."),
                 false);
            return;
        }
        struct Found {
            std::vector<DataPack> ok;
            std::vector<std::string> ports, missing, elsewhere;
            std::string error;
        };
        auto found = std::make_shared<Found>();
        const std::string caFile = service.caFile();
        run(L("Looking in the homebrew catalog", "Consultando o catálogo de homebrews"),
            [wanting, caFile, found](Job &job) {
                job.progress(0, 0, "NeoVitaDB");
                std::string json, error;
                std::vector<catalog::Entry> entries;
                if (!http::getToString(catalog::listUrl(), json, caFile, 32u << 20, error)) {
                    found->error = error;
                    return;
                }
                if (!catalog::parse(json, entries)) {
                    found->error = L("The catalog could not be read.",
                                     "Não deu para ler o catálogo.");
                    return;
                }
                std::set<std::string> seen;
                for (const organize::Finding &f : wanting) {
                    if (f.titleId.empty() || !seen.insert(f.titleId).second) {
                        continue;
                    }
                    const catalog::Entry *entry = catalog::find(entries, f.titleId);
                    const std::string name = f.appTitle.empty() ? f.titleId : f.appTitle;
                    if (entry == nullptr) {
                        found->missing.push_back(name);
                        continue;
                    }
                    switch (catalog::check(*entry)) {
                    case catalog::Verdict::Ok:
                        found->ok.push_back({name, f.titleId, f.path, *entry});
                        break;
                    case catalog::Verdict::Port: found->ports.push_back(name); break;
                    case catalog::Verdict::NotGitHub: found->elsewhere.push_back(name); break;
                    case catalog::Verdict::NoData: found->missing.push_back(name); break;
                    }
                }
                job.ok = true;
            },
            [this, found](Job &job) {
                if (job.cancel) {
                    return;
                }
                if (!found->error.empty()) {
                    tell(L("Catalog not reached", "Catálogo inacessível"),
                         L("NeoVitaDB could not be reached. Check the Wi-Fi and try again. (",
                           "Não deu para acessar o NeoVitaDB. Confira o Wi-Fi e tente de novo. (") +
                             found->error + ")",
                         false);
                    return;
                }
                const auto names = [](const std::vector<std::string> &list) {
                    std::string text;
                    for (size_t i = 0; i < list.size() && i < 4; ++i) {
                        text += (i ? ", " : "") + list[i];
                    }
                    if (list.size() > 4) {
                        text += L(" and ", " e ") + std::to_string(list.size() - 4) +
                                L(" more", " outros");
                    }
                    return text;
                };
                std::string notes;
                if (!found->ports.empty()) {
                    notes += "\n\n" + std::string(L("Ports, whose files come from the game you own "
                                                    "(never downloaded): ",
                                                    "Ports, cujos arquivos vêm do jogo que é seu "
                                                    "(nunca baixados): ")) +
                             names(found->ports) + ".";
                }
                if (!found->elsewhere.empty()) {
                    notes += "\n\n" + std::string(L("Data outside the project's GitHub (not "
                                                    "downloaded): ",
                                                    "Dados fora do GitHub do projeto (não "
                                                    "baixados): ")) +
                             names(found->elsewhere) + ".";
                }
                if (!found->missing.empty()) {
                    notes += "\n\n" + std::string(L("No data pack in the catalog: ",
                                                    "Sem pacote de dados no catálogo: ")) +
                             names(found->missing) + ".";
                }
                if (found->ok.empty()) {
                    tell(L("Nothing to download", "Nada para baixar"),
                         std::string(L("No homebrew here has a data pack on GitHub.",
                                       "Nenhum homebrew daqui tem pacote de dados no GitHub.")) +
                             notes,
                         true);
                    return;
                }
                std::string body;
                uint64_t total = 0;
                for (const DataPack &pack : found->ok) {
                    body += "• " + pack.app +
                            (pack.entry.dataSize ? "  (" + sizeText(pack.entry.dataSize) + ")" : "") +
                            "\n";
                    total += pack.entry.dataSize;
                }
                body += L("Into ux0:data, from each author's GitHub (NeoVitaDB catalog).",
                          "Em ux0:data, do GitHub de cada autor (catálogo NeoVitaDB).");
                const auto packs = found->ok;
                ask(L("Download data for these homebrew?", "Baixar os dados destes homebrews?"),
                    body + notes, {L("Download", "Baixar"), L("Cancel", "Cancelar")},
                    [this, packs](int choice) {
                        if (choice == 0) downloadDataPacks(packs);
                    },
                    "download");
            });
    }

    void downloadDataPacks(const std::vector<DataPack> &packs)
    {
        struct Outcome {
            std::vector<std::string> done, failed;
        };
        auto outcome = std::make_shared<Outcome>();
        const std::string caFile = service.caFile();
        const std::string dataRoot = platform::mainRoot() + "/data";
        const std::string temp = platform::dataFolder() + "/datapack.zip";
        run(L("Downloading data", "Baixando dados"),
            [packs, caFile, dataRoot, temp, outcome](Job &job) {
                fs::makeDirectories(platform::dataFolder());
                for (const DataPack &pack : packs) {
                    if (job.cancel) break;
                    const int64_t free = platform::freeSpace(dataRoot);
                    if (free >= 0 && pack.entry.dataSize * 3 > static_cast<uint64_t>(free)) {
                        outcome->failed.push_back(pack.app + ": " +
                                                  L("not enough free space", "espaço insuficiente"));
                        continue;
                    }
                    std::string error;
                    const std::string label = pack.app;
                    if (!http::getToFile(pack.entry.data, temp, caFile, job.cancel,
                                         [&job, &label](uint64_t done, uint64_t total) {
                                             platform::keepAwake();
                                             job.progress(done, total, label);
                                         },
                                         error)) {
                        outcome->failed.push_back(pack.app + ": " + error);
                        continue;
                    }
                    archives::Listing listing;
                    if (!archives::read(temp, archives::Scan::Full, listing, error)) {
                        fs::removeFile(temp);
                        outcome->failed.push_back(pack.app + ": " + (error.empty() ? "zip" : error));
                        continue;
                    }
                    ArchiveProgress observer(job, listing.totalSize);
                    archives::Options options;
                    const auto result =
                        archives::extract(temp, listing, dataRoot + "/", options, observer);
                    fs::removeFile(temp);
                    if (result.ok) {
                        outcome->done.push_back(pack.app);
                    } else {
                        outcome->failed.push_back(pack.app + ": " + result.message);
                    }
                }
                job.ok = !outcome->done.empty();
            },
            [this, outcome](Job &job) {
                std::string body;
                if (!outcome->done.empty()) {
                    body += L("Data installed for: ", "Dados instalados para: ");
                    for (size_t i = 0; i < outcome->done.size(); ++i) {
                        body += (i ? ", " : "") + outcome->done[i];
                    }
                    body += ".";
                }
                for (const std::string &line : outcome->failed) {
                    body += (body.empty() ? "" : "\n") + std::string(L("Failed: ", "Falhou: ")) + line;
                }
                if (job.cancel) {
                    body += (body.empty() ? "" : "\n") + std::string(L("Stopped.", "Interrompido."));
                }
                tell(L("Homebrew data", "Dados de homebrew"), body, outcome->failed.empty());
                scanOrganize();
            });
    }

    static std::string organizeLog() { return platform::dataFolder() + "/organize_log.txt"; }

    // VitaShell's "Refresh LiveArea": apps in ux0:app the Vita stopped
    // listing get their bubble back.
    void refreshLiveArea()
    {
        ask(L("Refresh LiveArea?", "Atualizar LiveArea?"),
            L("Looks for apps in ux0:app that are missing from the Vita's home screen (after \"Rebuild "
              "database\", for one) and gives them their bubble back, as VitaShell's Refresh LiveArea does. "
              "Apps already on the home screen are not touched.",
              "Procura apps em ux0:app que sumiram da tela inicial do Vita (depois de \"Reconstruir banco de "
              "dados\", por exemplo) e devolve as bolhas, como o Refresh LiveArea do VitaShell. Apps que já "
              "aparecem não são mexidos."),
            {L("Refresh", "Atualizar"), L("Cancel", "Cancelar")},
            [this](int choice) {
                if (choice != 0) return;
                auto outcome = std::make_shared<livearea::Outcome>();
                auto checked = std::make_shared<size_t>(0);
                run(L("Refreshing LiveArea", "Atualizando a LiveArea"),
                    [outcome, checked](Job &job) {
                        const std::string ux0 = platform::mainRoot();
                        const auto apps = livearea::installed(ux0, "EXPV00001");
                        *checked = apps.size();
                        std::vector<std::string> ids;
                        for (const auto &app : apps) ids.push_back(app.titleId);
                        std::vector<int> registered;
                        std::string error;
                        if (!platform::registeredApps(ids, registered, error)) {
                            job.message = error;
                            return;
                        }
                        *outcome = livearea::refresh(ux0, apps, registered,
                                                     [&job](size_t done, size_t total, const std::string &title) {
                                                         platform::keepAwake();
                                                         job.progress(done, total, title);
                                                     });
                        job.ok = true;
                    },
                    [this, outcome, checked](Job &job) {
                        libraryScanned = false;
                        if (!job.ok) {
                            tell(L("LiveArea", "LiveArea"), job.message, false);
                            return;
                        }
                        std::string body;
                        if (outcome->restored.empty() && outcome->failed.empty()) {
                            body = std::to_string(*checked) +
                                   L(" apps checked: all of them are already on the home screen.",
                                     " apps conferidos: todos já aparecem na tela inicial.");
                        } else {
                            if (!outcome->restored.empty()) {
                                body += std::to_string(outcome->restored.size()) +
                                        L(" bubble(s) back:", " bolha(s) de volta:");
                                for (size_t i = 0; i < outcome->restored.size() && i < 8; ++i) body += "\n• " + outcome->restored[i];
                                if (outcome->restored.size() > 8) body += "\n…";
                            }
                            if (!outcome->failed.empty()) {
                                body += std::string(body.empty() ? "" : "\n\n") + L("Not refreshed:", "Não atualizados:");
                                for (size_t i = 0; i < outcome->failed.size() && i < 5; ++i) body += "\n• " + outcome->failed[i];
                            }
                        }
                        if (!outcome->stuck.empty()) {
                            body += L("\n\nOne app was left in ux0:temp/app: move it back to ux0:app in Files.",
                                      "\n\nUm app ficou em ux0:temp/app: mova de volta para ux0:app em Arquivos.");
                        }
                        tell(L("LiveArea", "LiveArea"), body, outcome->failed.empty() && outcome->stuck.empty());
                    },
                    false);
            },
            "refresh-cw");
    }

    void undoOrganize()
    {
        ask(L("Undo the last tidy-up?", "Desfazer a última organização?"),
            L("Moved files go back to where they were and deleted folders are made again.",
              "Os arquivos movidos voltam para onde estavam e as pastas apagadas são recriadas."),
            {L("Undo", "Desfazer"), L("Cancel", "Cancelar")},
            [this](int choice) {
                if (choice != 0) return;
                const auto undone = organize::undo(organizeLog());
                std::string body = std::to_string(undone.files) +
                                   L(" file(s) moved back, ", " arquivo(s) de volta, ") +
                                   std::to_string(undone.folders) +
                                   L(" folder(s) made again.", " pasta(s) recriada(s).");
                for (const std::string &path : undone.failed) {
                    body += "\n" + std::string(L("Not undone: ", "Não desfeito: ")) + path;
                }
                tell(L("Undone", "Desfeito"), body, undone.failed.empty());
                scanOrganize();
            },
            "undo-2");
    }

    void organizeInput()
    {
        if (pressed(backButton())) screen = Screen::Home;
        if (!organized) {
            if (pressed(confirmButton())) scanOrganize();
            if (pressed(Button::Triangle)) {
                openMenu(L("Auto Organize", "Auto Organizar"),
                         {{L("Refresh LiveArea (bring bubbles back)", "Atualizar LiveArea (recuperar bolhas)"),
                           "refresh-cw", true, [this] { refreshLiveArea(); }}});
            }
            return;
        }
        const int count = static_cast<int>(orgRows.size());
        const auto move = [&](int step) {
            int next = orgFocus + step;
            while (next >= 0 && next < count && orgRows[next].finding < 0) {
                next += step;
            }
            if (next >= 0 && next < count) {
                orgFocus = next;
            }
        };
        if (repeated(Button::Up)) move(-1);
        if (repeated(Button::Down)) move(1);
        if (pressed(confirmButton()) && orgFocus < count && orgRows[orgFocus].finding >= 0) {
            organize::Finding &f = report.findings[orgRows[orgFocus].finding];
            if (f.kind == organize::Kind::LooseFile || f.kind == organize::Kind::EmptyFolder) {
                f.selected = !f.selected;
            } else {
                findDataPacks({f});
            }
        }
        if (pressed(Button::Triangle)) {
            openMenu(L("Auto Organize", "Auto Organizar"),
                     {{L("Apply selected", "Aplicar selecionados"), "wand-sparkles", true,
                       [this] { applyOrganize(); }},
                      {L("Find data on GitHub", "Buscar dados no GitHub"), "download",
                       report.count(organize::Kind::MissingData) +
                               report.count(organize::Kind::EmptyData) > 0,
                       [this] {
                           std::vector<organize::Finding> wanting;
                           for (const auto &f : report.findings) {
                               if (f.kind == organize::Kind::MissingData ||
                                   f.kind == organize::Kind::EmptyData) {
                                   wanting.push_back(f);
                               }
                           }
                           findDataPacks(wanting);
                       }},
                      {L("Undo the last tidy-up", "Desfazer a última organização"), "undo-2",
                       fileops::exists(organizeLog()), [this] { undoOrganize(); }},
                      {L("Refresh LiveArea (bring bubbles back)", "Atualizar LiveArea (recuperar bolhas)"),
                       "refresh-cw", true, [this] { refreshLiveArea(); }},
                      {L("Analyze again", "Analisar de novo"), "refresh-cw", true,
                       [this] { scanOrganize(); }}});
        }
    }

    void drawOrganize()
    {
        drawTopBar(L("Auto Organize", "Auto Organizar"));
        if (!organized) {
            card(28, 70, 904, 410);
            g.icon("wand-sparkles", 60, 104, 56, pal::Accent);
            g.text(L("Tidy up the memory card", "Arrume o cartão de memória"), 136, 108, Title,
                   pal::Text);
            const char *points[][2] = {
                {"Loose files at the top of ux0: go to their folder (VPKs to ux0:/vpk, the "
                 "rest to ux0:/download).",
                 "Arquivos soltos na raiz do ux0: vão para a pasta certa (VPKs para ux0:/vpk, "
                 "o resto para ux0:/download)."},
                {"Empty folders inside ux0:/download and ux0:/vpk are deleted; nothing else.",
                 "Pastas vazias dentro de ux0:/download e ux0:/vpk são apagadas; nenhuma outra."},
                {"Every installed app is checked for the data folder it needs. Homebrew data "
                 "can be fetched from its author's GitHub; a port's game files only you have.",
                 "Cada app instalado é conferido pela pasta de dados que ele precisa. Dados de "
                 "homebrew podem vir do GitHub do autor; os arquivos de jogo dos ports só você tem."},
                {"Nothing changes until you confirm, and \u25b3 \u2192 Undo puts it all back.",
                 "Nada muda até você confirmar, e \u25b3 \u2192 Desfazer põe tudo de volta."},
            };
            float y = 176;
            for (const auto &point : points) {
                g.icon("check", 64, y + 2, 20, pal::Accent);
                y += g.paragraph(L(point[0], point[1]), 100, y, Body, pal::Muted, 790, 3) + 12;
            }
            drawHints({{confirmButton(), L("Analyze", "Analisar")}, {backButton(), L("Back", "Voltar")}});
            return;
        }
        g.text(std::to_string(report.findings.size()) + L(" found · ", " encontrado(s) · ") +
                   std::to_string(report.appsChecked) + L(" apps checked", " apps verificados"),
               30, 66, Small, pal::Muted);
        const int count = static_cast<int>(orgRows.size());
        if (count == 0) {
            g.icon("circle-check", 44, ListTop + 18, 40, pal::Good);
            g.text(L("All tidy: nothing to change.", "Tudo arrumado: nada a mudar."), 100,
                   ListTop + 26, Heading, pal::Text);
        }
        drawList(count, orgFocus, orgScroll, 28, ListTop, 904, ListBottom - ListTop,
                 [this](int i, float x, float y, float w, bool focused) {
                     const OrgRow &row = orgRows[i];
                     if (row.finding < 0) {
                         g.text(row.header, x + 4, y + 18, SmallStrong, pal::Faint);
                         return;
                     }
                     const organize::Finding &f = report.findings[row.finding];
                     const bool fixable = f.kind == organize::Kind::LooseFile ||
                                          f.kind == organize::Kind::EmptyFolder;
                     if (fixable) {
                         g.icon(f.selected ? "square-check" : "square", x + 14, y + 12, 22,
                                f.selected ? pal::Accent : pal::Muted);
                     } else {
                         g.icon("triangle-exclamation-point", x + 14, y + 12, 22, pal::Warn);
                     }
                     std::string left, right;
                     if (f.kind == organize::Kind::LooseFile) {
                         left = baseName(f.path);
                         right = "→ " + prettyPath(f.destination);
                     } else if (f.kind == organize::Kind::EmptyFolder) {
                         left = prettyPath(f.path);
                         right = L("delete", "apagar");
                     } else {
                         left = f.appTitle + "  (" + f.titleId + ")";
                         right = (f.kind == organize::Kind::MissingData
                                      ? L("missing ", "falta ")
                                      : L("empty ", "vazia ")) +
                                 prettyPath(f.path);
                     }
                     const int rw = std::min(380, g.textWidth(right, Small));
                     g.text(left, x + 50, y + 12, focused ? BodyStrong : Body, pal::Text,
                            Align::Left, int(w - 90 - rw));
                     g.text(right, x + w - 14, y + 14, Small,
                            fixable ? pal::Muted : pal::Warn, Align::Right, 380);
                 });
        const bool dataRow = orgFocus < static_cast<int>(orgRows.size()) &&
                             orgRows[orgFocus].finding >= 0 &&
                             (report.findings[orgRows[orgFocus].finding].kind ==
                                  organize::Kind::MissingData ||
                              report.findings[orgRows[orgFocus].finding].kind ==
                                  organize::Kind::EmptyData);
        drawHints({{confirmButton(), dataRow ? L("Find data", "Buscar dados")
                                             : L("Select", "Selecionar")},
                   {Button::Triangle, L("Options", "Opções")},
                   {backButton(), L("Back", "Voltar")}});
    }

    // ------------------------------------------------------------ settings & about

    void settingsInput()
    {
        const int count = 7;
        if (repeated(Button::Up) && settingsFocus > 0) --settingsFocus;
        if (repeated(Button::Down) && settingsFocus < count - 1) ++settingsFocus;
        if (pressed(backButton())) screen = Screen::Home;
        const bool change = pressed(confirmButton()) || pressed(Button::Left) || pressed(Button::Right);
        if (!change) {
            return;
        }
        const int step = pressed(Button::Left) ? -1 : 1;
        if (settingsFocus == 0) {
            static const char *const langs[] = {"auto", "pt", "en"};
            int at = 0;
            for (int i = 0; i < 3; ++i) {
                if (settings.language == langs[i]) at = i;
            }
            settings.language = langs[(at + step + 3) % 3];
            settings.applyLanguage();
        } else if (settingsFocus == 1) {
            settings.showHidden = !settings.showHidden;
        } else if (settingsFocus == 2) {
            settings.sort = (settings.sort + step + 4) % 4;
        } else if (settingsFocus == 3) {
            settings.warnInstall = !settings.warnInstall;
        } else if (settingsFocus == 4) {
            if (settings.wallpaper.empty()) {
                tell(L("Wallpaper", "Papel de parede"),
                     L("Pick a picture (PNG, JPG or BMP) in Files, press \u25b3 and choose "
                       "\"Use as wallpaper\".",
                       "Escolha uma imagem (PNG, JPG ou BMP) em Arquivos, aperte \u25b3 e "
                       "escolha \"Usar como papel de parede\"."),
                     true);
            } else {
                ask(L("Remove the wallpaper?", "Tirar o papel de parede?"),
                    L("The usual blue background comes back.", "O fundo azul de sempre volta."),
                    {L("Remove", "Tirar"), L("Cancel", "Cancelar")}, [this](int choice) {
                        if (choice != 0) return;
                        g.clearWallpaper();
                        fs::removeFile(settings.wallpaper);
                        settings.wallpaper.clear();
                        settings.save();
                    });
            }
            return;
        } else if (settingsFocus == 5) {
            togglePlugin();
            return;
        } else if (settingsFocus == 6) {
            const auto gate = service.gate();
            std::vector<MenuItem> items;
            items.push_back({settings.askDevices ? L("Turn off (any device may use the files)",
                                                     "Desligar (qualquer aparelho usa os arquivos)")
                                                 : L("Turn on", "Ligar"),
                             "wifi", true, [this, gate] {
                                 settings.askDevices = !settings.askDevices;
                                 settings.save();
                                 if (gate) gate->setEnabled(settings.askDevices);
                             }});
            const size_t known = gate ? gate->allowedCount() : 0;
            items.push_back({std::string(L("Forget the allowed devices", "Esquecer os aparelhos liberados")) + " (" +
                                 std::to_string(known) + ")",
                             "trash", known > 0, [this, gate] {
                                 if (gate) gate->forgetAll();
                                 say(L("They will ask again.", "Eles vão pedir de novo."));
                             }});
            openMenu(L("Devices on the web page", "Aparelhos na página web"), items);
            return;
        }
        settings.save();
    }

    void drawSettings()
    {
        drawTopBar(L("Settings", "Ajustes"));
        static const char *const sortEn[] = {"Name", "Size", "Date", "Type"};
        static const char *const sortPt[] = {"Nome", "Tamanho", "Data", "Tipo"};
        const struct {
            std::string label, value, about;
        } rows[] = {
            {L("Language", "Idioma"),
             settings.language == "auto" ? L("Automatic (system)", "Automático (sistema)")
             : settings.language == "pt" ? "Português (Brasil)"
                                         : "English",
             L("Automatic follows the Vita's own language.",
               "Automático segue o idioma do próprio Vita.")},
            {L("Hidden files", "Arquivos ocultos"),
             settings.showHidden ? L("Shown", "Visíveis") : L("Hidden", "Escondidos"),
             L("Files and folders whose names start with a dot.",
               "Arquivos e pastas cujo nome começa com ponto.")},
            {L("Sort files by", "Ordenar arquivos por"), L(sortEn[settings.sort], sortPt[settings.sort]),
             L("Folders always come first.", "Pastas sempre vêm primeiro.")},
            {L("Warn before installing apps with extended access",
               "Avisar antes de instalar apps com acesso estendido"),
             settings.warnInstall ? L("On", "Ligado") : L("Off", "Desligado"),
             L("The same warning VitaShell shows.", "O mesmo aviso que o VitaShell mostra.")},
            {L("Wallpaper", "Papel de parede"),
             settings.wallpaper.empty() ? L("None", "Nenhum") : L("Your picture", "Sua imagem"),
             L("In Files, \u25b3 on a picture \u2192 Use as wallpaper.",
               "Em Arquivos, \u25b3 numa imagem \u2192 Usar como papel de parede.")},
            {L("Open when the Vita starts", "Abrir ao ligar o Vita"),
             pluginState.listed ? L("On", "Ligado") : L("Off", "Desligado"),
             L("And games started here come back here when they end.",
               "E jogos abertos daqui voltam para cá quando terminam.")},
            {L("Ask before a new device uses the files", "Confirmar aparelhos novos na página web"),
             settings.askDevices
                 ? std::string(L("On", "Ligado")) + "  ·  " +
                       std::to_string(service.gate() ? service.gate()->allowedCount() : 0) + L(" allowed", " liberado(s)")
                 : std::string(L("Off", "Desligado")),
             L("A phone or computer that opens the page asks here first.",
               "Celular ou computador que abre a página pede aqui antes.")},
        };
        float y = 68;
        for (int i = 0; i < 7; ++i) {
            const float h = 56;
            hit(28, y, 904, h, [this, i] {
                settingsFocus = i;
                inject(confirmButton());
            });
            if (i == settingsFocus) {
                focusBox(28, y, 904, h, 16);
            } else {
                g.round(28, y, 904, h, 16, pal::Card);
            }
            g.text(rows[i].label, 52, y + 6, BodyStrong, pal::Text, Align::Left, 600);
            g.text(rows[i].about, 52, y + 31, Small, pal::Muted, Align::Left, 600);
            g.text(rows[i].value, 900, y + 16, BodyStrong, i == settingsFocus ? pal::Text : pal::Accent,
                   Align::Right);
            y += h + 6;
        }
        drawHints({{confirmButton(), L("Change", "Mudar")}, {backButton(), L("Back", "Voltar")}});
    }

    void drawAbout()
    {
        drawTopBar(L("About", "Sobre"));
        const SDL_Point size = g.imageSize("brand/logo-full.png");
        if (size.x > 0) {
            g.image("brand/logo-full.png", 40, 76, 382 * 1.0f, 262 * 1.0f);
        }
        float y = 80;
        const float x = 452;
        g.text("EXP VITA", x, y, Title, pal::Text);
        g.text(std::string(L("Version ", "Versão ")) + EXPVITA_VERSION, x, y + 42, Body, pal::Muted);
        takeUpdate();
        std::string status;
        Color statusColor = pal::Muted;
        switch (updateState) {
        case UpdateState::Checking: status = L("Looking for updates…", "Procurando atualização…"); break;
        case UpdateState::UpToDate: status = L("Up to date", "Atualizado"); statusColor = pal::Good; break;
        case UpdateState::Available:
            status = std::string(L("Version ", "Versão ")) + updateRelease.version + L(" is out", " disponível");
            statusColor = pal::Warn;
            break;
        case UpdateState::Failed: status = L("Could not look for updates", "Não deu para procurar atualização"); break;
        default: break;
        }
        if (!status.empty()) {
            g.text(status, x + 180, y + 44, Small, statusColor);
        }
        y += 86;
        const char *credits[][2] = {
            {"Web page, server and download engine from 3dsDL by ankushKun (GPLv3).",
             "Página web, servidor e motor de download do 3dsDL, de ankushKun (GPLv3)."},
            {"VPK installer and head.bin from VitaShell by TheFloW (GPLv3).",
             "Instalador de VPK e head.bin do VitaShell, de TheFloW (GPLv3)."},
            {"VitaSDK, SDL2, libcurl, libarchive, Inter (OFL), Lucide icons (ISC), QR Code "
             "generator (MIT).",
             "VitaSDK, SDL2, libcurl, libarchive, Inter (OFL), ícones Lucide (ISC), QR Code "
             "generator (MIT)."},
            {"Shell plugin, PSP reader and updater adapted from VitaOS by Mitchell Vizensky "
             "(GPLv3). Covers and PSP launcher: RetroFlow.",
             "Plugin, leitor de PSP e atualizador adaptados do VitaOS, de Mitchell Vizensky "
             "(GPLv3). Capas e lançador de PSP: RetroFlow."},
            {"Store: VitaHomebrewDB (MIT), NeoVitaDB, PS Vita Alive Store (curation CC BY 4.0). "
             "Game settings for VitaGrafix and PSVshell (Electry).",
             "Loja: VitaHomebrewDB (MIT), NeoVitaDB, PS Vita Alive Store (curadoria CC BY 4.0). "
             "Ajustes de jogo para VitaGrafix e PSVshell (Electry)."},
            {"Free software under the GPLv3: github.com/lordMagmoon/EXPVITA",
             "Software livre sob a GPLv3: github.com/lordMagmoon/EXPVITA"},
        };
        for (const auto &line : credits) {
            y += g.paragraph(L(line[0], line[1]), x, y, Small, pal::Muted, 470, 4) + 12;
        }
        drawHints({{confirmButton(), updateState == UpdateState::Available
                                         ? L("Update", "Atualizar")
                                         : L("Look for updates", "Procurar atualização")},
                   {backButton(), L("Back", "Voltar")}});
    }

    // ------------------------------------------------------------ updates

    static std::string updateFolder() { return platform::dataFolder() + "/update"; }

    static void *updateLoop(void *self)
    {
        State &state = *static_cast<State *>(self);
        std::string json, error;
        update::Release release;
        bool found = false;
        if (http::getToString(update::LatestApi, json, state.service.caFile(), 1u << 20, error)) {
            found = update::parse(json, release);
            if (!found) error = "release";
        } else if (error == "HTTP 404") {
            error.clear(); // nothing published yet: up to date
        }
        std::lock_guard<std::mutex> lock(state.updateMutex);
        state.updateResult = release;
        state.updateErrorResult = error;
        state.updateFound = found;
        state.updateDone = true;
        return nullptr;
    }

    // quiet: the daily look at start, which says something only when there
    // is a newer version; otherwise the person asked, in About.
    void checkForUpdate(bool quiet)
    {
        if (updateState == UpdateState::Checking) return;
        const std::string stamp = platform::dataFolder() + "/update_check.txt";
        const long long now = static_cast<long long>(std::time(nullptr));
        if (quiet) {
            std::string last;
            if (ip.empty() || (fs::readFile(stamp, last) && now - std::atoll(last.c_str()) < 24 * 3600)) {
                return;
            }
        }
        fs::makeDirectories(platform::dataFolder());
        fs::writeFile(stamp, std::to_string(now));
        if (updateThreadStarted) {
            pthread_join(updateThread, nullptr);
            updateThreadStarted = false;
        }
        updateQuiet = quiet;
        updateDone = false;
        updateState = UpdateState::Checking;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, 256 * 1024);
        updateThreadStarted = pthread_create(&updateThread, &attributes, updateLoop, this) == 0;
        pthread_attr_destroy(&attributes);
        if (!updateThreadStarted) updateState = UpdateState::Failed;
    }

    void takeUpdate()
    {
        if (updateState != UpdateState::Checking) return;
        std::lock_guard<std::mutex> lock(updateMutex);
        if (!updateDone) return;
        updateRelease = updateResult;
        updateError = updateErrorResult;
        if (updateFound && update::newer(updateRelease.version, EXPVITA_VERSION)) {
            updateState = UpdateState::Available;
            say(std::string("EXP VITA ") + updateRelease.version +
                L(" is out: About → Update.", " disponível: Sobre → Atualizar."));
        } else if (!updateError.empty()) {
            updateState = UpdateState::Failed;
            if (!updateQuiet) {
                tell(L("Updates", "Atualizações"),
                     L("GitHub could not be reached. Check the Wi-Fi and try again. (",
                       "Não deu para acessar o GitHub. Confira o Wi-Fi e tente de novo. (") +
                         updateError + ")",
                     false);
            }
        } else {
            updateState = UpdateState::UpToDate;
            if (!updateQuiet) say(L("EXP VITA is up to date.", "O EXP VITA está atualizado."));
        }
    }

    void afterUpdate()
    {
        const std::string result = updateFolder() + "/result.txt";
        std::string text;
        if (!fs::readFile(result, text)) return;
        fs::removeFile(result);
        fs::removeFile(updateFolder() + "/EXPVITA.vpk");
        if (text.rfind("ok", 0) == 0) {
            say(std::string(L("Updated to EXP VITA ", "Atualizado para o EXP VITA ")) + EXPVITA_VERSION + ".");
        } else if (text.rfind("nada", 0) != 0) {
            tell(L("The update was not installed", "A atualização não foi instalada"),
                 text + L("\n\nYou can install the new EXPVITA.vpk from VitaShell.",
                          "\n\nVocê pode instalar o EXPVITA.vpk novo pelo VitaShell."),
                 false);
        }
    }

    // The updater travels inside EXP VITA; it is installed (or brought up to
    // date) the first time it is needed. EXP VITA may install it: it is
    // another app.
    bool ensureUpdater(std::string &error)
    {
        const std::string bundled = platform::asset("updater/EXPVITAUPD.vpk");
        if (!fs::fileExists(bundled)) {
            error = L("This EXP VITA has no updater inside.", "Este EXP VITA não tem o atualizador dentro.");
            return false;
        }
        sfo::Values values;
        std::string sfoError;
        if (platform::appInstalled(update::UpdaterTitleId) &&
            sfo::read(platform::mainRoot() + "/app/" + update::UpdaterTitleId + "/sce_sys/param.sfo",
                      values, sfoError) &&
            values.get("APP_VER") == update::appVer(EXPVITA_VERSION)) {
            return true;
        }
        vpk::Info info;
        vpk::Progress progress;
        return vpk::install(bundled, platform::mainRoot() + "/data/pkg", info, progress, error);
    }

    void startUpdate()
    {
        const update::Release release = updateRelease;
        const std::string folder = updateFolder();
        const std::string caFile = service.caFile();
        auto ready = std::make_shared<bool>(false);
        run(L("Downloading EXP VITA ", "Baixando o EXP VITA ") + release.version,
            [release, folder, caFile, ready](Job &job) {
                fs::makeDirectories(folder);
                const std::string file = folder + "/EXPVITA.vpk";
                std::string error;
                if (!http::getToFile(release.vpkUrl, file, caFile, job.cancel,
                                     [&job](uint64_t done, uint64_t total) {
                                         platform::keepAwake();
                                         job.progress(done, total, "EXPVITA.vpk");
                                     },
                                     error)) {
                    job.message = job.cancel ? L("Stopped.", "Interrompido.") : error;
                    return;
                }
                // Unpacked and checked here; the updater only installs it.
                vpk::Info info;
                vpk::Progress progress;
                progress.cancel = &job.cancel;
                progress.report = [&job](const std::string &, uint64_t done, uint64_t total) {
                    job.progress(done, total, L("Preparing", "Preparando"));
                };
                if (!vpk::prepare(file, folder + "/pkg", info, progress, error)) {
                    job.message = error;
                    return;
                }
                if (info.titleId != "EXPV00001") {
                    job.message = L("The download is not EXP VITA.", "O arquivo baixado não é o EXP VITA.");
                    return;
                }
                *ready = true;
                job.ok = true;
            },
            [this, release, ready](Job &job) {
                if (!job.ok || !*ready) {
                    tell(L("Not updated", "Não atualizado"), job.message, false);
                    return;
                }
                std::string error;
                if (!ensureUpdater(error)) {
                    tell(L("Not updated", "Não atualizado"),
                         error + L("\n\nThe new version is ready in ux0:data/EXPVITA/update: install "
                                   "EXPVITA.vpk from VitaShell.",
                                   "\n\nA versão nova está pronta em ux0:data/EXPVITA/update: instale "
                                   "o EXPVITA.vpk pelo VitaShell."),
                         false);
                    return;
                }
                if (!platform::launchUri(std::string("psgm:play?titleid=") + update::UpdaterTitleId, error)) {
                    tell(L("Not updated", "Não atualizado"), error, false);
                    return;
                }
                quit = true; // the updater waits for EXP VITA to close
            });
    }

    void aboutInput()
    {
        takeUpdate();
        if (pressed(backButton())) {
            screen = Screen::Home;
            return;
        }
        if (pressed(confirmButton())) {
            if (updateState == UpdateState::Available) {
                ask(L("Update EXP VITA?", "Atualizar o EXP VITA?"),
                    std::string(L("From ", "Da versão ")) + EXPVITA_VERSION + L(" to ", " para a ") +
                        updateRelease.version +
                        L(". EXP VITA downloads it, closes, and the EXP VITA Updater installs it and "
                          "opens EXP VITA again. Your settings stay.",
                          ". O EXP VITA baixa, fecha, e o EXP VITA Updater instala e abre o EXP VITA "
                          "de novo. Seus ajustes continuam."),
                    {L("Update", "Atualizar"), L("Cancel", "Cancelar")},
                    [this](int choice) {
                        if (choice == 0) startUpdate();
                    },
                    "download");
            } else {
                checkForUpdate(false);
            }
        }
    }

    // ------------------------------------------------------------ overlays

    bool overlayInput()
    {
        if (typing) {
            std::string text;
            const int state = platform::pollTextInput(text);
            if (state != 0) {
                typing = false;
                auto done = std::move(typed);
                typed = nullptr;
                if (state == 1 && done) {
                    done(text);
                }
            }
            return true;
        }
        if (job) {
            if (job->finished) {
                job->join();
                std::unique_ptr<Job> finished = std::move(job);
                if (finished->after) {
                    finished->after(*finished);
                }
            } else if (job->cancellable && pressed(backButton())) {
                job->cancel = true;
            }
            return true;
        }
        if (dialog.open) {
            const int count = static_cast<int>(dialog.buttons.size());
            if (repeated(Button::Left) && dialog.focus > 0) --dialog.focus;
            if (repeated(Button::Right) && dialog.focus < count - 1) ++dialog.focus;
            int chosen = -2;
            if (pressed(confirmButton())) chosen = dialog.focus;
            if (pressed(backButton())) chosen = -1;
            if (chosen != -2) {
                auto done = std::move(dialog.done);
                dialog = Dialog();
                if (done) {
                    done(chosen);
                }
            }
            return true;
        }
        if (menu.open) {
            const int count = static_cast<int>(menu.items.size());
            const auto move = [&](int step) {
                int next = menu.focus;
                for (int tries = 0; tries < count; ++tries) {
                    next = (next + step + count) % count;
                    if (menu.items[next].enabled) {
                        menu.focus = next;
                        return;
                    }
                }
            };
            if (repeated(Button::Up)) move(-1);
            if (repeated(Button::Down)) move(1);
            if (pressed(backButton()) || pressed(Button::Triangle)) {
                menu.open = false;
            } else if (pressed(confirmButton()) && count > 0 && menu.items[menu.focus].enabled) {
                auto action = menu.items[menu.focus].run;
                menu.open = false;
                if (action) {
                    action();
                }
            }
            return true;
        }
        return false;
    }

    void drawOverlays()
    {
        menu.slide = approach(menu.slide, menu.open ? 1.0f : 0.0f, dt, 18);
        if (menu.slide > 0.01f) {
            g.rect(0, 0, Gfx::Width, Gfx::Height, pal::Shade.fade(menu.slide * 0.8f));
            const float w = 340;
            const float x = Gfx::Width - w * menu.slide;
            g.rect(x, 0, w, Gfx::Height, pal::Panel);
            g.rect(x, 0, 1, Gfx::Height, pal::Line);
            if (menu.open) {
                // Touching beside the menu closes it; the panel itself is not
                // the screen under it.
                hit(0, 0, Gfx::Width, Gfx::Height, [this] { inject(backButton()); });
                hit(x, 0, w, Gfx::Height, nullptr);
            }
            g.text(menu.title, x + 26, 26, Heading, pal::Text, Align::Left, int(w - 52));
            // Items from y 76 to the bottom; a long list scrolls with the focus.
            const float listTop = 76, listBottom = Gfx::Height - 12, itemH = 48;
            const float total = menu.items.size() * itemH;
            const float wanted = std::max(0.0f, std::min(menu.focus * itemH - (listBottom - listTop) / 2 + itemH / 2,
                                                         total - (listBottom - listTop)));
            menu.scroll = approach(menu.scroll, wanted, dt);
            SDL_Rect menuClip{static_cast<int>(x), static_cast<int>(listTop) - 4, static_cast<int>(w),
                              static_cast<int>(listBottom - listTop) + 8};
            SDL_RenderSetClipRect(g.renderer(), &menuClip);
            float y = listTop - menu.scroll;
            for (int i = 0; i < static_cast<int>(menu.items.size()); ++i) {
                if (y + itemH < listTop - 4 || y > listBottom) {
                    y += itemH;
                    continue;
                }
                const MenuItem &item = menu.items[i];
                const Color color = item.enabled ? pal::Text : pal::Faint;
                if (i == menu.focus && menu.open) {
                    focusBox(x + 14, y, w - 28, 44, 12);
                }
                if (menu.open && item.enabled && y >= listTop - 4 && y + 44 <= listBottom + 4) {
                    hit(x + 14, y, w - 28, 44, [this, i] {
                        menu.focus = i;
                        inject(confirmButton());
                    });
                }
                g.icon(item.icon, x + 30, y + 12, 20, i == menu.focus ? pal::Text : (item.enabled ? pal::Muted : pal::Faint));
                g.text(item.label, x + 64, y + 11, i == menu.focus ? BodyStrong : Body, color,
                       Align::Left, int(w - 90));
                y += 48;
            }
            SDL_RenderSetClipRect(g.renderer(), nullptr);
            if (total > listBottom - listTop) {
                const float track = listBottom - listTop;
                const float thumb = std::max(24.0f, track * track / total);
                const float ty = listTop + (track - thumb) * menu.scroll / std::max(1.0f, total - track);
                g.round(x + w - 8, ty, 4, thumb, 2, rgb(255, 255, 255, 110));
            }
        }

        if (dialog.open) {
            g.rect(0, 0, Gfx::Width, Gfx::Height, pal::Shade);
            const float w = 600;
            const auto lines = g.wrap(dialog.body, Body, int(w - 72));
            const float bodyH = lines.size() * g.lineHeight(Body) * 1.35f;
            const float h = 150 + bodyH;
            const float x = (Gfx::Width - w) / 2, y = (Gfx::Height - h) / 2;
            hit(0, 0, Gfx::Width, Gfx::Height, nullptr); // the screen under it waits
            g.glow(x, y, w, h, 22, rgb(0, 0, 0), 18);
            g.round(x, y, w, h, 22, rgb(16, 30, 58, 252));
            g.outline(x, y, w, h, 22, 1, pal::Line);
            float tx = x + 36;
            if (!dialog.icon.empty()) {
                g.icon(dialog.icon, tx, y + 28, 28, dialog.iconColor);
                tx += 42;
            }
            g.text(dialog.title, tx, y + 30, Heading, pal::Text, Align::Left, int(w - 80));
            g.paragraph(dialog.body, x + 36, y + 76, Body, pal::Muted, int(w - 72), 20);
            float bx = x + w - 28;
            for (int i = static_cast<int>(dialog.buttons.size()) - 1; i >= 0; --i) {
                const std::string &label = dialog.buttons[i];
                const float bw = std::max(120, g.textWidth(label, BodyStrong) + 44);
                bx -= bw;
                hit(bx, y + h - 70, bw, 50, [this, i] {
                    dialog.focus = i;
                    inject(confirmButton());
                });
                if (i == dialog.focus) {
                    g.glow(bx, y + h - 66, bw, 42, 21, rgb(255, 255, 255), 6);
                    g.round(bx, y + h - 66, bw, 42, 21, rgb(255, 255, 255));
                    g.text(label, bx + bw / 2, y + h - 56, BodyStrong, rgb(10, 20, 40), Align::Center);
                } else {
                    g.round(bx, y + h - 66, bw, 42, 21, pal::CardHover);
                    g.text(label, bx + bw / 2, y + h - 56, Body, pal::Text, Align::Center);
                }
                bx -= 12;
            }
        }

        jobShown = approach(jobShown, job ? 1.0f : 0.0f, dt, 20);
        if (job) {
            g.rect(0, 0, Gfx::Width, Gfx::Height, pal::Shade.fade(jobShown));
            const float w = 600, h = 190;
            const float x = (Gfx::Width - w) / 2, y = (Gfx::Height - h) / 2;
            hit(0, 0, Gfx::Width, Gfx::Height, nullptr);
            if (job->cancellable) {
                hit(x + w - 170, y + 128, 150, 48, [this] { inject(backButton()); });
            }
            g.round(x, y, w, h, 22, rgb(16, 30, 58, 252));
            g.outline(x, y, w, h, 22, 1, pal::Line);
            uint64_t done = 0, total = 0;
            std::string label;
            job->read(done, total, label);
            g.text(job->title, x + 36, y + 30, Heading, pal::Text);
            g.text(label, x + 36, y + 70, Small, pal::Muted, Align::Left, int(w - 72));
            const float part = total > 0 ? float(done) / float(total) : 0.0f;
            if (total > 0) {
                g.bar(x + 36, y + 106, w - 72, 8, part, rgb(255, 255, 255, 30), pal::Accent);
                g.text(std::to_string(static_cast<int>(part * 100)) + "%", x + 36, y + 126,
                       SmallStrong, pal::Text);
            } else {
                // Indeterminate: a moving segment.
                const float t = std::fmod(float(now) * 0.7f, 1.0f);
                g.round(x + 36, y + 106, w - 72, 8, 4, rgb(255, 255, 255, 30));
                g.round(x + 36 + (w - 72 - 140) * t, y + 106, 140, 8, 4, pal::Accent);
            }
            if (job->cancellable) {
                drawGlyph(backButton(), x + w - 150, y + 140);
                g.text(job->cancel ? L("Stopping…", "Parando…") : L("Cancel", "Cancelar"),
                       x + w - 116, y + 143, Small, pal::Muted);
            }
        }

        if (typing) {
            g.rect(0, 0, Gfx::Width, Gfx::Height, pal::Shade);
            g.text(L("Type on the Vita's keyboard…", "Digite no teclado do Vita…"), Gfx::Width / 2,
                   Gfx::Height / 2 - 12, Heading, pal::Text, Align::Center);
        }

        if (now < toast.until && !toast.text.empty()) {
            const float alpha = std::min(1.0f, float(toast.until - now) * 3);
            const int tw = std::min(720, g.textWidth(toast.text, Body));
            const float w = tw + 76, x = (Gfx::Width - w) / 2, y = 448;
            g.round(x, y, w, 44, 22, rgb(20, 36, 66, static_cast<uint8_t>(245 * alpha)));
            g.icon(toast.good ? "circle-check" : "circle-x", x + 18, y + 12, 20,
                   (toast.good ? pal::Good : pal::Bad).fade(alpha));
            g.text(toast.text, x + 50, y + 11, Body, pal::Text.fade(alpha), Align::Left, 720);
        }
    }

    // ------------------------------------------------------------ frame

    void frame(uint32_t buttons, double seconds)
    {
        now += seconds;
        dt = std::max(1.0 / 240, std::min(seconds, 0.1));
        takeInspected();
        takeVpkScan();
        takeStore(); // the catalogs read at start, for the Ports tab
        player.update();
        if (screen != lastScreen) {
            // Back home: the VPK count may have changed while away.
            if (screen == Screen::Home) {
                vpksScanned = false;
            }
            lastScreen = screen;
        }
        input.update(buttons, seconds);
        handleTouch();
        input.pressed |= injected;
        input.repeated |= injected;
        injected = 0;
        hits.clear();
        if (now - lastPoll > 1.0) {
            lastPoll = now;
            ip = platform::ipAddress();
            clock = platform::clockText();
            askAboutDevice();
            // VPKs the web page asked to install.
            for (const std::string &path : service.takeInstallRequests()) {
                if (!job && !dialog.open) {
                    installVpk(path);
                    break;
                }
            }
        }
        platform::keepAwake();
        frameAverage = frameAverage * 0.95 + seconds * 0.05;
        if (pressed(Button::Select)) {
            showPerf = !showPerf;
        }

        if (!overlayInput()) {
            switch (screen) {
            case Screen::Home: homeInput(); break;
            case Screen::Games: gamesInput(); break;
            case Screen::GameInfo: detailInput(); break;
            case Screen::Viewer: viewerInput(); break;
            case Screen::Player: playerInput(); break;
            case Screen::Store: storeInput(); break;
            case Screen::Files: filesInput(); break;
            case Screen::Downloads: downloadsInput(); break;
            case Screen::Receive:
                if (pressed(backButton())) screen = Screen::Home;
                if (pressed(Button::Square)) toggleFtp();
                break;
            case Screen::Install: installInput(); break;
            case Screen::Organize: organizeInput(); break;
            case Screen::Settings: settingsInput(); break;
            case Screen::About: aboutInput(); break;
            }
        }

        g.background();
        switch (screen) {
        case Screen::Home: drawHome(); break;
        case Screen::Games: drawGames(); break;
        case Screen::GameInfo: drawGameInfo(); break;
        case Screen::Viewer: drawViewer(); break;
        case Screen::Player: drawPlayer(); break;
        case Screen::Store: drawStore(); break;
        case Screen::Files: drawFiles(); break;
        case Screen::Downloads: drawDownloads(); break;
        case Screen::Receive: drawReceive(); break;
        case Screen::Install: drawInstall(); break;
        case Screen::Organize: drawOrganize(); break;
        case Screen::Settings: drawSettings(); break;
        case Screen::About: drawAbout(); break;
        }
        drawOverlays();
        if (showPerf) {
            char text[96];
            std::snprintf(text, sizeof(text), "%.0f fps  %.1f ms  %u draws  %s",
                          frameAverage > 0 ? 1.0 / frameAverage : 0.0,
                          frameAverage * 1000.0, g.drawCalls(), g.rendererName().c_str());
            const int w = g.textWidth(text, SmallStrong) + 24;
            g.round(Gfx::Width / 2 - w / 2, 8, w, 28, 14, rgb(0, 0, 0, 200));
            g.text(text, Gfx::Width / 2, 13, SmallStrong, pal::Warn, Align::Center);
        }
        g.endFrame();
    }
};

App::App(Gfx &gfx, app::Service &service) : state_(new State(gfx, service)) {}
App::~App() = default;

void App::frame(uint32_t buttons, double seconds) { state_->frame(buttons, seconds); }
bool App::wantsQuit() const { return state_->quit; }

void App::openScreen(const std::string &name)
{
    const struct {
        const char *name;
        Screen screen;
    } screens[] = {{"home", Screen::Home},         {"files", Screen::Files},
                   {"downloads", Screen::Downloads}, {"receive", Screen::Receive},
                   {"install", Screen::Install},   {"games", Screen::Games}, {"store", Screen::Store},   {"organize", Screen::Organize},
                   {"settings", Screen::Settings}, {"about", Screen::About}};
    for (const auto &s : screens) {
        if (name == s.name) {
            state_->go(s.screen);
        }
    }
}

} // namespace ui
