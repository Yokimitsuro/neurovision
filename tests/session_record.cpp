#include "desktop/model/session_record.hpp"
#include "desktop/model/timeline_rows.hpp"

#include <iostream>

namespace {

using namespace neurovision;
using namespace neurovision::desktop;

bool check(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

Event activity(std::uint64_t id, Phase phase, Milliseconds time) {
    return {phase, time, Activity{id, {0, 0, 32, 32}, {0, 0, 32, 32}, time, time, time, 1}};
}

Reading reading(std::uint64_t id, Milliseconds time, const wchar_t* text, ReadingKind kind = ReadingKind::text) {
    return {{id, time, {0, 0, 32, 32}}, kind, text};
}

}  // namespace

int main() {
    SessionRecord record;
    bool ok = true;

    ok &= check(record.apply(activity(1, Phase::started, 100)), "A new activity must add a timeline row");
    ok &= check(record.apply(activity(1, Phase::updated, 200)) && record.rows().size() == 1 &&
                    record.rows().at(1).event.phase == Phase::updated,
                "An update must replace the row of the same activity");

    ok &= check(record.apply(reading(1, 250, L"Copia completa")), "A reading for a visible row changes the timeline");
    ok &= check(record.apply(reading(1, 260, L"Error al copiar", ReadingKind::possible_error)) &&
                    record.rows().at(1).preferred()->kind == ReadingKind::possible_error,
                "The row must prefer a possible error over plain text");
    ok &= check(!record.apply(reading(99, 270, L"Texto sin fila")) && record.review(1000).evidence.size() == 3,
                "A reading without a row stays in the memory only");

    ok &= check(record.apply(CameraMark{7, 300, 120, -40, 90, {}}) && record.rows().contains(camera_row_tag | 7),
                "A camera marker becomes its own row");
    ok &= check(record.apply(CameraMark{7, 300, 120, -40, 90, 360}) &&
                    record.rows().at(camera_row_tag | 7).camera->return_time == 360 && record.time() == 360,
                "A return updates the same camera row and advances the session time");
    ok &= check(record.apply(SceneMark{3, SceneKind::dark, 400, 900, 0}) && record.rows().contains(scene_row_tag | 3),
                "A scene marker becomes its own row");

    ok &= check(!record.apply(SessionStats{5000, 10, 0, 0, false}) && record.time() == 5000,
                "Statistics move the session time without changing the timeline");
    const auto recent = record.recent_activity();
    ok &= check(recent.size() == 1 && recent[0].activity.id == 1, "Only activities, not markers, are shared as activity");
    record.apply(activity(2, Phase::started, 5100));
    record.apply(activity(1, Phase::updated, 5200));
    const auto ordered = record.recent_activity();
    ok &= check(ordered.size() == 2 && ordered[0].activity.id == 2 && ordered[1].activity.id == 1,
                "Shared activity must end with the most recently seen change, even one that started first");
    record.apply(Speech{0, 5300, 6100, L"es", L"Hola"});
    record.apply(Speech{0, 6200, 6900, L"es", L"Adiós"});
    const auto heard = record.recent_speech();
    ok &= check(heard.size() == 2 && heard[0].id == 1 && heard[1].id == 2 && record.time() == 6900,
                "Speech keeps its order, gets ids and moves the session time");
    ok &= check(record.rows().contains(speech_row_tag | 2) && !record.rows().at(speech_row_tag | 2).marker() &&
                    record.rows().at(speech_row_tag | 2).event.activity.first_seen == 6200,
                "Speech becomes its own timeline row, not a visual marker");
    const auto shared = record.recent_activity();
    ok &= check(std::ranges::none_of(shared, [](const Event& event) { return event.activity.id & camera_row_tag; }),
                "Speech rows are not shared as visual activity");

    record.clear();
    ok &= check(record.rows().empty() && record.time() == 0 && record.review(1000).evidence.empty(),
                "Clearing must forget rows, memory and time");
    return ok ? 0 : 1;
}
