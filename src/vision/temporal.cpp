#include "vision/temporal.hpp"

#include <algorithm>
#include <string_view>

namespace neurovision {
namespace {

std::wstring normalized(std::wstring value) {
    CharLowerBuffW(value.data(), static_cast<DWORD>(value.size()));
    constexpr std::wstring_view accented = L"àáâäèéêëìíîïòóôöùúûüç’";
    constexpr std::wstring_view plain = L"aaaaeeeeiiiioooouuuuc'";
    bool space = true;
    std::wstring result;
    result.reserve(value.size() + 2);
    result += L' ';
    for (auto ch : value) {
        if (const auto position = accented.find(ch); position != accented.npos) {
            ch = plain[position];
        }
        if ((ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9') || ch == L'\'') {
            result += ch;
            space = false;
        } else if (!space) {
            result += L' ';
            space = true;
        }
    }
    if (!space) {
        result += L' ';
    }
    return result;
}

enum class Signal { none, loss, retry, recovery };

Signal connection_signal(const std::wstring& text) {
    const auto has = [&](std::initializer_list<std::wstring_view> phrases) {
        return std::ranges::any_of(phrases, [&](const auto phrase) { return text.find(phrase) != text.npos; });
    };
    if (has({L" connexion non retablie ", L" conexion no restablecida ", L" connection not restored ",
             L" no se restablecio ", L" failed to restore ", L" echec de reconnexion "})) {
        return Signal::none;
    }
    if (has({L" conexion restablecida ", L" conexion recuperada ", L" connection restored ",
             L" reconnected ", L" connexion retablie ", L" reconnecte ", L" reconnectee "})) {
        return Signal::recovery;
    }
    if (has({L" conexion perdida ", L" se perdio la conexion ", L" connection lost ",
             L" network disconnected ", L" connexion perdue ", L" perte de connexion "})) {
        return Signal::loss;
    }
    if (has({L" reconectando ", L" intentando reconectar ", L" reconnecting ", L" reconnexion en cours "})) {
        return Signal::retry;
    }
    return Signal::none;
}

}  // namespace

void TemporalMemory::remember(const Reading& reading) {
    if (readings_.size() >= 1024) {
        readings_.pop_front();
    }
    readings_.push_back(reading);
}

void TemporalMemory::remember(const CameraMark& mark) {
    if (!camera_marks_.empty() && camera_marks_.back().id == mark.id) {
        camera_marks_.back() = mark;
        return;
    }
    if (camera_marks_.size() == 192) {
        camera_marks_.pop_front();
    }
    camera_marks_.push_back(mark);
}

void TemporalMemory::remember(const SceneMark& mark) {
    const auto existing = std::ranges::find(scene_marks_, mark.id, &SceneMark::id);
    if (existing != scene_marks_.end()) {
        *existing = mark;
        return;
    }
    if (scene_marks_.size() == 192) {
        scene_marks_.pop_front();
    }
    scene_marks_.push_back(mark);
}

MemoryReport TemporalMemory::review(Milliseconds now, Milliseconds lookback) const {
    MemoryReport report;
    for (const auto& mark : camera_marks_) {
        if (mark.time >= now - lookback && mark.time <= now) {
            report.camera_marks.push_back(mark);
        }
    }
    for (const auto& mark : scene_marks_) {
        const auto end = mark.kind == SceneKind::change ? mark.time : mark.end_time.value_or(now);
        if (mark.time <= now && end >= now - lookback) {
            report.scene_marks.push_back(mark);
        }
    }
    std::ranges::sort(report.scene_marks, std::less{}, &SceneMark::time);
    for (const auto& reading : readings_) {
        if (reading.request.time >= now - lookback && reading.request.time <= now) {
            report.evidence.push_back(reading);
        }
    }
    std::ranges::stable_sort(report.evidence, std::less{}, [](const auto& r) { return r.request.time; });

    std::optional<Interruption> ongoing;
    for (const auto& reading : report.evidence) {
        switch (connection_signal(normalized(reading.text))) {
        case Signal::loss:
            if (!ongoing) {
                ongoing = Interruption{reading, {}, {}};
            }
            break;
        case Signal::retry:
            if (ongoing && !ongoing->retry) {
                ongoing->retry = reading;
            }
            break;
        case Signal::recovery:
            if (ongoing) {
                ongoing->recovery = reading;
                report.interruptions.push_back(std::move(*ongoing));
                ongoing.reset();
            }
            break;
        case Signal::none:
            break;
        }
    }
    if (ongoing) {
        report.interruptions.push_back(std::move(*ongoing));
    }
    return report;
}

}  // namespace neurovision
