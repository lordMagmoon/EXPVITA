#include "collections.hpp"

#include "fs_util.hpp"

#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace collections {

Book::Book(std::string folder) : folder_(std::move(folder)) {}

void Book::load()
{
    recent_.clear();
    when_.clear();
    order_.assign(1, Favorites);
    members_.clear();
    members_[Favorites];
    std::string text, line;
    if (fs::readFile(folder_ + "/recent.txt", text)) {
        std::istringstream lines(text);
        while (std::getline(lines, line)) {
            const size_t tab = line.find('\t');
            if (tab == std::string::npos) continue;
            const std::string key = line.substr(tab + 1);
            if (key.empty() || when_.count(key)) continue;
            when_[key] = std::strtoll(line.substr(0, tab).c_str(), nullptr, 10);
            recent_.push_back(key);
        }
    }
    if (fs::readFile(folder_ + "/collections.txt", text)) {
        std::istringstream lines(text);
        while (std::getline(lines, line)) {
            const size_t tab = line.find('\t');
            if (tab == 0 || tab == std::string::npos) continue;
            const std::string name = line.substr(0, tab), key = line.substr(tab + 1);
            if (!members_.count(name)) {
                order_.push_back(name);
                members_[name];
            }
            auto &list = members_[name];
            if (!key.empty() && std::find(list.begin(), list.end(), key) == list.end()) {
                list.push_back(key);
            }
        }
    }
}

void Book::save() const
{
    fs::makeDirectories(folder_);
    std::string text;
    for (const std::string &key : recent_) {
        text += std::to_string(when_.at(key)) + "\t" + key + "\n";
    }
    fs::writeFile(folder_ + "/recent.txt", text);
    text.clear();
    for (const std::string &name : order_) {
        const auto &list = members_.at(name);
        if (list.empty()) text += name + "\t\n";
        for (const std::string &key : list) text += name + "\t" + key + "\n";
    }
    fs::writeFile(folder_ + "/collections.txt", text);
}

void Book::played(const std::string &key, int64_t when)
{
    if (key.empty()) return;
    recent_.erase(std::remove(recent_.begin(), recent_.end(), key), recent_.end());
    recent_.insert(recent_.begin(), key);
    when_[key] = when;
    while (recent_.size() > MaxRecent) {
        when_.erase(recent_.back());
        recent_.pop_back();
    }
    save();
}

int64_t Book::lastPlayed(const std::string &key) const
{
    const auto found = when_.find(key);
    return found == when_.end() ? 0 : found->second;
}

std::vector<std::string> Book::names() const
{
    return std::vector<std::string>(order_.begin() + 1, order_.end());
}

bool Book::contains(const std::string &name, const std::string &key) const
{
    const auto found = members_.find(name);
    return found != members_.end() &&
           std::find(found->second.begin(), found->second.end(), key) != found->second.end();
}

bool Book::toggle(const std::string &name, const std::string &key)
{
    const auto found = members_.find(name);
    if (found == members_.end() || key.empty()) return false;
    auto &list = found->second;
    const auto at = std::find(list.begin(), list.end(), key);
    const bool now = at == list.end();
    if (now) list.push_back(key);
    else list.erase(at);
    save();
    return now;
}

bool Book::create(const std::string &name)
{
    if (name.empty() || name[0] == '*' || members_.count(name) ||
        name.find_first_of("\t\r\n") != std::string::npos) {
        return false;
    }
    order_.push_back(name);
    members_[name];
    save();
    return true;
}

void Book::remove(const std::string &name)
{
    if (name == Favorites || !members_.count(name)) return;
    members_.erase(name);
    order_.erase(std::remove(order_.begin(), order_.end(), name), order_.end());
    save();
}

std::vector<std::string> Book::keys(const std::string &name) const
{
    const auto found = members_.find(name);
    return found == members_.end() ? std::vector<std::string>() : found->second;
}

} // namespace collections
