#include "command.hpp"
#include "process.hpp"
#include "transport.hpp"
#include "tree.hpp"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <vector>
#include <unistd.h>

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
volatile std::sig_atomic_t interrupted = 0;

void interrupt(int) {
    interrupted = 1;
}

struct Pending {
    Command command;
    Clock::time_point deadline;
};

struct Move {
    std::vector<int> before;
    std::vector<int> after;
    std::string old_parent;
    std::string new_parent;
};

class Controller {
public:
    Controller() : router_(context_, ZMQ_ROUTER, processes_.controller_endpoint()) {}

    void run() {
        while (!interrupted && !exit_) {
            prune_dead(tree_.root());
            if (!input_.empty() && (input_.find('\n') != std::string::npos || eof_)) {
                auto end = input_.find('\n');
                std::string line = input_.substr(0, end);
                input_.erase(0, end == std::string::npos ? input_.size() : end + 1);
                execute(parse_command(line));

                pump(false, 0);
            } else if (eof_) {
                break;
            } else {
                pump(true);
            }
        }
        while (!interrupted && !pending_.empty()) pump(false);
    }

private:
    Processes processes_;
    Context context_;
    Socket router_;
    Tree tree_;
    std::set<int> unavailable_;
    std::map<std::uint64_t, Pending> pending_;
    std::uint64_t next_request_ = 1;
    std::string input_;
    bool eof_ = false;
    bool exit_ = false;

    static void print(const std::string& line) {
        std::cout << line << std::endl;
    }

    Message request(MessageType type, const std::vector<int>& route) {
        if (!next_request_) throw std::runtime_error("Request ID exhausted");
        Message message;
        message.type = type;
        message.request_id = next_request_++;
        message.id = route.back();
        message.route = route;
        return message;
    }

    void mark_unavailable(const Node* node) {
        if (!node) return;
        unavailable_.insert(node->id);
        mark_unavailable(node->left.get());
        mark_unavailable(node->right.get());
    }

    void isolate(int id) {
        auto branch = tree_.detach(id);
        mark_unavailable(branch.get());
    }

    void prune_dead(Node* node) {
        if (!node) return;
        if (!processes_.alive(node->pid)) {
            isolate(node->id);
            return;
        }
        prune_dead(node->left.get());
        prune_dead(node->right.get());
    }

    void unavailable(const Command& c) {
        if (c.type == CommandType::Ping) print("Ok: 0");
        else print("Error:" + std::to_string(c.id) + ": Node is unavailable");
    }

    void result(const Command& c, const Message& m) {
        if (m.type == MessageType::Error) {
            if (c.type != CommandType::Ping && m.status == Status::InternalError)
                print("Error:" + std::to_string(c.id) + ": Internal error");
            else unavailable(c);
            return;
        }
        std::string prefix = "Ok:" + std::to_string(c.id);
        if (c.type == CommandType::Ping) print("Ok: 1");
        else if (m.status == Status::KeyNotFound && c.type == CommandType::Get)
            print(prefix + ": '" + c.key + "' not found");
        else if (m.status == Status::Ok && c.type == CommandType::Set && !m.value)
            print(prefix);
        else if (m.status == Status::Ok && c.type == CommandType::Get && m.value)
            print(prefix + ": " + std::to_string(*m.value));
        else print("Error:" + std::to_string(c.id) + ": Internal error");
    }

    bool process_answer(const Message& m) {
        auto it = pending_.find(m.request_id);
        if (it == pending_.end()) return false;
        const Command& command = it->second.command;
        if (m.type != MessageType::Error &&
            (m.id != command.id ||
             m.type != (command.type == CommandType::Ping ? MessageType::Pong : MessageType::Result)))
            return true;
        result(command, m);
        pending_.erase(it);
        return true;
    }

    void expire() {
        auto now = Clock::now();
        for (auto it = pending_.begin(); it != pending_.end();) {
            if (it->second.deadline <= now) {
                unavailable(it->second.command);
                it = pending_.erase(it);
            } else ++it;
        }
    }

