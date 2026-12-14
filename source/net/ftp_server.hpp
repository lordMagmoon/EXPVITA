#pragma once

// A small FTP server (passive mode) for FileZilla, WinSCP and phones' file
// managers, on port 1337 as VitaShell's. Paths look like VitaShell's:
// "/ux0:/data/...", and "/" lists the memory cards.
//
// Commands: USER PASS SYST FEAT OPTS PWD CWD CDUP TYPE MODE STRU NOOP PASV
// EPSV LIST NLST MLSD RETR (with REST) STOR APPE DELE MKD RMD RNFR RNTO
// SIZE MDTM QUIT. No login is needed; who may connect is decided by allow
// (the same devices question as the web page).

#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <pthread.h>
#include <string>
#include <vector>

namespace net {

struct FtpRoot {
    std::string name; // "ux0:"
    std::string path; // what to open: "ux0:" on the Vita, a folder on a PC
    bool readOnly = false;
};

struct FtpConfig {
    unsigned short port = 1337;
    std::function<std::vector<FtpRoot>()> roots;
    // Whether the device at an address may connect now; asked on connect.
    std::function<bool(const std::string &from)> allow;
    // Each path written, made, renamed (both ends) or removed.
    std::function<void(const std::string &path)> changed;
};

class FtpServer {
public:
    FtpServer() = default;
    ~FtpServer();
    FtpServer(const FtpServer &) = delete;
    FtpServer &operator=(const FtpServer &) = delete;

    bool start(const FtpConfig &config, std::string &error);
    void stop();
    bool running() const { return listener_ >= 0; }
    unsigned short port() const { return port_; }
    int clients() const { return clients_.load(); }

    // FTP path ("/ux0:/data/x") -> a path to open, "" when outside the cards.
    // root is set to the card it is on.
    static std::string resolve(const std::vector<FtpRoot> &roots, const std::string &ftpPath, FtpRoot *root);
    // cwd + argument -> a clean FTP path ("/", "/ux0:", "/ux0:/data").
    static std::string join(const std::string &cwd, const std::string &argument);

private:
    static void *acceptLoop(void *self);
    static void *clientLoop(void *arg);
    void serve(int client, const std::string &from);

    FtpConfig config_;
    int listener_ = -1;
    unsigned short port_ = 0;
    pthread_t thread_{};
    std::atomic<bool> stopping_{false};
    std::atomic<int> clients_{0};
};

} // namespace net
