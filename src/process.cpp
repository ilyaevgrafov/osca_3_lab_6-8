#include "process.hpp"

#include <chrono>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <system_error>
#include <thread>
#include <sys/wait.h>
#include <unistd.h>

namespace {

void remove_file(const std::string& pathname) {
    std::error_code error;
    std::filesystem::remove(pathname, error);
    if (error) std::cerr << pathname << ": " << error.message() << '\n';
}

}

Processes::Processes() {
    worker_ = (std::filesystem::read_symlink("/proc/self/exe").parent_path() / "worker").string();
    char path[] = "/tmp/osca68-XXXXXX";
    if (!mkdtemp(path)) throw std::system_error(errno, std::generic_category(), "mkdtemp");
    directory_ = path;
}

std::string Processes::controller_endpoint() const {
    return "ipc://" + directory_ + "/controller.sock";
}

std::string Processes::next_endpoint() {
    return "ipc://" + directory_ + "/w" + std::to_string(++counter_) + ".sock";
}

pid_t Processes::launch(int id, const std::string& endpoint, const std::string& parent,
                        std::uint64_t startup) {
    std::string logical_id = std::to_string(id);
    std::string request = std::to_string(startup);
    pid_t pid = fork();
    if (pid < 0) throw std::system_error(errno, std::generic_category(), "fork");
    if (pid == 0) {
        execl(worker_.c_str(), worker_.c_str(), logical_id.c_str(), endpoint.c_str(),
              parent.c_str(), request.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    children_.emplace(pid, endpoint.substr(6));
    return pid;
}

bool Processes::alive(pid_t pid) const {
    return children_.count(pid) != 0;
}

void Processes::signal(pid_t pid, int sig) const {
    if (alive(pid) && kill(pid, sig) < 0 && errno != ESRCH)
        std::cerr << "kill: " << std::error_code(errno, std::generic_category()).message() << '\n';
}

void Processes::reap() {
    for (auto it = children_.begin(); it != children_.end();) {
        pid_t result = waitpid(it->first, nullptr, WNOHANG);
        if (result == it->first || (result == -1 && errno == ECHILD)) {
            remove_file(it->second);
            it = children_.erase(it);
        } else {
            if (result == -1 && errno != EINTR)
                std::cerr << "waitpid: " << std::error_code(errno, std::generic_category()).message() << '\n';
            ++it;
        }
    }
}

Processes::~Processes() {
    for (const auto& child : children_) signal(child.first, SIGTERM);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!children_.empty() && std::chrono::steady_clock::now() < deadline) {
        reap();
        if (!children_.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    for (const auto& child : children_) {
        signal(child.first, SIGKILL);
        while (waitpid(child.first, nullptr, 0) < 0 && errno == EINTR) {}
        remove_file(child.second);
    }
    remove_file(directory_ + "/controller.sock");
    remove_file(directory_);
}
