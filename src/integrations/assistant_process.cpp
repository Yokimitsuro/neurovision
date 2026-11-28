#include "integrations/assistant_process.hpp"
#include "integrations/json_text.hpp"

#include <objbase.h>

#include <array>
#include <charconv>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string_view>

namespace neurovision {
namespace {

using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

std::filesystem::path program_path() {
    std::wstring path(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) {
        return {};
    }
    path.resize(length);
    return path;
}

std::wstring wide(std::string_view value) {
    const int size = static_cast<int>(value.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, nullptr, 0);
    std::wstring result(length, L'\0');
    if (length) {
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, result.data(), length);
    }
    return result;
}

void accept(std::string_view line, const AssistantProcess::Sink& sink) {
    if (line.starts_with("alert\t")) {
        line.remove_prefix(6);
        const auto separator = line.find('\t');
        if (separator != line.npos) {
            Milliseconds time = 0;
            const auto [end, error] = std::from_chars(line.data(), line.data() + separator, time);
            if (error == std::errc{} && end == line.data() + separator && time >= 0) {
                auto text = wide(line.substr(separator + 1));
                if (!text.empty()) {
                    sink({AssistantSignal::alert, time, std::move(text)});
                }
            }
        }
    } else if (line.starts_with("error\t")) {
        sink({AssistantSignal::error, 0, wide(line.substr(6))});
    } else if (line.starts_with("retry\t")) {
        sink({AssistantSignal::retrying, 0, wide(line.substr(6))});
    } else if (line == "state\tready") {
        sink({AssistantSignal::ready, 0, {}});
    }
}

void read_lines(HANDLE input, const PythonHelper::LineSink& on_line, const PythonHelper::ExitSink& on_exit) {
    std::array<char, 4096> bytes;
    DWORD size;
    std::string pending;
    while (ReadFile(input, bytes.data(), static_cast<DWORD>(bytes.size()), &size, nullptr) && size) {
        pending.append(bytes.data(), size);
        std::size_t start = 0;
        for (auto end = pending.find('\n', start); end != pending.npos; end = pending.find('\n', start)) {
            auto line = std::string_view(pending).substr(start, end - start);
            if (!line.empty() && line.back() == '\r') {
                line.remove_suffix(1);
            }
            on_line(line);
            start = end + 1;
        }
        pending.erase(0, start);
        if (pending.size() > 8192) {
            pending.clear();
        }
    }
    on_exit();
}

const char* provider_name(AssistantProvider provider) {
    switch (provider) {
    case AssistantProvider::codex: return "codex";
    case AssistantProvider::claude: return "claude";
    case AssistantProvider::compatible: return "compatible";
    case AssistantProvider::local: break;
    }
    return "local";
}

bool store_alias_folder(std::wstring folder) {
    while (!folder.empty() && (folder.back() == L'\\' || folder.back() == L'/')) {
        folder.pop_back();
    }
    CharLowerBuffW(folder.data(), static_cast<DWORD>(folder.size()));
    return folder.ends_with(L"\\microsoft\\windowsapps");
}

}  // namespace

std::wstring find_python(const std::filesystem::path& application, std::wstring_view search_path) {
    // The current folder must never supply the interpreter that receives API keys, and the Store alias
    // only opens the Microsoft Store, so neither is searched.
    std::vector<std::wstring> folders{application.native()};
    while (!search_path.empty()) {
        const auto separator = search_path.find(L';');
        auto folder = search_path.substr(0, separator);
        search_path = separator == search_path.npos ? std::wstring_view{} : search_path.substr(separator + 1);
        if (folder.size() >= 2 && folder.front() == L'"' && folder.back() == L'"') {
            folder = folder.substr(1, folder.size() - 2);
        }
        if (!folder.empty()) {
            folders.emplace_back(folder);
        }
    }
    for (const auto& folder : folders) {
        const std::filesystem::path directory(folder);
        if (!directory.is_absolute() || store_alias_folder(folder)) {
            continue;
        }
        const auto candidate = directory / L"python.exe";
        std::error_code error;
        if (std::filesystem::is_regular_file(candidate, error)) {
            return candidate.native();
        }
    }
    return {};
}

std::wstring private_feed_identifier() {
    GUID id{};
    if (FAILED(CoCreateGuid(&id))) {
        return {};
    }
    wchar_t buffer[39]{};
    if (!StringFromGUID2(id, buffer, 39)) {
        return {};
    }
    std::wstring result;
    for (const wchar_t ch : buffer) {
        if ((ch >= L'0' && ch <= L'9') || (ch >= L'A' && ch <= L'F')) {
            result += ch;
        }
    }
    return result;
}

std::filesystem::path application_folder() { return program_path().parent_path(); }

PythonHelper::~PythonHelper() { stop(); }

