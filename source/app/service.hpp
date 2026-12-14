#pragma once

// The part of EXP VITA that does the work, with no screen: the web page's
// server on one thread, the downloads of the links it receives on another,
// and a short list of what happened for the screen to show. The same code
// runs on the Vita (source/vita/main.cpp) and on a PC (host/main_host.cpp).

#include "devices.hpp"
#include "ftp_server.hpp"
#include <memory>
#include "remote_server.hpp"

#include <pthread.h>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace app {

struct Config {
    std::string root;        // "ux0:" on the Vita, any folder on a PC
    std::string downloads;   // where links are saved, ending with '/'
    std::string caFile;      // PEM bundle for HTTPS, "" for curl's own
    std::string stagingFolder;
    std::vector<net::Place> places;
    unsigned short port = 80;
    unsigned short fallbackPort = 8080;
    std::string version = "0.1.0";
    std::function<int64_t()> freeSpace;  // bytes, -1 when unknown
    std::function<int64_t()> totalSpace; // bytes, -1 when unknown
    // Where the download history is kept between runs; "" keeps none.
    std::string historyFile;
    // Where the queue is kept, so it goes on after EXP VITA is opened
    // again; "" keeps none.
    std::string queueFile;
    // When set, a device asks on the Vita before it can use the files.
    std::shared_ptr<devices::Gate> gate;
};

// One finished download, newest first in Service::history().
struct HistoryEntry {
    std::string url;
    std::string name;
    std::string path;  // where it was saved, when it was
    std::string error; // why it failed, when it did
    bool ok = false;
    int64_t time = 0; // seconds since 1970
};

// One line of the activity list.
struct Activity {
    enum class Kind { Upload, Sent, Download };
    enum class State { Running, Done, Failed };
    Kind kind = Kind::Upload;
    State state = State::Running;
    std::string name;   // the file's name
    std::string detail; // where it went, or what went wrong
    uint64_t done = 0;
    uint64_t total = 0; // 0 while unknown
    uint32_t id = 0;
};

class Service {
public:
    Service() = default;
    ~Service();
    Service(const Service &) = delete;
    Service &operator=(const Service &) = delete;

    // Opens the port and starts both threads. False, with a reason, when
    // the page cannot listen.
    bool start(const Config &config, std::string &error);
    // Stops the threads; a download in progress is given up.
    void stop();

    unsigned short port() const { return receiver_.webPort(); }
    // Why the page is not on the port asked for, or "" when it is.
    std::string portNote() const { return portNote_; }
    // The newest first, at most MaxActivities.
    std::vector<Activity> activities() const;
    size_t queued() const;
    std::vector<std::string> queuedLinks() const;

    // A link typed on the console: downloaded like one from the page.
    void enqueue(const std::string &url);
    // Stops the download in progress (the queue goes on).
    void cancelCurrent();
    // The download in progress, when there is one.
    bool current(Activity &activity) const;

    std::vector<HistoryEntry> history() const;
    void removeHistory(size_t index);
    void clearHistory();

    // The CA bundle downloads use, for other HTTPS requests.
    const std::string &caFile() const { return config_.caFile; }
    // The device questions, when the Vita asks them (nullptr otherwise).
    std::shared_ptr<devices::Gate> gate() const { return config_.gate; }

    // The FTP server (port 1337), off until asked for.
    bool startFtp(const std::vector<net::FtpRoot> &roots, std::string &error);
    void stopFtp();
    bool ftpOn() const { return ftp_.running(); }
    unsigned short ftpPort() const { return ftp_.port(); }

    // VPKs the web page asked to install; each is handed over once.
    std::vector<std::string> takeInstallRequests();

    static constexpr size_t MaxActivities = 8;
    static constexpr size_t MaxHistory = 100;

private:
    static void *serveThread(void *self);
    static void *downloadThread(void *self);
    void serve();
    void downloadAll();

    uint32_t note(const Activity &activity);
    void update(uint32_t id, const std::function<void(Activity &)> &change);
    net::ConsoleStatus status() const;

    Config config_;
    net::Receiver receiver_;
    net::FtpServer ftp_;
    std::string portNote_;
    pthread_t server_{};
    pthread_t downloader_{};
    bool running_ = false;
    std::atomic<bool> stopping_{false};

    mutable std::mutex mutex_;
    std::deque<Activity> activities_;
    std::deque<std::string> links_;
    std::string downloading_; // the name of the one in progress, or ""
    uint32_t downloadingId_ = 0;
    std::atomic<bool> cancelCurrent_{false};
    std::vector<HistoryEntry> history_;
    std::vector<std::string> installRequests_;

    void loadHistory();
    void saveQueue();
    void loadQueue();
    void saveHistory();
    void remember(const HistoryEntry &entry);
    uint32_t nextId_ = 1;
    // An upload's activity, by the path it is going to.
    std::vector<std::pair<std::string, uint32_t>> uploads_;
};

} // namespace app