    std::optional<Message> pump(bool read_input, int timeout = 100) {
        processes_.reap();
        expire();
        zmq_pollitem_t items[] = {
            {router_.handle(), 0, ZMQ_POLLIN, 0},
            {nullptr, STDIN_FILENO, ZMQ_POLLIN, 0}
        };
        int rc = zmq_poll(items, read_input ? 2 : 1, timeout);
        if (rc < 0) {
            if (zmq_errno() == EINTR) return {};
            throw std::runtime_error(zmq_strerror(zmq_errno()));
        }
        if (read_input && (items[1].revents & (ZMQ_POLLIN | ZMQ_POLLERR))) {
            char buffer[4096];
            ssize_t count = read(STDIN_FILENO, buffer, sizeof(buffer));
            if (count > 0) input_.append(buffer, count);
            else if (count == 0) eof_ = true;
            else if (errno != EINTR && errno != EAGAIN) throw std::runtime_error("stdin read failed");
        }
        expire();
        Message m;
        if ((items[0].revents & ZMQ_POLLIN) && router_.receive(m) && !process_answer(m))
            return m;
        return {};
    }

    bool await(const Message& sent, MessageType expected, int seconds = 2, pid_t pid = 0) {
        auto deadline = Clock::now() + std::chrono::seconds(seconds);
        while (!interrupted && Clock::now() < deadline) {
            auto m = pump(false);
            if (!m || m->request_id != sent.request_id) continue;
            if (m->type == MessageType::Error) return false;
            if (m->type == expected && m->id == sent.id &&
                (expected != MessageType::Ready || m->pid == pid) &&
                (expected != MessageType::Ack || m->status == Status::Ok)) return true;
        }
        return false;
    }

    bool exchange(const Message& m, MessageType expected) {
        return router_.send(m, m.route.front()) && await(m, expected);
    }

    bool probe(const std::vector<int>& path) {
        if (path.empty()) return false;
        return exchange(request(MessageType::Ping, path), MessageType::Pong);
    }

    std::string parent_endpoint(const std::vector<int>& route) {
        if (route.size() < 2) return processes_.controller_endpoint();
        return tree_.find(route[route.size() - 2])->endpoint;
    }

    bool wait_exit(pid_t pid, int milliseconds) {
        auto deadline = Clock::now() + std::chrono::milliseconds(milliseconds);
        while (processes_.alive(pid) && Clock::now() < deadline && !interrupted)
            pump(false);
        processes_.reap();
        return !processes_.alive(pid);
    }

    bool stop_worker(pid_t pid, const std::vector<int>& route = {}) {
        if (!processes_.alive(pid)) return true;
        if (!route.empty()) {
            auto m = request(MessageType::Stop, route);
            if (router_.send(m, route.front()) && wait_exit(pid, 200)) return true;
        }
        processes_.signal(pid, SIGTERM);
        if (wait_exit(pid, 2000)) return true;
        processes_.signal(pid, SIGKILL);
        return wait_exit(pid, 2000);
    }

    void create(int id) {
        if (tree_.find(id) || unavailable_.count(id)) {
            print("Error: Already exists");
            return;
        }
        Node* parent = tree_.insertion_parent();
        std::vector<int> path = parent ? tree_.route(parent->id) : std::vector<int>{};
        if (parent && !probe(path)) {
            print("Error: Parent is unavailable");
            return;
        }
        path.push_back(id);
        Message ready = request(MessageType::Ready, path);
        std::string endpoint = processes_.next_endpoint();
        pid_t pid;
        try {
            pid = processes_.launch(id, endpoint, parent_endpoint(path), ready.request_id);
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            print("Error: Cannot create process");
            return;
        }
        if (!await(ready, MessageType::Ready, 5, pid) || !processes_.alive(pid) ||
            (parent && !processes_.alive(parent->pid))) {
            stop_worker(pid);
            path.pop_back();
            print(parent && !probe(path) ? "Error: Parent is unavailable" : "Error: Cannot create node");
            return;
        }
        tree_.insert(id, pid, endpoint);
        print("Ok: " + std::to_string(pid));
    }

