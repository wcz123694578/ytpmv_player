#pragma once
#include <functional>
#include <map>
#include <vector>

template<typename... Args>
class Event {
    std::vector<std::function<void(Args...)>> handlers;
public:
    void Add(const std::function<void(Args...)>& h) {
        handlers.push_back(h);
    }

    void operator+=(const std::function<void(Args...)>& h) {
        Add(h);
    }

    void Invoke(Args... args) {
        for (auto& h : handlers)
            h(args...);
    }
};
