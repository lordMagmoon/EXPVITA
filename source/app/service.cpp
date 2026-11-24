#include "service.hpp"

#include "download_engine.hpp"
#include "finalize.hpp"
#include "fs_util.hpp"

#include <unistd.h>

#include <ctime>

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
    Progress(const std::atomic<bool> &stopping,
             std::function<void(uint64_t, uint64_t)> report)
        : stopping_(stopping), report_(std::move(report))
    {
    }
    bool cancelRequested() override { return stopping_.load(); }
    void onProgress(uint64_t received, uint64_t total) override
    {
        report_(received, total);
    }

private:
    const std::atomic<bool> &stopping_;
    std::function<void(uint64_t, uint64_t)> report_;
};

} // namespace

Service::~Service() { stop(); }

bool Service::start(const Config &config, std::string &error)
{
    stop();
    config_ = config;
    stopping_ = false;
    fs::makeDirectories(config_.downloads);
    if (!config_.stagingFolder.empty()) {
        fs::makeDirectories(config_.stagingFolder);
    }
    // VitaDL does not speak FBI's protocol; port 0 only takes a free port
    // nobody sends anything to.
    if (!receiver_.open(0, config_.port, config_.fallbackPort, error)) {
        return false;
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
        error = "Could not start VitaDL's threads.";
        return false;
    }
    running_ = true;
    return true;
}

void Service::stop()
{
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
        // sent; VitaDL has no such question yet, so it takes only its own
        // page's.
        if (!received.ownPage) {
            continue;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        for (const std::string &link : received.links) {
            links_.push_back(link);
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
        }

        net::Request request;
        request.url = link;
        request.folder = config_.downloads;
        request.caFile = config_.caFile;
        request.userAgent = "VitaDL/" + config_.version;
        request.connections = 4;
        request.freeSpace = [this](const std::string &) {
            return config_.freeSpace ? config_.freeSpace() : -1;
        };
        Progress progress(stopping_, [this, id](uint64_t done, uint64_t total) {
            update(id, [&](Activity &a) {
                a.done = done;
                a.total = total;
                a.detail = "Downloading";
            });
        });
        const net::Result result = net::download(request, progress);

        if (result.outcome == net::Outcome::Completed) {
            const finalize::Result saved = finalize::commit(
                result.partPath, request.folder, result.filename, false,
                static_cast<int64_t>(std::time(nullptr)));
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
        }
        std::lock_guard<std::mutex> lock(mutex_);
        downloading_.clear();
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

size_t Service::queued() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return links_.size();
}

net::ConsoleStatus Service::status() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    net::ConsoleStatus status;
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
