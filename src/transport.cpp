#include "transport.hpp"

#include <cerrno>
#include <stdexcept>

namespace {

std::runtime_error transport_error(const char* operation) {
    return std::runtime_error(std::string(operation) + ": " + zmq_strerror(zmq_errno()));
}

void option(void* socket, int name, int value) {
    if (zmq_setsockopt(socket, name, &value, sizeof(value)) != 0)
        throw transport_error("zmq_setsockopt");
}

bool receive_frame(void* socket, std::string& data, bool& more) {
    zmq_msg_t frame;
    if (zmq_msg_init(&frame) != 0) return false;
    if (zmq_msg_recv(&frame, socket, ZMQ_DONTWAIT) < 0) {
        zmq_msg_close(&frame);
        return false;
    }
    more = zmq_msg_more(&frame) != 0;
    data.assign(static_cast<const char*>(zmq_msg_data(&frame)), zmq_msg_size(&frame));
    zmq_msg_close(&frame);
    return true;
}

}

Context::Context() : handle_(zmq_ctx_new()) {
    if (!handle_) throw transport_error("zmq_ctx_new");
}

Context::~Context() {
    while (zmq_ctx_term(handle_) != 0 && zmq_errno() == EINTR) {}
}

Socket::Socket(Context& context, int type, const std::string& endpoint, int id)
    : handle_(zmq_socket(context.handle(), type)), router_(type == ZMQ_ROUTER) {
    if (!handle_) throw transport_error("zmq_socket");
    try {
        option(handle_, ZMQ_LINGER, 0);
        if (router_) {
            option(handle_, ZMQ_ROUTER_MANDATORY, 1);
            option(handle_, ZMQ_ROUTER_HANDOVER, 1);
            if (zmq_bind(handle_, endpoint.c_str()) != 0) throw transport_error("zmq_bind");
        } else {
            option(handle_, ZMQ_IMMEDIATE, 1);
            const std::string identity = std::to_string(id);
            if (zmq_setsockopt(handle_, ZMQ_ROUTING_ID, identity.data(), identity.size()) != 0 ||
                zmq_connect(handle_, endpoint.c_str()) != 0)
                throw transport_error("DEALER connect");
        }
    } catch (...) {
        zmq_close(handle_);
        throw;
    }
}

Socket::~Socket() {
    zmq_close(handle_);
}

bool Socket::send(const Message& message, int recipient, int timeout_ms) {
    if (timeout_ms > 0) {
        zmq_pollitem_t item{handle_, 0, ZMQ_POLLOUT, 0};
        if (zmq_poll(&item, 1, timeout_ms) <= 0 || !(item.revents & ZMQ_POLLOUT)) return false;
    }
    const std::string data = encode(message);
    if (router_) {
        const std::string identity = std::to_string(recipient);
        if (zmq_send(handle_, identity.data(), identity.size(), ZMQ_SNDMORE | ZMQ_DONTWAIT) < 0)
            return false;
    }
    return zmq_send(handle_, data.data(), data.size(), ZMQ_DONTWAIT) >= 0;
}

bool Socket::receive(Message& message) {
    std::string data;
    bool more = false;
    if (!receive_frame(handle_, data, more)) return false;
    if (router_) {
        if (!more || !receive_frame(handle_, data, more)) return false;
    }
    if (more) {

        while (more && receive_frame(handle_, data, more)) {}
        return false;
    }
    return decode(data, message);
}