    bool reconnect(const std::vector<int>& route, const std::string& endpoint) {
        Message m = request(MessageType::Reparent, route);
        m.text = endpoint;
        return exchange(m, MessageType::Ack);
    }

    void rollback(const std::vector<Move>& moves, std::size_t count) {
        std::vector<int> uncertain;
        while (count > 0) {
            const Move& move = moves[--count];

            std::vector<int> current;
            if (probe(move.after)) current = move.after;
            else if (probe(move.before)) current = move.before;
            if (current.empty() || !reconnect(current, move.old_parent) || !probe(move.before))
                uncertain.push_back(move.before.back());
        }
        for (int id : uncertain) isolate(id);
        print(uncertain.empty() ? "Error: Node is unavailable" : "Error: Partial reconfiguration");
    }

    void remove(int id) {
        Node* target = tree_.find(id);
        if (!target) {
            print(unavailable_.count(id) ? "Error: Node is unavailable" : "Error: Not found");
            return;
        }
        Node* leaf = tree_.replacement();
        auto target_path = tree_.route(id);
        if (!probe(target_path)) {
            print("Error: Node is unavailable");
            return;
        }

        std::vector<Move> moves;
        if (target != leaf) {
            auto old_leaf = tree_.route(leaf->id);
            if (!probe(old_leaf)) {
                print("Error: Node is unavailable");
                return;
            }
            auto new_leaf = target_path;
            new_leaf.back() = leaf->id;
            if (old_leaf != new_leaf)
                moves.push_back({old_leaf, new_leaf, parent_endpoint(old_leaf),
                                 parent_endpoint(target_path)});
            for (Node* child : {target->left.get(), target->right.get()}) {
                if (!child || child == leaf) continue;
                auto before = tree_.route(child->id);
                if (!probe(before)) {
                    print("Error: Node is unavailable");
                    return;
                }
                auto after = new_leaf;
                after.push_back(child->id);
                moves.push_back({before, after, target->endpoint, leaf->endpoint});
            }
        }

        std::size_t attempted = 0;
        for (const Move& move : moves) {
            ++attempted;
            if (!reconnect(move.before, move.new_parent) || !probe(move.after)) {
                rollback(moves, attempted);
                return;
            }
        }
        if (!stop_worker(target->pid, target_path)) {
            rollback(moves, attempted);
            return;
        }
        tree_.remove(id);
        print("Ok");
    }

    void dispatch(const Command& c) {
        auto path = tree_.route(c.id);
        if (path.empty()) {
            if (unavailable_.count(c.id)) unavailable(c);
            else if (c.type == CommandType::Ping) print("Error: Not found");
            else print("Error:" + std::to_string(c.id) + ": Not found");
            return;
        }
        MessageType type = MessageType::Ping;
        if (c.type == CommandType::Get) type = MessageType::Get;
        if (c.type == CommandType::Set) type = MessageType::Set;
        Message m = request(type, path);
        m.text = c.key;
        if (type == MessageType::Set) m.value = c.value;
        if (!router_.send(m, path.front())) {
            unavailable(c);
            return;
        }
        pending_.emplace(m.request_id, Pending{c, Clock::now() + 2s});
    }

    void execute(const Command& command) {
        switch (command.type) {
            case CommandType::Empty: break;
            case CommandType::Invalid: print("Error: Invalid command"); break;
            case CommandType::Exit: exit_ = true; break;
            case CommandType::Create: create(command.id); break;
            case CommandType::Remove: remove(command.id); break;
            default: dispatch(command); break;
        }
    }
};

}

int main() {
    std::signal(SIGINT, interrupt);
    std::signal(SIGTERM, interrupt);
    try {
        Controller controller;
        controller.run();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "controller: " << e.what() << '\n';
        return 1;
    }
}
