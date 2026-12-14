#include "service.hpp"

#include "download_engine.hpp"
#include "finalize.hpp"
#include "fs_util.hpp"

#include <unistd.h>

#include <cstdlib>
#include <ctime>
#include <sstream>

namespace app {

namespace {

// Big enough for curl with TLS and for the server's buffers. The Vita's
// default thread stack is far smaller than a PC's.
constexpr size_t ThreadStack = 1024 * 1024;

std::string baseName(const std::string &path)
{
    const size_t slash = path.find_last_of("/:");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

class Progress : public net::Observer {
public:
    Progress(const std::atomic<bool> &stopping, const std::atomic<bool> &cancel,
             std::function<void(uint64_t, uint64_t)> report)
        : stopping_(stopping), cancel_(cancel), report_(std::move(report))
    {
    }
    bool cancelRequested() override { return stopping_.load() || cancel_.load(); }
    // Closing EXP VITA mid-download keeps what arrived: the next start goes on from there.
    bool keepPartialOnCancel() override { return stopping_.load() && !cancel_.load(); }
    void onProgress(uint64_t received, uint64_t total) override
    {
        report_(received, total);
    }

private:
    const std::atomic<bool> &stopping_;
    const std::atomic<bool> &cancel_;
    std::function<void(uint64_t, uint64_t)> report_;
};

} // namespace

Service::~Service() { stop(); }

bool Service::start(const Config &config, std::string &error)
{
    stop();
    config_ = config;
    stopping_ = false;
    loadHistory();
    loadQueue();
    fs::makeDirectories(config_.downloads);
    if (!config_.stagingFolder.empty()) {
        fs::makeDirectories(config_.stagingFolder);
    }
    // EXP VITA does not speak FBI's protocol; port 0 only takes a free port
    // nobody sends anything to.
    portNote_.clear();
    std::string first;
    if (!receiver_.open(0, config_.port, 0, first)) {
        if (config_.fallbackPort == 0 ||
            !receiver_.open(0, config_.fallbackPort, 0, error)) {
            if (error.empty()) {
                error = first;
            }
            return false;
        }
        portNote_ = first;
    }

    net::FileSharing sharing;
    sharing.root = config_.root;
    sharing.places = config_.places;
    sharing.freeSpace = config_.freeSpace;
    sharing.totalSpace = config_.totalSpace;
    sharing.appVersion = config_.version;
    sharing.stagingFolder = config_.stagingFolder;
    sharing.cancelled = [this] { return stopping_.load(); };
    sharing.status = [this] { return status(); };
    if (config_.gate) {
        std::shared_ptr<devices::Gate> gate = config_.gate;
        sharing.access = [gate](const std::string &from, const std::string &device, const std::string &key, bool ask) {
            return gate->access(from, device, key, ask);
        };
        sharing.keyFor = [gate](const std::string &from) { return gate->keyFor(from); };
        sharing.refuseLinks = [gate](const std::string &from) { return gate->refuse(from); };
    }
    sharing.progress = [this](const net::Transfer &transfer) {
        std::lock_guard<std::mutex> lock(mutex_);
        uint32_t id = 0;
        for (const auto &upload : uploads_) {
            if (upload.first == transfer.path) {
                id = upload.second;
            }
        }
        if (id == 0) {
            if (transfer.finished && !transfer.ok && transfer.done == 0) {
                return; // never started: nothing to show
            }
            Activity activity;
            activity.kind = transfer.upload ? Activity::Kind::Upload
                                            : Activity::Kind::Sent;
            activity.name = transfer.name.empty() ? baseName(transfer.path)
                                                  : transfer.name;
            activity.detail = transfer.path;
            activity.id = nextId_++;
            activities_.push_front(activity);
            while (activities_.size() > MaxActivities) {
                activities_.pop_back();
            }
            id = activity.id;
            uploads_.emplace_back(transfer.path, id);
        }
        for (Activity &activity : activities_) {
            if (activity.id != id) {
                continue;
            }
            activity.done = transfer.done;
            activity.total = transfer.total;
            if (transfer.finished) {
                activity.state = transfer.ok ? Activity::State::Done
                                             : Activity::State::Failed;
                if (!transfer.ok) {
                    activity.detail = transfer.message.empty()
                                          ? "Stopped by the sender"
                                          : transfer.message;
                }
            }
        }
        if (transfer.finished) {
            for (auto it = uploads_.begin(); it != uploads_.end(); ++it) {
                if (it->second == id) {
                    uploads_.erase(it);
                    break;
                }
            }
        }
    };
    receiver_.shareFiles(sharing);

    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, ThreadStack);
    const bool served =
        pthread_create(&server_, &attributes, serveThread, this) == 0;
    const bool downloads =
        served && pthread_create(&downloader_, &attributes, downloadThread,
                                 this) == 0;
    pthread_attr_destroy(&attributes);
    if (!served || !downloads) {
        stopping_ = true;
        if (served) {
            pthread_join(server_, nullptr);
        }
        receiver_.close();
        error = "Could not start EXP VITA's threads.";
        return false;
    }
    running_ = true;
    return true;
}

bool Service::startFtp(const std::vector<net::FtpRoot> &roots, std::string &error)
{
    net::FtpConfig ftp;
    ftp.port = 1337;
    ftp.roots = [roots] { return roots; };
    std::shared_ptr<devices::Gate> gate = config_.gate;
    if (gate) {
        ftp.allow = [gate](const std::string &from) {
            return gate->access(from, "FTP", "", true) == net::Access::Allowed;
        };
    }
    return ftp_.start(ftp, error);
}

void Service::stopFtp() { ftp_.stop(); }

void Service::stop()
{
    ftp_.stop();
    if (!running_) {
        return;
    }
    stopping_ = true;
    pthread_join(server_, nullptr);
    pthread_join(downloader_, nullptr);
    receiver_.close();
    running_ = false;
}

void *Service::serveThread(void *self)
{
    static_cast<Service *>(self)->serve();
    return nullptr;
}

void *Service::downloadThread(void *self)
{
    static_cast<Service *>(self)->downloadAll();
    return nullptr;
}

void Service::serve()
{
    while (!stopping_) {
        net::Received received;
        if (!receiver_.wait(250, received)) {
            continue;
        }
        net::finishReceived(received);
        // 3dsDL asks on the console before taking links that another website
        // sent; EXP VITA has no such question yet, so it takes only its own
        // page's.
        if (!received.ownPage) {
            continue;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        for (const std::string &link : received.links) {
            links_.push_back(link);
        }
        saveQueue();
        for (const std::string &path : received.install) {
            installRequests_.push_back(path);
        }
    }
}

void Service::downloadAll()
{
    while (!stopping_) {
        std::string link;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!links_.empty()) {
                link = links_.front();
                links_.pop_front();
                // Still saved as the first of the queue until it ends.
                downloading_ = link;
            }
        }
        if (link.empty()) {
            usleep(200 * 1000);
            continue;
        }

        Activity started;
        started.kind = Activity::Kind::Download;
        started.name = link;
        started.detail = "Connecting";
        const uint32_t id = note(started);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            downloading_ = link;
            downloadingId_ = id;
        }
        cancelCurrent_ = false;

