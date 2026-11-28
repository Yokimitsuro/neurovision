#pragma once

#include "vision/perception.hpp"

#include <windows.h>

#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace neurovision {

enum class AssistantSignal { loading, ready, retrying, alert, error, stopped };
enum class AssistantProvider { local, codex, claude, compatible };

struct AssistantMessage {
    AssistantSignal signal;
    Milliseconds time = 0;
    std::wstring text;
};

struct AssistantSettings {
    AssistantProvider provider = AssistantProvider::local;
    bool narrative = false;
    std::wstring endpoint;
    std::wstring model;
    std::wstring key;
    std::vector<AssistantMessage> history;
    bool test_connection = false;
};

std::wstring private_feed_identifier();

class AssistantProcess {
public:
    using Sink = std::function<void(AssistantMessage)>;

    AssistantProcess() = default;
    ~AssistantProcess();
    AssistantProcess(const AssistantProcess&) = delete;
    AssistantProcess& operator=(const AssistantProcess&) = delete;

    bool start(const std::wstring& identifier, const wchar_t* language, const AssistantSettings& settings, Sink sink);
    void stop();

private:
    HANDLE job_ = nullptr;
    std::jthread reader_;
};

}  // namespace neurovision