AssistantStart PythonHelper::start(const std::filesystem::path& script, const std::wstring& arguments, std::string input,
                                   LineSink on_line, ExitSink on_exit) {
    stop();
    const auto root = application_folder();
    std::error_code missing;
    if (!std::filesystem::is_regular_file(script, missing)) {
        return AssistantStart::missing_script;
    }
    std::wstring search_path(GetEnvironmentVariableW(L"PATH", nullptr, 0), L'\0');
    search_path.resize(search_path.empty() ? 0 :
                       GetEnvironmentVariableW(L"PATH", search_path.data(), static_cast<DWORD>(search_path.size())));
    const auto python = find_python(root, search_path);
    if (python.empty()) {
        return AssistantStart::missing_python;
    }
    Handle job(CreateJobObjectW(nullptr, nullptr), CloseHandle);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        return AssistantStart::failed;
    }

    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &inherit, 0)) {
        return AssistantStart::failed;
    }
    Handle output(read, CloseHandle), child_output(write, CloseHandle);
    if (!SetHandleInformation(output.get(), HANDLE_FLAG_INHERIT, 0)) {
        return AssistantStart::failed;
    }
    if (!CreatePipe(&read, &write, &inherit, 0)) {
        return AssistantStart::failed;
    }
    Handle child_input(read, CloseHandle), configuration(write, CloseHandle);
    if (!SetHandleInformation(configuration.get(), HANDLE_FLAG_INHERIT, 0)) {
        return AssistantStart::failed;
    }
    const auto null = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  &inherit, OPEN_EXISTING, 0, nullptr);
    if (null == INVALID_HANDLE_VALUE) {
        return AssistantStart::failed;
    }
    Handle child_null(null, CloseHandle);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = child_input.get();
    startup.hStdOutput = child_output.get();
    startup.hStdError = child_null.get();
    PROCESS_INFORMATION child{};
    auto command = L"\"" + python + L"\" -I -B \"" + script.native() + L"\" " + arguments;
    if (!CreateProcessW(python.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
                        nullptr, root.c_str(), &startup, &child)) {
        return AssistantStart::failed;
    }
    Handle process(child.hProcess, CloseHandle), thread(child.hThread, CloseHandle);
    if (!AssignProcessToJobObject(job.get(), process.get()) || ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
        TerminateProcess(process.get(), 1);
        return AssistantStart::failed;
    }
    child_output.reset();
    child_input.reset();
    job_ = job.release();
    reader_ = std::jthread([pipe = std::move(output), line = std::move(on_line), exit = std::move(on_exit)] {
        read_lines(pipe.get(), line, exit);
    });
    // The input can exceed the pipe buffer, so the caller never waits for Python to start reading it.
    // Closing the job ends the child, which breaks the pipe and releases this writer.
    writer_ = std::jthread([pipe = std::move(configuration), input = std::move(input)]() mutable {
        DWORD count = 0;
        if (!input.empty()) {
            WriteFile(pipe.get(), input.data(), static_cast<DWORD>(input.size()), &count, nullptr);
            SecureZeroMemory(input.data(), input.size());
        }
    });
    return AssistantStart::started;
}

void PythonHelper::stop() {
    if (job_) {
        CloseHandle(job_);
        job_ = nullptr;
    }
    if (writer_.joinable()) {
        writer_.join();
    }
    if (reader_.joinable()) {
        reader_.join();
    }
}

AssistantStart AssistantProcess::start(const std::wstring& identifier, const wchar_t* language,
                                       const AssistantSettings& settings, Sink sink) {
    auto arguments = std::wstring(L"--language ") + language + L" --config-stdin";
    if (!identifier.empty()) arguments += L" --private " + identifier;
    if (settings.test_connection) arguments += L" --test-connection";
    std::ostringstream json;
    json << "{\"provider\":\"" << provider_name(settings.provider)
         << "\",\"narrative\":" << std::boolalpha << settings.narrative << ",\"endpoint\":";
    write_json_text(json, settings.endpoint);
    json << ",\"model\":";
    write_json_text(json, settings.model);
    json << ",\"key\":";
    write_json_text(json, settings.key);
    json << ",\"history\":[";
    for (std::size_t i = 0; i < settings.history.size(); ++i) {
        const auto& entry = settings.history[i];
        if (i) json << ',';
        json << '[' << entry.time << ',';
        write_json_text(json, entry.text);
        json << ']';
    }
    json << "]}\n";
    // The configuration holds the API key; the helper wipes its copy once it is written.
    auto input = std::move(json).str();
    return helper_.start(application_folder() / L"cli" / L"neurovision_ai.py", arguments, std::move(input),
                         [sink](std::string_view line) { accept(line, sink); },
                         [sink] { sink({AssistantSignal::stopped, 0, {}}); });
}

}  // namespace neurovision
