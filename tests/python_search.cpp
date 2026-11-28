#include "integrations/assistant_process.hpp"

#include <fstream>
#include <iostream>

int main() {
    namespace fs = std::filesystem;
    std::error_code error;
    const auto base = fs::temp_directory_path() / (L"neurovision-python-" + std::to_wstring(GetCurrentProcessId()));
    const auto app = base / L"app", current = base / L"current", bin = base / L"bin";
    const auto store = base / L"Microsoft" / L"WindowsApps";
    for (const auto& folder : {app, current, bin, store}) {
        fs::create_directories(folder, error);
    }
    for (const auto& folder : {current, bin, store}) {
        std::ofstream(folder / L"python.exe") << "stub";
    }
    const auto previous = fs::current_path(error);
    fs::current_path(current, error);

    // The current folder, relative entries and the Store alias are never used; quoted entries are.
    const auto search = L".;current;" + store.native() + L";\"" + bin.native() + L"\"";
    const bool from_path = neurovision::find_python(app, search) == (bin / L"python.exe").native();
    const bool nothing = neurovision::find_python(app, L".;" + store.native()).empty();
    std::ofstream(app / L"python.exe") << "stub";
    const bool bundled_first = neurovision::find_python(app, search) == (app / L"python.exe").native();

    fs::current_path(previous, error);
    fs::remove_all(base, error);
    if (from_path && nothing && bundled_first) return 0;
    std::cerr << "Python must come from the application folder or absolute PATH entries only.\n";
    return 1;
}
