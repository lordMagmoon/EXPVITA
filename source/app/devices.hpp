#pragma once

// Which phones and computers may use the files through the web page.
// A device the Vita has not seen asks first: the question shows on the Vita
// (Allow / Don't allow). An allowed browser gets a key in a cookie, kept in
// devices.txt, so it stays allowed when its address changes; a refused
// address cannot send links either until EXP VITA restarts.
//
// devices.txt: "<key>\t<device name>" per line.

#include "remote_server.hpp"

#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace devices {

struct Request {
    std::string address, name;
};

class Gate {
public:
    explicit Gate(std::string file);

    void load();

    // For net::FileSharing (called on the server's thread).
    net::Access access(const std::string &from, const std::string &device, const std::string &key, bool ask);
    std::string keyFor(const std::string &from);
    bool refuse(const std::string &from);

    // The next question for the Vita; false when there is none.
    bool nextRequest(Request &request);
    bool pending() const;
    // The Vita's answer. key: a fresh random key, used when allowed.
    void answer(const std::string &address, bool allow, const std::string &key);

    size_t allowedCount() const;
    void forgetAll();
    // Off: every device may use the files, as before (Settings).
    void setEnabled(bool enabled);

private:
    void save() const;
    std::string file_;
    bool enabled_ = true;
    mutable std::mutex mutex_;
    std::map<std::string, std::string> keys_;      // key -> device name
    std::map<std::string, std::string> addresses_; // address allowed now -> its key
    std::set<std::string> refused_;
    std::deque<Request> asking_;
    std::set<std::string> asked_; // addresses asked about, not answered yet
    std::map<std::string, std::string> names_; // address -> device name, while asking
};

} // namespace devices