        net::Request request;
        request.url = link;
        request.folder = config_.downloads;
        request.caFile = config_.caFile;
        request.userAgent = "EXPVITA/" + config_.version;
        request.connections = 4;
        request.freeSpace = [this](const std::string &) {
            return config_.freeSpace ? config_.freeSpace() : -1;
        };
        Progress progress(stopping_, cancelCurrent_, [this, id](uint64_t done, uint64_t total) {
            update(id, [&](Activity &a) {
                a.done = done;
                a.total = total;
                a.detail = "Downloading";
            });
        });
        const net::Result result = net::download(request, progress);
        if (stopping_ && !cancelCurrent_) {
            // EXP VITA is closing: the link stays first in the saved queue
            // and its partial file is kept, for the next start.
            break;
        }

        HistoryEntry entry;
        entry.url = link;
        entry.time = static_cast<int64_t>(std::time(nullptr));
        if (result.outcome == net::Outcome::Completed) {
            const finalize::Result saved = finalize::commit(
                result.partPath, request.folder, result.filename, false,
                static_cast<int64_t>(std::time(nullptr)));
            entry.ok = saved.ok;
            entry.name = baseName(saved.path);
            entry.path = saved.path;
            if (!saved.ok) {
                entry.error = saved.message;
            }
            update(id, [&](Activity &a) {
                a.name = baseName(saved.path);
                a.detail = saved.path;
                a.done = result.bytes;
                a.total = result.bytes;
                a.state = saved.ok ? Activity::State::Done
                                   : Activity::State::Failed;
            });
        } else {
            update(id, [&](Activity &a) {
                if (!result.filename.empty()) {
                    a.name = result.filename;
                }
                a.detail = result.outcome == net::Outcome::Cancelled
                               ? "Stopped"
                               : result.message;
                a.state = Activity::State::Failed;
            });
            entry.name = result.filename.empty() ? baseName(link) : result.filename;
            entry.error = result.outcome == net::Outcome::Cancelled ? "Stopped"
                                                                     : result.message;
        }
        remember(entry);
        std::lock_guard<std::mutex> lock(mutex_);
        downloading_.clear();
        downloadingId_ = 0;
        saveQueue();
    }
}

uint32_t Service::note(const Activity &activity)
{
    std::lock_guard<std::mutex> lock(mutex_);
    Activity copy = activity;
    copy.id = nextId_++;
    activities_.push_front(copy);
    while (activities_.size() > MaxActivities) {
        activities_.pop_back();
    }
    return copy.id;
}

