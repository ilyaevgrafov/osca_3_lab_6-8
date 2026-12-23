#pragma once

#include "message.hpp"
#include <zmq.h>

class Context {
public:
    Context();
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;
    void* handle() const { return handle_; }

private:
    void* handle_;
};

class Socket {
public:
    Socket(Context& context, int type, const std::string& endpoint, int id = 0);
    ~Socket();
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    void* handle() const { return handle_; }

    bool send(const Message& message, int recipient = 0, int timeout_ms = 0);
    bool receive(Message& message);

private:
    void* handle_;
    bool router_;
};
