#pragma once

#include "vision/perception.hpp"

#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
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

enum class AssistantStart { started, missing_script, missing_python, failed };

std::wstring private_feed_identifier();

// Looks in the application folder and the absolute folders of `search_path` (a PATH value) only.
std::wstring find_python(const std::filesystem::path& application, std::wstring_view search_path);

class AssistantProcess {
public:
    using Sink = std::function<void(AssistantMessage)>;

    AssistantProcess() = default;
    ~AssistantProcess();
    AssistantProcess(const AssistantProcess&) = delete;
    AssistantProcess& operator=(const AssistantProcess&) = delete;

    AssistantStart start(const std::wstring& identifier, const wchar_t* language, const AssistantSettings& settings,
                         Sink sink);
    void stop();

private:
    HANDLE job_ = nullptr;
    std::jthread writer_;
    std::jthread reader_;
};

}  // namespace neurovision
