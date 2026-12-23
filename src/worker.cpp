#include "transport.hpp"

#include <cerrno>
#include <iostream>
#include <map>
#include <memory>
#include <unistd.h>

namespace {

Message reply(const Message& request, int id, MessageType type, Status status = Status::Ok) {
    Message response;
    response.type = type;
    response.request_id = request.request_id;
    response.id = id;
    response.status = status;
    return response;
}

class Worker {
public:
    Worker(int id, const std::string& endpoint, const std::string& parent, std::uint64_t startup)
        : id_(id), startup_(startup), router_(context_, ZMQ_ROUTER, endpoint),
          dealer_(std::make_unique<Socket>(context_, ZMQ_DEALER, parent, id)),
          parent_(parent) {}

    int run() {
        Message ready;
        ready.type = MessageType::Ready;
        ready.id = id_;
        ready.request_id = startup_;
        ready.pid = getpid();
        if (!dealer_->send(ready, 0, 4000)) return 1;

        while (true) {
            zmq_pollitem_t items[] = {
                {dealer_->handle(), 0, ZMQ_POLLIN, 0},
                {router_.handle(), 0, ZMQ_POLLIN, 0}
            };
            if (zmq_poll(items, 2, -1) < 0) {
                if (zmq_errno() == EINTR) continue;
                return 1;
            }
            Message m;
            if ((items[0].revents & ZMQ_POLLIN) && dealer_->receive(m) && !request(m))
                return 0;
            if ((items[1].revents & ZMQ_POLLIN) && router_.receive(m) && !is_request(m.type))
                dealer_->send(m);
        }
    }

private:
    int id_;
    std::uint64_t startup_;
    std::uint64_t last_reparent_ = 0;
    Context context_;
    Socket router_;
    std::unique_ptr<Socket> dealer_;
    std::string parent_;
    std::map<std::string, std::int64_t> dictionary_;

    void reparent(const Message& m) {
        if (m.request_id <= last_reparent_) {
            dealer_->send(reply(m, id_, MessageType::Error, Status::Unavailable));
            return;
        }
        last_reparent_ = m.request_id;
        Message ack = reply(m, id_, MessageType::Ack);
        if (m.text == parent_) {
            dealer_->send(ack, 0, 1000);
            return;
        }
        try {
            auto next = std::make_unique<Socket>(context_, ZMQ_DEALER, m.text, id_);
            if (next->send(ack, 0, 1000)) {
                dealer_ = std::move(next);
                parent_ = m.text;
                return;
            }
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
        }
        dealer_->send(reply(m, id_, MessageType::Error, Status::Unavailable));
    }

    bool request(Message& m) {
        if (!is_request(m.type)) return true;
        if (m.route[m.position] != id_) {
            dealer_->send(reply(m, id_, MessageType::Error, Status::Unavailable));
            return true;
        }
        if (m.position + 1 < m.route.size()) {
            ++m.position;
            if (!router_.send(m, m.route[m.position]))
                dealer_->send(reply(m, id_, MessageType::Error, Status::Unavailable));
            return true;
        }
        if (m.id != id_ || m.request_id < startup_) {
            dealer_->send(reply(m, id_, MessageType::Error, Status::Unavailable));
            return true;
        }

        Message response = reply(m, id_, MessageType::Result);
        switch (m.type) {
            case MessageType::Set:
                dictionary_[m.text] = *m.value;
                break;
            case MessageType::Get: {
                auto it = dictionary_.find(m.text);
                if (it == dictionary_.end()) response.status = Status::KeyNotFound;
                else response.value = it->second;
                break;
            }
            case MessageType::Ping:
                response.type = MessageType::Pong;
                break;
            case MessageType::Reparent:
                reparent(m);
                return true;
            case MessageType::Stop:
                return false;
            default:
                return true;
        }
        dealer_->send(response);
        return true;
    }
};

}

int main(int argc, char* argv[]) {
    if (argc != 5) return 1;
    try {
        Worker worker(std::stoi(argv[1]), argv[2], argv[3], std::stoull(argv[4]));
        return worker.run();
    } catch (const std::exception& e) {
        std::cerr << "worker: " << e.what() << '\n';
        return 1;
    }
}
