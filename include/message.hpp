#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <sys/types.h>

enum class MessageType { Get, Set, Ping, Reparent, Stop, Ready, Result, Pong, Ack, Error };
enum class Status { Ok, KeyNotFound, Unavailable, Invalid, InternalError };

struct Message {
    MessageType type = MessageType::Error;
    std::uint64_t request_id = 0;
    int id = 0;
    std::vector<int> route;
    std::size_t position = 0;
    std::string text;
    std::optional<std::int64_t> value;
    pid_t pid = 0;
    Status status = Status::Ok;
};

bool is_request(MessageType type);
std::string encode(const Message& message);
bool decode(const std::string& data, Message& message);
