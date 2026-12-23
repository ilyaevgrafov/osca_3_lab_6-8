#pragma once

#include <string>
#include <cstdint>

enum class CommandType { Invalid, Empty, Create, Remove, Get, Set, Ping, Exit };

struct Command {
    CommandType type = CommandType::Invalid;
    int id = 0;
    std::string key;
    std::int64_t value = 0;
};

Command parse_command(const std::string& line);
