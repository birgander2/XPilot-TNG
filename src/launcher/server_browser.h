#pragma once

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct ServerEntry {
    std::string host;      // hostname (meta) or IP (LAN)
    std::string ip;
    int port = 0;
    std::string version;
    std::string map;
    std::string author;
    std::string status;
    int players = 0;
    int bases = 0;         // max players the map has room for
    int teambases = 0;     // bases that belong to a team (0 = no teams)
    int fps = 0;
    int ping_ms = -1;      // -1 = unknown / no answer
    // Internet only (meta server data)
    std::string mapsize;   // "WxH" in blocks
    std::string sound;     // "yes" / "no"
    std::string freebases; // "=5" without teams, else "team=free,..."
    std::string playlist;  // "name=user@host{team},..."
    long uptime = -1;      // seconds since server start, -1 = unknown
    int queue = 0;         // players waiting to get in
    bool timing = false;   // race mode
};

// Visible server options and their current values ("name" -> "value") via OPTION_LIST on the
// contact port. Empty if the server does not answer. Blocks up to ~2 s, call from a worker thread.
std::map<std::string, std::string> QueryServerOptions(const std::string& ip, int port);

// Bots playing right now, from the player list of the status reply: "classic" or the smart bot
// type ("smart", "fight", "ball", "race", ...) -> count. *ok is false if the server did not answer.
// Blocks up to ~1.5 s, call from a worker thread.
std::map<std::string, int> QueryRunningBots(const std::string& ip, int port, bool* ok);

// Background lookup of servers. LAN: UDP broadcast, Internet: meta server list.
// Start() returns immediately; poll Snapshot() / Busy() from the UI thread.
class ServerSearch {
public:
    enum class Kind { Lan, Internet };

    explicit ServerSearch(Kind kind) : kind_(kind) {}
    ~ServerSearch();

    // Internet only: path of lib/metaserver.cfg (built-in defaults if empty/missing)
    void SetMetaConfig(const std::string& path) { meta_config_ = path; }
    void Start();
    bool Busy() const { return busy_; }
    // Internet only: meta server entries that did not answer the ping (before the per-IP limit)
    int UnreachableTotal() const { return unreachable_total_; }
    std::vector<ServerEntry> Snapshot() const;
    std::string Message() const;

private:
    void RunLan();
    void RunInternet();
    void Publish(std::vector<ServerEntry> list, const std::string& msg);
    void SetMessage(const std::string& msg);

    Kind kind_;
    std::string meta_config_;
    std::thread thread_;
    std::atomic<bool> busy_{false};
    std::atomic<bool> cancel_{false};
    std::atomic<int> unreachable_total_{0};
    mutable std::mutex mtx_;
    std::vector<ServerEntry> servers_;
    std::string message_;
};
