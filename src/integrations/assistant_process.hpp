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

// The folder of the running executable.
std::filesystem::path application_folder();

// A Python script that runs hidden in a job object, so it ends with this process, and reports one line at a
// time on its standard output. `input` goes to its standard input and is wiped from memory once written.
class PythonHelper {
public:
    using LineSink = std::function<void(std::string_view line)>;
    using ExitSink = std::function<void()>;

    PythonHelper() = default;
    ~PythonHelper();
    PythonHelper(const PythonHelper&) = delete;
    PythonHelper& operator=(const PythonHelper&) = delete;

    AssistantStart start(const std::filesystem::path& script, const std::wstring& arguments, std::string input,
                         LineSink on_line, ExitSink on_exit);
    void stop();  // Ends the script and waits until its lines have been delivered.

private:
    HANDLE job_ = nullptr;
    std::jthread writer_;
    std::jthread reader_;
};

class AssistantProcess {
public:
    using Sink = std::function<void(AssistantMessage)>;

    AssistantStart start(const std::wstring& identifier, const wchar_t* language, const AssistantSettings& settings,
                         Sink sink);
    void stop() { helper_.stop(); }

private:
    PythonHelper helper_;
};

}  // namespace neurovision
