/* crashfs_win_run: runs a program with crashfs_win.dll loaded into it before
 * any of its own code runs. Built only for the Windows tests.
 *
 *   crashfs_win_run.exe <crashfs_win.dll> <program> [arguments...]
 *
 * The program starts suspended; a thread of ours in it loads the DLL (the
 * DLL patches the program's import tables and says it is ready through the
 * event Local\crashfs-ready-<pid>), and only then does the program run. Its
 * exit code is ours; 98 means the recorder could not be put in place. The
 * program runs in a job that ends with this one, so that a test that gives
 * up on it leaves nothing running. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

static int fail(const char *why)
{
    fprintf(stderr, "crashfs_win_run: %s (error %lu)\n", why, (unsigned long)GetLastError());
    return 98;
}

/* Quotes one argument so that the C runtime's parser gives it back as is. */
static void put_arg(wchar_t *out, size_t *at, const wchar_t *a)
{
    int plain = a[0] != 0;
    for (const wchar_t *p = a; *p; p++)
        if (*p == L' ' || *p == L'\t' || *p == L'"' || *p == L'\n' || *p == L'\v') plain = 0;
    if (plain) {
        for (const wchar_t *p = a; *p; p++) out[(*at)++] = *p;
        return;
    }
    out[(*at)++] = L'"';
    for (const wchar_t *p = a;; p++) {
        size_t slashes = 0;
        while (*p == L'\\') { slashes++; p++; }
        if (!*p) {
            for (size_t i = 0; i < slashes * 2; i++) out[(*at)++] = L'\\';
            break;
        }
        if (*p == L'"') {
            for (size_t i = 0; i < slashes * 2 + 1; i++) out[(*at)++] = L'\\';
        } else {
            for (size_t i = 0; i < slashes; i++) out[(*at)++] = L'\\';
        }
        out[(*at)++] = *p;
    }
    out[(*at)++] = L'"';
}

int main(void)
{
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 3) {
        fprintf(stderr, "usage: crashfs_win_run.exe <crashfs_win.dll> <program> [arguments...]\n");
        return 98;
    }
    wchar_t dll[MAX_PATH * 4];
    DWORD dn = GetFullPathNameW(argv[1], MAX_PATH * 4, dll, NULL);
    if (!dn || dn >= MAX_PATH * 4) return fail("the DLL's path cannot be told");
    if (GetFileAttributesW(dll) == INVALID_FILE_ATTRIBUTES) return fail("no such DLL");

    size_t len = 1;
    for (int i = 2; i < argc; i++) len += wcslen(argv[i]) * 2 + 3;
    wchar_t *cmd = malloc(len * sizeof(wchar_t));
    if (!cmd) return fail("out of memory");
    size_t at = 0;
    for (int i = 2; i < argc; i++) {
        if (i > 2) cmd[at++] = L' ';
        put_arg(cmd, &at, argv[i]);
    }
    cmd[at] = 0;

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &si, &pi))
        return fail("cannot start the program");

    HANDLE job = CreateJobObjectW(NULL, NULL);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li;
        ZeroMemory(&li, sizeof(li));
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li)) ||
            !AssignProcessToJobObject(job, pi.hProcess)) {
            CloseHandle(job); /* wine, or a job already: carry on without */
            job = NULL;
        }
    }

    wchar_t evname[64];
    swprintf(evname, 64, L"Local\\crashfs-ready-%lu", (unsigned long)pi.dwProcessId);
    HANDLE ready = CreateEventW(NULL, TRUE, FALSE, evname);
    if (!ready) {
        TerminateProcess(pi.hProcess, 98);
        return fail("cannot make the ready event");
    }

    size_t bytes = (wcslen(dll) + 1) * sizeof(wchar_t);
    void *remote = VirtualAllocEx(pi.hProcess, NULL, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote || !WriteProcessMemory(pi.hProcess, remote, dll, bytes, NULL)) {
        TerminateProcess(pi.hProcess, 98);
        return fail("cannot write into the program");
    }
    /* kernel32 is at the same address in every process of a boot. */
    LPTHREAD_START_ROUTINE load =
        (LPTHREAD_START_ROUTINE)(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    HANDLE th = CreateRemoteThread(pi.hProcess, NULL, 0, load, remote, 0, NULL);
    if (!th) {
        TerminateProcess(pi.hProcess, 98);
        return fail("cannot start a thread in the program");
    }
    HANDLE both[2] = {th, pi.hProcess};
    WaitForMultipleObjects(2, both, FALSE, INFINITE);
    DWORD loaded = 0;
    GetExitCodeThread(th, &loaded);
    CloseHandle(th);
    VirtualFreeEx(pi.hProcess, remote, 0, MEM_RELEASE);
    if (WaitForSingleObject(ready, 0) != WAIT_OBJECT_0) {
        DWORD code = 0;
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &code))
            fprintf(stderr, "crashfs_win_run: the recorder stopped the program (exit %lu)\n", (unsigned long)code);
        TerminateProcess(pi.hProcess, 98);
        SetLastError(0);
        return fail(loaded ? "the recorder did not say it was ready" : "the recorder did not load");
    }
    CloseHandle(ready);

    if (ResumeThread(pi.hThread) == (DWORD)-1) {
        TerminateProcess(pi.hProcess, 98);
        return fail("cannot let the program run");
    }
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 98;
    if (!GetExitCodeProcess(pi.hProcess, &code)) code = 98;
    CloseHandle(pi.hProcess);
    if (job) CloseHandle(job);
    LocalFree(argv);
    free(cmd);
    return (int)code;
}
