#include "command.hpp"

#include <charconv>
#include <limits>
#include <sstream>
#include <vector>

namespace {

bool parse_number(const std::string& word, std::int64_t& value) {
    auto result = std::from_chars(word.data(), word.data() + word.size(), value);
    return result.ec == std::errc{} && result.ptr == word.data() + word.size();
}

bool parse_id(const std::string& word, int& id) {
    std::int64_t value;
    if (!parse_number(word, value) || value < std::numeric_limits<int>::min() ||
        value > std::numeric_limits<int>::max()) return false;
    id = static_cast<int>(value);
    return true;
}

}

Command parse_command(const std::string& line) {
    std::istringstream in(line);
    std::vector<std::string> args;
    std::string word;
    while (in >> word) args.push_back(word);
    Command c;
    if (args.empty()) {
        c.type = CommandType::Empty;
        return c;
    }
    if (args[0] == "exit" && args.size() == 1) {
        c.type = CommandType::Exit;
        return c;
    }
    if (args.size() < 2 || !parse_id(args[1], c.id)) return {};
    if (args[0] == "create" && (args.size() == 2 || args.size() == 3)) {
        int ignored;
        if (args.size() == 3 && !parse_id(args[2], ignored)) return {};
        c.type = CommandType::Create;
    } else if (args[0] == "remove" && args.size() == 2) {
        c.type = CommandType::Remove;
    } else if (args[0] == "ping" && args.size() == 2) {
        c.type = CommandType::Ping;
    } else if (args[0] == "exec" && (args.size() == 3 || args.size() == 4)) {
        c.key = args[2];
        if (c.key.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789")
             != std::string::npos) return {};
        c.type = CommandType::Get;
        if (args.size() == 4) {
            if (!parse_number(args[3], c.value)) return {};
            c.type = CommandType::Set;
        }
    }
    return c;
}
