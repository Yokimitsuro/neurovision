#pragma once

#include "vision/camera_motion.hpp"
#include "vision/scene.hpp"

#include <windows.h>

#include <ostream>
#include <string>
#include <string_view>

namespace neurovision {

inline void write_json_text(std::ostream& output, std::wstring_view value) {
    const auto length = static_cast<int>(value.size());
    const auto byte_count = WideCharToMultiByte(CP_UTF8, 0, value.data(), length, nullptr, 0, nullptr, nullptr);
    std::string bytes(byte_count, '\0');
    if (byte_count) {
        WideCharToMultiByte(CP_UTF8, 0, value.data(), length, bytes.data(), byte_count, nullptr, nullptr);
    }
    output << '"';
    constexpr char hex[] = "0123456789abcdef";
    for (const unsigned char ch : bytes) {
        if (ch < 32) {
            output << "\\u00" << hex[ch >> 4] << hex[ch & 15];
        } else {
            if (ch == '"' || ch == '\\') {
                output << '\\';
            }
            output << static_cast<char>(ch);
        }
    }
    output << '"';
}

inline void write_camera_mark(std::ostream& output, const CameraMark& mark) {
    output << "\"camera_id\":" << mark.id << ",\"time_ms\":" << mark.time
           << ",\"kind\":\"" << (mark.return_time ? "rapid_return" : "abrupt_shift") << "\""
           << ",\"x_per_mille\":" << mark.x_per_mille << ",\"y_per_mille\":" << mark.y_per_mille
           << ",\"match_improvement_percent\":" << mark.match_improvement_percent << ",\"return_time_ms\":";
    if (mark.return_time) {
        output << *mark.return_time;
    } else {
        output << "null";
    }
}

inline void write_scene_mark(std::ostream& output, const SceneMark& mark) {
    const char* kind = "scene_change";
    if (mark.kind == SceneKind::dark) {
        kind = "near_dark";
    } else if (mark.kind == SceneKind::still) {
        kind = "near_static";
    }
    output << "\"scene_id\":" << mark.id << ",\"time_ms\":" << mark.time << ",\"kind\":\"" << kind
           << "\",\"end_time_ms\":";
    if (mark.end_time) {
        output << *mark.end_time;
    } else {
        output << "null";
    }
    if (mark.kind == SceneKind::change) {
        output << ",\"changed_percent\":" << mark.changed_percent;
    }
}

}  // namespace neurovision
