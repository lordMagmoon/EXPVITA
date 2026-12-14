#include "ftp_server.hpp"

#include "file_ops.hpp"
#include "fs_util.hpp"
#include "socket_wait.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <memory>
#include <sstream>

namespace net {

namespace {

constexpr int MaxClients = 6;

int sendFlags()
{
#ifdef MSG_NOSIGNAL
    return MSG_NOSIGNAL;
#else
    return 0;
#endif
}

void closeFd(int &fd)
{
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}

bool sendAll(int fd, const char *data, size_t size)
{
    while (size > 0) {
        pollfd p{fd, POLLOUT, 0};
        if (waitSockets(&p, 1, 30000, 20) <= 0) return false;
        const ssize_t sent = send(fd, data, size, sendFlags());
        if (sent <= 0) return false;
        data += sent;
        size -= static_cast<size_t>(sent);
    }
    return true;
}

bool reply(int fd, const std::string &line)
{
    const std::string text = line + "\r\n";
    return sendAll(fd, text.data(), text.size());
}

std::string upper(std::string text)
{
    for (char &c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

// "Dec 14 17:30" (this year) or "Dec 14  2025".
std::string listTime(int64_t seconds)
{
    static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const time_t t = static_cast<time_t>(seconds > 0 ? seconds : 0);
    struct tm parts {};
    gmtime_r(&t, &parts);
    const time_t now = std::time(nullptr);
    struct tm today {};
    gmtime_r(&now, &today);
    char text[32];
    if (parts.tm_year == today.tm_year) {
        std::snprintf(text, sizeof text, "%s %2d %02d:%02d", months[parts.tm_mon], parts.tm_mday, parts.tm_hour,
                      parts.tm_min);
    } else {
        std::snprintf(text, sizeof text, "%s %2d  %d", months[parts.tm_mon], parts.tm_mday, parts.tm_year + 1900);
    }
    return text;
}

std::string factTime(int64_t seconds)
{
    const time_t t = static_cast<time_t>(seconds > 0 ? seconds : 0);
    struct tm parts {};
    gmtime_r(&t, &parts);
    char text[32];
    std::snprintf(text, sizeof text, "%04d%02d%02d%02d%02d%02d", parts.tm_year + 1900, parts.tm_mon + 1,
                  parts.tm_mday, parts.tm_hour, parts.tm_min, parts.tm_sec);
    return text;
}

struct ClientArg {
    FtpServer *server;
    int fd;
    std::string from;
};

} // namespace

FtpServer::~FtpServer() { stop(); }

std::string FtpServer::join(const std::string &cwd, const std::string &argument)
{
    std::string path;
    if (argument.empty()) {
        path = cwd;
    } else if (argument[0] == '/') {
        path = argument;
    } else if (argument.find(':') != std::string::npos &&
               argument.find(':') < argument.find('/')) {
        path = "/" + argument; // "ux0:/data", as some clients send it
    } else {
        path = cwd + "/" + argument;
    }
    // Clean ".", ".." and doubled slashes.
    std::vector<std::string> parts;
    std::stringstream in(path);
    std::string part;
    while (std::getline(in, part, '/')) {
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
            continue;
        }
        parts.push_back(part);
    }
    std::string out;
    for (const std::string &p : parts) out += "/" + p;
    return out.empty() ? "/" : out;
}

std::string FtpServer::resolve(const std::vector<FtpRoot> &roots, const std::string &ftpPath, FtpRoot *root)
{
    if (ftpPath.size() < 2 || ftpPath[0] != '/') return "";
    const size_t slash = ftpPath.find('/', 1);
    const std::string first = ftpPath.substr(1, slash == std::string::npos ? std::string::npos : slash - 1);
    for (const FtpRoot &r : roots) {
        if (r.name == first || r.name == first + ":") {
            if (root != nullptr) *root = r;
            std::string rest = slash == std::string::npos ? "" : ftpPath.substr(slash);
            std::string base = r.path;
            while (!base.empty() && base.back() == '/') base.pop_back();
            // "ux0:" + "/data" is "ux0:/data" on the Vita; a PC folder joins the same way.
            return rest.empty() ? r.path : base + rest;
        }
    }
    return "";
}

bool FtpServer::start(const FtpConfig &config, std::string &error)
{
    if (listener_ >= 0) return true;
    config_ = config;
    stopping_ = false;
    listener_ = socket(AF_INET, SOCK_STREAM, 0);
    if (listener_ < 0) {
        error = "socket";
        return false;
    }
    const int on = 1;
    setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(config.port);
    if (bind(listener_, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
        listen(listener_, 4) != 0) {
        error = "Port " + std::to_string(config.port) + ": " + std::strerror(errno);
        closeFd(listener_);
        return false;
    }
    socklen_t length = sizeof(address);
    port_ = getsockname(listener_, reinterpret_cast<sockaddr *>(&address), &length) == 0 ? ntohs(address.sin_port)
                                                                                          : config.port;
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 128 * 1024);
    const bool started = pthread_create(&thread_, &attributes, acceptLoop, this) == 0;
    pthread_attr_destroy(&attributes);
    if (!started) {
        error = "thread";
        closeFd(listener_);
        return false;
    }
    return true;
}

void FtpServer::stop()
{
    if (listener_ < 0) return;
    stopping_ = true;
    pthread_join(thread_, nullptr);
    closeFd(listener_);
    // The clients notice stopping_ within a quarter of a second.
    for (int i = 0; i < 80 && clients_.load() > 0; ++i) usleep(50 * 1000);
}

void *FtpServer::acceptLoop(void *self)
{
    FtpServer &server = *static_cast<FtpServer *>(self);
    while (!server.stopping_) {
        pollfd p{server.listener_, POLLIN, 0};
        if (waitSockets(&p, 1, 250, 20) <= 0) continue;
        sockaddr_in peer{};
        socklen_t length = sizeof(peer);
        const int client = accept(server.listener_, reinterpret_cast<sockaddr *>(&peer), &length);
        if (client < 0) continue;
        const std::string from = inet_ntoa(peer.sin_addr);
        if (server.clients_.load() >= MaxClients) {
            reply(client, "421 Too many connections.");
            close(client);
            continue;
        }
        if (server.config_.allow && !server.config_.allow(from)) {
            reply(client, "421 Choose Allow on the Vita (EXP VITA asks now), then connect again.");
            close(client);
            continue;
        }
        ++server.clients_;
        auto *arg = new ClientArg{&server, client, from};
        pthread_t thread;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, 256 * 1024);
        pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&thread, &attributes, clientLoop, arg) != 0) {
            --server.clients_;
            close(client);
            delete arg;
        }
        pthread_attr_destroy(&attributes);
    }
    return nullptr;
}

