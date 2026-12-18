#pragma once
#include <string>
namespace krkr::launch {
    void StartEvents(const std::string &version);
    void Event(const char *name);
    void Title(const std::string &title);
    void FinishEvents();
} // namespace krkr::launch
