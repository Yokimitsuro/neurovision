#pragma once

#include "vision/perception.hpp"
#include <windows.h>
#include <string>

namespace neurovision::desktop {

std::wstring session_time(Milliseconds value);
std::wstring control_text(HWND control);
std::wstring preview(std::wstring text, std::size_t limit = 180);

}  // namespace neurovision::desktop
