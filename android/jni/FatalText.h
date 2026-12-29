// The one line the log's end shows for a fatal engine message (BF2Log::displayErrorWindow's text): what it says
// and where, for the launcher and for tools/crash_logs.py. No Android in here: tools/test_fatal_text.sh runs it.
#pragma once
#include <string>

inline std::string bf2FatalLine(const std::string& text)
{
    auto field = [&](const char* name) {
        const std::string key = std::string("\n") + name + ":";
        std::size_t at = text.find(key);
        if (at == std::string::npos) return std::string();
        at += key.size();
        std::string line = text.substr(at, text.find('\n', at) - at);
        const std::size_t from = line.find_first_not_of(" \t\r"), to = line.find_last_not_of(" \t\r");
        return from == std::string::npos ? std::string() : line.substr(from, to - from + 1);
    };
    std::string says = field("Text");
    if (says.empty()) says = field("Expression");
    if (says.empty()) says = text.substr(0, text.find('\n'));
    if (says.size() > 300) says.resize(300);
    std::string file = field("File");
    const std::size_t slash = file.find_last_of("/\\");
    if (slash != std::string::npos) file.erase(0, slash + 1);
    return file.empty() ? says : says + " (" + file + ":" + field("Line") + ")";
}