void *FtpServer::clientLoop(void *raw)
{
    std::unique_ptr<ClientArg> arg(static_cast<ClientArg *>(raw));
    arg->server->serve(arg->fd, arg->from);
    close(arg->fd);
    --arg->server->clients_;
    return nullptr;
}

void FtpServer::serve(int control, const std::string &)
{
    reply(control, "220 EXP VITA FTP ready.");
    std::string cwd = "/", buffer, renameFrom;
    int passive = -1;
    uint64_t restart = 0;
    const std::vector<FtpRoot> roots = config_.roots ? config_.roots() : std::vector<FtpRoot>();
    std::vector<char> chunk(256 * 1024);

    // The data connection the client opens to the passive port.
    auto acceptData = [&](int &data) -> bool {
        if (passive < 0) return false;
        pollfd p{passive, POLLIN, 0};
        const bool ready = waitSockets(&p, 1, 15000, 20) > 0;
        data = ready ? accept(passive, nullptr, nullptr) : -1;
        closeFd(passive);
        return data >= 0;
    };
    auto writable = [&](const FtpRoot &root, const std::string &real) {
        if (real.empty()) {
            reply(control, "550 Not on a memory card.");
            return false;
        }
        if (root.readOnly) {
            reply(control, "550 This partition is read-only.");
            return false;
        }
        return true;
    };

    while (!stopping_) {
        // One command line.
        size_t end;
        while ((end = buffer.find('\n')) == std::string::npos) {
            pollfd p{control, POLLIN, 0};
            const int ready = waitSockets(&p, 1, 250, 20);
            if (stopping_) return;
            if (ready <= 0) continue;
            char in[1024];
            const ssize_t got = recv(control, in, sizeof in, 0);
            if (got <= 0) {
                closeFd(passive);
                return;
            }
            buffer.append(in, static_cast<size_t>(got));
            if (buffer.size() > 8192) return;
        }
        std::string line = buffer.substr(0, end);
        buffer.erase(0, end + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t space = line.find(' ');
        const std::string command = upper(line.substr(0, space));
        const std::string argument = space == std::string::npos ? "" : line.substr(space + 1);

        if (command == "USER") {
            reply(control, "331 Any password.");
        } else if (command == "PASS") {
            reply(control, "230 Welcome.");
        } else if (command == "SYST") {
            reply(control, "215 UNIX Type: L8");
        } else if (command == "FEAT") {
            reply(control, "211-Features:");
            reply(control, " UTF8");
            reply(control, " SIZE");
            reply(control, " MDTM");
            reply(control, " REST STREAM");
            reply(control, " EPSV");
            reply(control, " MLSD");
            reply(control, "211 End");
        } else if (command == "OPTS") {
            reply(control, "200 OK.");
        } else if (command == "NOOP") {
            reply(control, "200 OK.");
        } else if (command == "TYPE" || command == "MODE" || command == "STRU") {
            reply(control, "200 OK.");
        } else if (command == "PWD" || command == "XPWD") {
            reply(control, "257 \"" + cwd + "\" is the current folder.");
        } else if (command == "CWD" || command == "XCWD" || command == "CDUP") {
            const std::string target = join(cwd, command == "CDUP" ? ".." : argument);
            const std::string real = resolve(roots, target, nullptr);
            if (target == "/" || (!real.empty() && fileops::isFolder(real))) {
                cwd = target;
                reply(control, "250 OK.");
            } else {
                reply(control, "550 No such folder.");
            }
        } else if (command == "PASV" || command == "EPSV") {
            closeFd(passive);
            passive = socket(AF_INET, SOCK_STREAM, 0);
            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_ANY);
            address.sin_port = 0;
            socklen_t length = sizeof(address);
            if (passive < 0 || bind(passive, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
                listen(passive, 1) != 0 ||
                getsockname(passive, reinterpret_cast<sockaddr *>(&address), &length) != 0) {
                closeFd(passive);
                reply(control, "425 No passive port.");
                continue;
            }
            const unsigned port = ntohs(address.sin_port);
            if (command == "EPSV") {
                reply(control, "229 Entering Extended Passive Mode (|||" + std::to_string(port) + "|)");
            } else {
                // This end of the control connection is the address to give.
                sockaddr_in mine{};
                socklen_t mineLength = sizeof(mine);
                getsockname(control, reinterpret_cast<sockaddr *>(&mine), &mineLength);
                const uint32_t ip = ntohl(mine.sin_addr.s_addr);
                char text[96];
                std::snprintf(text, sizeof text, "227 Entering Passive Mode (%u,%u,%u,%u,%u,%u).", (ip >> 24) & 255,
                              (ip >> 16) & 255, (ip >> 8) & 255, ip & 255, port >> 8, port & 255);
                reply(control, text);
            }
        } else if (command == "LIST" || command == "NLST" || command == "MLSD") {
            // "LIST -la" and the like: options are ignored.
            std::string target = argument;
            while (!target.empty() && target[0] == '-') {
                const size_t next = target.find(' ');
                target = next == std::string::npos ? "" : target.substr(next + 1);
            }
            const std::string path = join(cwd, target);
            std::string listing;
            const bool names = command == "NLST", facts = command == "MLSD";
            if (path == "/") {
                for (const FtpRoot &r : roots) {
                    if (names) listing += r.name + "\r\n";
                    else if (facts) listing += "type=dir; " + r.name + "\r\n";
                    else listing += "drwxr-xr-x 1 vita vita 0 Jan  1  2020 " + r.name + "\r\n";
                }
            } else {
                const std::string real = resolve(roots, path, nullptr);
                bool ok = false;
                const auto entries = real.empty() ? std::vector<fs::Entry>() : fs::listEntries(real, &ok, true, true);
                if (!ok) {
                    reply(control, "550 No such folder.");
                    closeFd(passive);
                    continue;
                }
                for (const fs::Entry &e : entries) {
                    const int64_t size = e.folder ? 0 : std::max<int64_t>(0, e.size);
                    if (names) {
                        listing += e.name + "\r\n";
                    } else if (facts) {
                        listing += std::string("type=") + (e.folder ? "dir" : "file") + ";size=" +
                                   std::to_string(size) + ";modify=" + factTime(e.modified) + "; " + e.name + "\r\n";
                    } else {
                        listing += std::string(e.folder ? "d" : "-") + "rwxr-xr-x 1 vita vita " +
                                   std::to_string(size) + " " + listTime(e.modified) + " " + e.name + "\r\n";
                    }
                }
            }
            int data = -1;
            reply(control, "150 Here it comes.");
            if (!acceptData(data)) {
                reply(control, "425 No data connection.");
                continue;
            }
            const bool sent = sendAll(data, listing.data(), listing.size());
            closeFd(data);
            reply(control, sent ? "226 Done." : "426 Stopped.");
        } else if (command == "RETR") {
            const std::string real = resolve(roots, join(cwd, argument), nullptr);
            std::ifstream file(real, std::ios::binary);
            if (real.empty() || !file || fileops::isFolder(real)) {
                reply(control, "550 No such file.");
                closeFd(passive);
                restart = 0;
                continue;
            }
            file.seekg(static_cast<std::streamoff>(restart));
            restart = 0;
            int data = -1;
            reply(control, "150 Sending.");
            if (!acceptData(data)) {
                reply(control, "425 No data connection.");
                continue;
            }
            bool ok = true;
            while (ok && file && !stopping_) {
                file.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
                const std::streamsize got = file.gcount();
                if (got <= 0) break;
                ok = sendAll(data, chunk.data(), static_cast<size_t>(got));
            }
            closeFd(data);
            reply(control, ok && !stopping_ ? "226 Done." : "426 Stopped.");
        } else if (command == "STOR" || command == "APPE") {
            FtpRoot root;
            const std::string real = resolve(roots, join(cwd, argument), &root);
            if (!writable(root, real)) {
                closeFd(passive);
                continue;
            }
            const bool append = command == "APPE" || restart > 0;
            FILE *file = std::fopen(real.c_str(), append ? "ab" : "wb");
            restart = 0;
            if (file == nullptr) {
                reply(control, "550 Cannot write there.");
                closeFd(passive);
                continue;
            }
            int data = -1;
            reply(control, "150 Go on.");
            if (!acceptData(data)) {
                std::fclose(file);
                reply(control, "425 No data connection.");
                continue;
            }
            bool ok = true;
            while (!stopping_) {
                pollfd p{data, POLLIN, 0};
                const int ready = waitSockets(&p, 1, 60000, 20);
                if (ready <= 0) {
                    ok = false;
                    break;
                }
                const ssize_t got = recv(data, chunk.data(), chunk.size(), 0);
                if (got == 0) break;
                if (got < 0 || std::fwrite(chunk.data(), 1, static_cast<size_t>(got), file) != static_cast<size_t>(got)) {
                    ok = false;
                    break;
                }
            }
            closeFd(data);
            ok = std::fclose(file) == 0 && ok && !stopping_;
            if (config_.changed) config_.changed(real);
            reply(control, ok ? "226 Saved." : "451 Not saved whole.");
        } else if (command == "REST") {
            restart = std::strtoull(argument.c_str(), nullptr, 10);
            reply(control, "350 Restarting at " + std::to_string(restart) + ".");
        } else if (command == "DELE") {
            FtpRoot root;
            const std::string real = resolve(roots, join(cwd, argument), &root);
            if (!writable(root, real)) continue;
            if (fs::removeFile(real)) {
                if (config_.changed) config_.changed(real);
                reply(control, "250 Deleted.");
            } else {
                reply(control, "550 Not deleted.");
            }
        } else if (command == "MKD" || command == "XMKD") {
            FtpRoot root;
            const std::string target = join(cwd, argument);
            const std::string real = resolve(roots, target, &root);
            if (!writable(root, real)) continue;
            if (fs::makeDirectories(real)) {
                if (config_.changed) config_.changed(real);
                reply(control, "257 \"" + target + "\" made.");
            } else {
                reply(control, "550 Not made.");
            }
        } else if (command == "RMD" || command == "XRMD") {
            FtpRoot root;
            const std::string real = resolve(roots, join(cwd, argument), &root);
            if (!writable(root, real)) continue;
            struct Quiet : fileops::Observer {
                bool cancelRequested() override { return false; }
            } quiet;
            uint64_t done = 0;
            if (fileops::isFolder(real) && fileops::remove(real, quiet, done, 0).status == fileops::Status::Ok) {
                if (config_.changed) config_.changed(real);
                reply(control, "250 Deleted.");
            } else {
                reply(control, "550 Not deleted.");
            }
        } else if (command == "RNFR") {
            FtpRoot root;
            renameFrom = resolve(roots, join(cwd, argument), &root);
            if (!writable(root, renameFrom)) {
                renameFrom.clear();
                continue;
            }
            if (!fileops::exists(renameFrom)) {
                reply(control, "550 No such file.");
                renameFrom.clear();
                continue;
            }
            reply(control, "350 Now RNTO.");
        } else if (command == "RNTO") {
            FtpRoot root;
            const std::string to = resolve(roots, join(cwd, argument), &root);
            std::string error;
            if (renameFrom.empty()) {
                reply(control, "503 RNFR first.");
            } else if (!writable(root, to)) {
            } else if (fileops::move(renameFrom, to, error)) {
                if (config_.changed) {
                    config_.changed(renameFrom);
                    config_.changed(to);
                }
                reply(control, "250 Renamed.");
            } else {
                reply(control, "550 " + error);
            }
            renameFrom.clear();
        } else if (command == "SIZE") {
            const std::string real = resolve(roots, join(cwd, argument), nullptr);
            const int64_t size = real.empty() ? -1 : fs::fileSize(real);
            reply(control, size >= 0 && !fileops::isFolder(real) ? "213 " + std::to_string(size) : "550 No such file.");
        } else if (command == "MDTM") {
            const std::string real = resolve(roots, join(cwd, argument), nullptr);
            reply(control, !real.empty() && fileops::exists(real) ? "213 " + factTime(fs::modifiedTime(real))
                                                                  : "550 No such file.");
        } else if (command == "QUIT") {
            reply(control, "221 Bye.");
            break;
        } else {
            reply(control, "502 Not done here.");
        }
    }
    closeFd(passive);
}

} // namespace net
