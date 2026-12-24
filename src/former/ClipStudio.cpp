// ClipStudio.exe: passes everything on to Fragman.exe. Up to 0.1.4 the application had this name. Its updater,
// scheduled task and pinned shortcuts still start it.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR arguments, int)
{
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    path.resize(path.rfind(L'\\') + 1);
    path += L"Fragman.exe";

    std::wstring command = L"\"" + path + L"\" " + arguments;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
        return 1;
    }
    AllowSetForegroundWindow(process.dwProcessId);
    CloseHandle(process.hThread);

    // The old updater rolls back if the new version fails to start, which it learns from this exit code.
    DWORD exitCode = 0;
    if (wcsstr(arguments, L"--updated") && WaitForSingleObject(process.hProcess, 60 * 1000) == WAIT_OBJECT_0) {
        GetExitCodeProcess(process.hProcess, &exitCode);
    }
    CloseHandle(process.hProcess);
    return static_cast<int>(exitCode);
}
