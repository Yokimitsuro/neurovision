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

void read_messages(HANDLE input, const AssistantProcess::Sink& sink) {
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
            accept(line, sink);
            start = end + 1;
        }
        pending.erase(0, start);
        if (pending.size() > 8192) {
            pending.clear();
        }
    }
    sink({AssistantSignal::stopped, 0, {}});
}

}  // namespace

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

AssistantProcess::~AssistantProcess() { stop(); }

bool AssistantProcess::start(const std::wstring& identifier, const wchar_t* language, const AssistantSettings& settings, Sink sink) {
    stop();
    const auto root = program_path().parent_path();
    const auto script = root / L"cli" / L"neurovision_ai.py";
    if (!std::filesystem::is_regular_file(script)) {
        return false;
    }
    std::wstring python(32768, L'\0');
    const auto length = SearchPathW(nullptr, L"python.exe", nullptr, static_cast<DWORD>(python.size()), python.data(), nullptr);
    if (!length || length >= python.size()) {
        return false;
    }
    python.resize(length);
    Handle job(CreateJobObjectW(nullptr, nullptr), CloseHandle);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        return false;
    }

    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &inherit, 0)) {
        return false;
    }
    Handle output(read, CloseHandle), child_output(write, CloseHandle);
    if (!SetHandleInformation(output.get(), HANDLE_FLAG_INHERIT, 0)) {
        return false;
    }
    if (!CreatePipe(&read, &write, &inherit, 0)) {
        return false;
    }
    Handle child_input(read, CloseHandle), configuration(write, CloseHandle);
    if (!SetHandleInformation(configuration.get(), HANDLE_FLAG_INHERIT, 0)) {
        return false;
    }
    const auto null = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  &inherit, OPEN_EXISTING, 0, nullptr);
    if (null == INVALID_HANDLE_VALUE) {
        return false;
    }
    Handle child_null(null, CloseHandle);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = child_input.get();
    startup.hStdOutput = child_output.get();
    startup.hStdError = child_null.get();
    PROCESS_INFORMATION child{};
    auto args = L"\"" + python + L"\" -I -B \"" + script.native() + L"\" --language " + language + L" --config-stdin";
    if (!identifier.empty()) args += L" --private " + identifier;
    if (settings.test_connection) args += L" --test-connection";
    if (!CreateProcessW(python.c_str(), args.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
                        nullptr, root.c_str(), &startup, &child)) {
        return false;
    }
    Handle process(child.hProcess, CloseHandle), thread(child.hThread, CloseHandle);
    if (!AssignProcessToJobObject(job.get(), process.get()) || ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
        TerminateProcess(process.get(), 1);
        return false;
    }
    child_output.reset();
    child_input.reset();
    constexpr std::array providers{"local", "codex", "claude", "compatible"};
    std::ostringstream json;
    json << "{\"provider\":\"" << providers[static_cast<std::size_t>(settings.provider)]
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
    const auto input = std::move(json).str();
    DWORD count = 0;
    const auto size = static_cast<DWORD>(input.size());
    if (!WriteFile(configuration.get(), input.data(), size, &count, nullptr) || count != size) {
        return false;
    }
    configuration.reset();
    job_ = job.release();
    reader_ = std::jthread([pipe = std::move(output), deliver = std::move(sink)] { read_messages(pipe.get(), deliver); });
    return true;
}

void AssistantProcess::stop() {
    if (job_) {
        CloseHandle(job_);
        job_ = nullptr;
    }
    if (reader_.joinable()) {
        reader_.join();
    }
}

}  // namespace neurovision
