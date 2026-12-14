#include "devices.hpp"

#include "fs_util.hpp"

#include <sstream>

namespace devices {

Gate::Gate(std::string file) : file_(std::move(file)) {}

void Gate::load()
{
    std::lock_guard<std::mutex> lock(mutex_);
    keys_.clear();
    std::string text, line;
    if (file_.empty() || !fs::readFile(file_, text)) return;
    std::istringstream lines(text);
    while (std::getline(lines, line)) {
        const size_t tab = line.find('\t');
        const std::string key = line.substr(0, tab);
        if (key.size() < 16) continue;
        keys_[key] = tab == std::string::npos ? "" : line.substr(tab + 1);
    }
}

void Gate::save() const
{
    if (file_.empty()) return;
    std::string text;
    for (const auto &k : keys_) text += k.first + "\t" + k.second + "\n";
    fs::writeFile(file_, text);
}

net::Access Gate::access(const std::string &from, const std::string &device, const std::string &key, bool ask)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!enabled_) return net::Access::Allowed;
    if (!key.empty() && keys_.count(key)) {
        addresses_[from] = key;
        return net::Access::Allowed;
    }
    if (addresses_.count(from)) return net::Access::Allowed;
    if (refused_.count(from)) return net::Access::Denied;
    if (asked_.count(from)) return net::Access::Pending;
    if (!ask) return net::Access::Unknown;
    asked_.insert(from);
    names_[from] = device;
    asking_.push_back({from, device});
    return net::Access::Pending;
}

std::string Gate::keyFor(const std::string &from)
{
    std::lock_guard<std::mutex> lock(mutex_);
    const auto found = addresses_.find(from);
    return found == addresses_.end() ? "" : found->second;
}

bool Gate::refuse(const std::string &from)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return enabled_ && refused_.count(from) != 0;
}

bool Gate::nextRequest(Request &request)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (asking_.empty()) return false;
    request = asking_.front();
    asking_.pop_front();
    return true;
}

bool Gate::pending() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return !asked_.empty();
}

void Gate::answer(const std::string &address, bool allow, const std::string &key)
{
    std::lock_guard<std::mutex> lock(mutex_);
    asked_.erase(address);
    const std::string name = names_[address];
    names_.erase(address);
    if (allow && key.size() >= 16) {
        keys_[key] = name;
        addresses_[address] = key;
        refused_.erase(address);
        save();
    } else {
        refused_.insert(address);
    }
}

size_t Gate::allowedCount() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return keys_.size();
}

void Gate::setEnabled(bool enabled)
{
    std::lock_guard<std::mutex> lock(mutex_);
    enabled_ = enabled;
    if (!enabled) {
        // Questions nobody needs to answer any more.
        asking_.clear();
        asked_.clear();
        names_.clear();
    }
}

void Gate::forgetAll()
{
    std::lock_guard<std::mutex> lock(mutex_);
    keys_.clear();
    addresses_.clear();
    refused_.clear();
    save();
}

} // namespace devices
