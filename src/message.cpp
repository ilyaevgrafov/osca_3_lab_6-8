#include "message.hpp"

#include <charconv>
#include <iterator>
#include <limits>
#include <sstream>

namespace {

const char* types[] = {"Get", "Set", "Ping", "Reparent", "Stop",
                       "Ready", "Result", "Pong", "Ack", "Error"};
const char* statuses[] = {"Ok", "KeyNotFound", "Unavailable", "Invalid", "InternalError"};

bool read_unsigned(std::istream& in, std::uint64_t& value) {
    std::string word;
    if (!(in >> word)) return false;
    auto result = std::from_chars(word.data(), word.data() + word.size(), value);
    return result.ec == std::errc{} && result.ptr == word.data() + word.size();
}

bool read_signed(std::istream& in, std::int64_t& value) {
    std::string word;
    if (!(in >> word)) return false;
    auto result = std::from_chars(word.data(), word.data() + word.size(), value);
    return result.ec == std::errc{} && result.ptr == word.data() + word.size();
}

bool read_id(std::istream& in, int& id) {
    std::int64_t value;
    if (!read_signed(in, value) || value < std::numeric_limits<int>::min() ||
        value > std::numeric_limits<int>::max()) return false;
    id = static_cast<int>(value);
    return true;
}

bool read_status(std::istream& in, Status& status) {
    std::string word;
    if (!(in >> word)) return false;
    for (std::size_t i = 0; i < std::size(statuses); ++i) {
        if (word == statuses[i]) {
            status = static_cast<Status>(i);
            return true;
        }
    }
    return false;
}

}

bool is_request(MessageType type) {
    return type <= MessageType::Stop;
}

std::string encode(const Message& m) {
    std::ostringstream out;
    out << types[static_cast<int>(m.type)] << ' ' << m.request_id << ' ' << m.id;
    if (is_request(m.type)) {
        out << ' ' << m.position << ' ' << m.route.size();
        for (int id : m.route) out << ' ' << id;
    }
    switch (m.type) {
        case MessageType::Get:
        case MessageType::Reparent:
            out << ' ' << m.text;
            break;
        case MessageType::Set:
            out << ' ' << m.text << ' ' << m.value.value();
            break;
        case MessageType::Ready:
            out << ' ' << m.pid;
            break;
        case MessageType::Result:
        case MessageType::Ack:
        case MessageType::Error:
            out << ' ' << statuses[static_cast<int>(m.status)];
            if (m.type == MessageType::Result && m.value) out << ' ' << *m.value;
            break;
        default:
            break;
    }
    return out.str();
}

bool decode(const std::string& data, Message& message) {
    Message m;
    std::istringstream in(data);
    std::string word;
    if (!(in >> word)) return false;
    std::size_t type = 0;
    while (type < std::size(types) && word != types[type]) ++type;
    if (type == std::size(types)) return false;
    m.type = static_cast<MessageType>(type);
    if (!read_unsigned(in, m.request_id) || !m.request_id || !read_id(in, m.id)) return false;

    if (is_request(m.type)) {
        std::uint64_t position, count;
        if (!read_unsigned(in, position) || !read_unsigned(in, count) ||
            position >= count || count > data.size()) return false;
        m.position = static_cast<std::size_t>(position);
        for (std::uint64_t i = 0; i < count; ++i) {
            int id;
            if (!read_id(in, id)) return false;
            m.route.push_back(id);
        }
        if (m.route.back() != m.id) return false;
    }

    std::int64_t value;
    switch (m.type) {
        case MessageType::Get:
        case MessageType::Reparent:
            if (!(in >> m.text)) return false;
            break;
        case MessageType::Set:
            if (!(in >> m.text) || !read_signed(in, value)) return false;
            m.value = value;
            break;
        case MessageType::Ready:
            if (!read_id(in, m.pid) || m.pid <= 0) return false;
            break;
        case MessageType::Result:
        case MessageType::Ack:
        case MessageType::Error:
            if (!read_status(in, m.status)) return false;
            in >> std::ws;
            if (m.type == MessageType::Result && m.status == Status::Ok && !in.eof()) {
                if (!read_signed(in, value)) return false;
                m.value = value;
            }
            break;
        default:
            break;
    }
    in >> std::ws;
    if (!in.eof()) return false;
    message = std::move(m);
    return true;
}