void Service::update(uint32_t id, const std::function<void(Activity &)> &change)
{
    std::lock_guard<std::mutex> lock(mutex_);
    for (Activity &activity : activities_) {
        if (activity.id == id) {
            change(activity);
        }
    }
}

std::vector<Activity> Service::activities() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return std::vector<Activity>(activities_.begin(), activities_.end());
}

std::vector<std::string> Service::queuedLinks() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return std::vector<std::string>(links_.begin(), links_.end());
}

void Service::enqueue(const std::string &url)
{
    std::lock_guard<std::mutex> lock(mutex_);
    links_.push_back(url);
    saveQueue();
}

// The link downloading now and the waiting ones, one per line (mutex_ held).
void Service::saveQueue()
{
    if (config_.queueFile.empty()) return;
    std::string text;
    if (!downloading_.empty()) text += downloading_ + "\n";
    for (const std::string &link : links_) text += link + "\n";
    if (text.empty()) {
        fs::removeFile(config_.queueFile);
    } else {
        fs::writeFile(config_.queueFile, text);
    }
}

void Service::loadQueue()
{
    std::string text;
    if (config_.queueFile.empty() || !fs::readFile(config_.queueFile, text)) return;
    std::istringstream lines(text);
    std::string line;
    std::lock_guard<std::mutex> lock(mutex_);
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.compare(0, 7, "http://") == 0 || line.compare(0, 8, "https://") == 0) links_.push_back(line);
    }
}

void Service::cancelCurrent() { cancelCurrent_ = true; }

bool Service::current(Activity &activity) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (downloadingId_ == 0) {
        return false;
    }
    for (const Activity &a : activities_) {
        if (a.id == downloadingId_) {
            activity = a;
            return true;
        }
    }
    return false;
}

std::vector<HistoryEntry> Service::history() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return history_;
}

void Service::removeHistory(size_t index)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (index >= history_.size()) {
            return;
        }
        history_.erase(history_.begin() + static_cast<long>(index));
    }
    saveHistory();
}

void Service::clearHistory()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        history_.clear();
    }
    saveHistory();
}

std::vector<std::string> Service::takeInstallRequests()
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> taken;
    taken.swap(installRequests_);
    return taken;
}

void Service::remember(const HistoryEntry &entry)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        history_.insert(history_.begin(), entry);
        if (history_.size() > MaxHistory) {
            history_.resize(MaxHistory);
        }
    }
    saveHistory();
}

namespace {

// Tabs and line breaks would break a line of the history file.
std::string clean(const std::string &value)
{
    std::string out = value;
    for (char &c : out) {
        if (c == '\t' || c == '\n' || c == '\r') {
            c = ' ';
        }
    }
    return out;
}

} // namespace

void Service::loadHistory()
{
    std::lock_guard<std::mutex> lock(mutex_);
    history_.clear();
    std::string data;
    if (config_.historyFile.empty() || !fs::readFile(config_.historyFile, data)) {
        return;
    }
    std::istringstream lines(data);
    std::string line;
    while (std::getline(lines, line) && history_.size() < MaxHistory) {
        std::vector<std::string> parts;
        size_t start = 0;
        while (true) {
            const size_t tab = line.find('\t', start);
            parts.push_back(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
            if (tab == std::string::npos) {
                break;
            }
            start = tab + 1;
        }
        if (parts.size() < 6) {
            continue;
        }
        HistoryEntry entry;
        entry.time = std::strtoll(parts[0].c_str(), nullptr, 10);
        entry.ok = parts[1] == "1";
        entry.url = parts[2];
        entry.name = parts[3];
        entry.path = parts[4];
        entry.error = parts[5];
        history_.push_back(entry);
    }
}

void Service::saveHistory()
{
    if (config_.historyFile.empty()) {
        return;
    }
    std::string data;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const HistoryEntry &e : history_) {
            data += std::to_string(e.time) + '\t' + (e.ok ? "1" : "0") + '\t' +
                    clean(e.url) + '\t' + clean(e.name) + '\t' + clean(e.path) +
                    '\t' + clean(e.error) + '\n';
        }
    }
    const size_t slash = config_.historyFile.find_last_of('/');
    if (slash != std::string::npos) {
        fs::makeDirectories(config_.historyFile.substr(0, slash));
    }
    fs::writeFile(config_.historyFile, data);
}

size_t Service::queued() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return links_.size();
}

net::ConsoleStatus Service::status() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    net::ConsoleStatus status;
    if (config_.gate && config_.gate->pending()) {
        status.state = "asking";
        status.text = "Waiting for an answer on the Vita";
        return status;
    }
    if (!downloading_.empty()) {
        status.state = "downloading";
        status.text = "Downloading on the Vita";
        if (!links_.empty()) {
            status.text += ", " + std::to_string(links_.size()) + " waiting";
        }
        status.open = true;
    }
    return status;
}

} // namespace app
