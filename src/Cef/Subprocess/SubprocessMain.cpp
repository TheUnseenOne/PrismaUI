#include <windows.h>
// tlhelp32.h requires windows.h first.
#include <tlhelp32.h>

#include "Cef/Subprocess/PrismaCefApp.h"
#include "include/cef_app.h"

namespace {
    // Windows applies EcoQoS/power throttling to window-less background processes. Opt out so the
    // CEF renderer (and other helpers) keep full CPU speed while the game is in the foreground.
    void DisablePowerThrottling() {
        PROCESS_POWER_THROTTLING_STATE state{};
        state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        state.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
        state.StateMask = 0;
        SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state));
    }

    constexpr UINT kParentExitedExitCode = 1;

    [[noreturn]] void TerminateSelf() {
        TerminateProcess(GetCurrentProcess(), kParentExitedExitCode);
        __assume(0);
    }

    DWORD FindParentProcessId() {
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) {
            return 0;
        }
        const DWORD selfPid = GetCurrentProcessId();
        DWORD parentPid = 0;
        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        for (BOOL ok = Process32FirstW(snapshot, &entry); ok; ok = Process32NextW(snapshot, &entry)) {
            if (entry.th32ProcessID == selfPid) {
                parentPid = entry.th32ParentProcessID;
                break;
            }
        }
        CloseHandle(snapshot);
        return parentPid;
    }

    void CALLBACK OnParentExited(PVOID, BOOLEAN) { TerminateSelf(); }

    // Safety net: if Skyrim crashes or is killed without CefShutdown, helpers would otherwise linger.
    // Terminate (not ExitProcess) to avoid loader-lock/atexit deadlocks in a teardown nobody waits for.
    void WatchParentProcess() {
        const DWORD parentPid = FindParentProcessId();
        if (parentPid == 0) {
            return;
        }
        HANDLE parent = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parentPid);
        if (!parent) {
            if (GetLastError() == ERROR_INVALID_PARAMETER) {
                TerminateSelf();  // Parent PID no longer exists.
            }
            return;  // e.g. access denied: don't kill a working helper.
        }
        // PID reuse guard: a process created after us cannot be our parent.
        FILETIME parentCreated{}, selfCreated{}, unused1{}, unused2{}, unused3{};
        if (GetProcessTimes(parent, &parentCreated, &unused1, &unused2, &unused3) &&
            GetProcessTimes(GetCurrentProcess(), &selfCreated, &unused1, &unused2, &unused3) &&
            CompareFileTime(&parentCreated, &selfCreated) > 0) {
            TerminateSelf();
        }
        // The parent handle is intentionally leaked; it must stay open for the process lifetime.
        HANDLE wait = nullptr;
        if (!RegisterWaitForSingleObject(&wait, parent, OnParentExited, nullptr, INFINITE, WT_EXECUTEONLYONCE)) {
            CloseHandle(parent);
        }
    }

    int RunCefSubprocess(HINSTANCE instance) {
        DisablePowerThrottling();
        WatchParentProcess();
        CefMainArgs mainArgs(instance);
        CefRefPtr<CefApp> app = PrismaUI::Cef::CreatePrismaCefApp();

        const int exitCode = CefExecuteProcess(mainArgs, app, nullptr);
        return exitCode >= 0 ? exitCode : 0;
    }
}

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) { return RunCefSubprocess(instance); }
