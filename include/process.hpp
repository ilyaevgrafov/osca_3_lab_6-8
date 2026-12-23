#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <sys/types.h>

class Processes {
public:
    Processes();
    ~Processes();
    Processes(const Processes&) = delete;
    Processes& operator=(const Processes&) = delete;

    std::string controller_endpoint() const;
    std::string next_endpoint();
    pid_t launch(int id, const std::string& endpoint, const std::string& parent,
                 std::uint64_t startup);
    void reap();
    bool alive(pid_t pid) const;
    void signal(pid_t pid, int sig) const;

private:
    std::string directory_;
    std::string worker_;
    unsigned long long counter_ = 0;
    std::map<pid_t, std::string> children_;
};
