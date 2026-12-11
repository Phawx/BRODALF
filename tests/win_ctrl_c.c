/* Ctrl+C at a command-line prompt on Windows (UX review 11, the part the
 * POSIX test, cli_dead_ends.py, cannot reach): the command ends at once with
 * exit 130, says it was cancelled, changes nothing and lets the catalog go,
 * so the next command opens it.
 *
 * brodalf-cli runs in a console of its own, as at a person's terminal. This
 * test attaches to that console, waits for the question on its screen, and
 * presses Ctrl+C there by writing the key into its input, as typing it
 * would. If that does not end the command, it sends the console a Ctrl+C
 * event as well (GenerateConsoleCtrlEvent, as a script would): the command
 * must end either way, and the test says which one ended it.
 *
 * Two prompts: the passphrase (read without echo, ReadConsoleW) and a
 * question to type a drive's name back (a plain line, fgets).
 *
 * Run as  test_win_ctrl_c <brodalf-cli.exe> <work folder>. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static int failures;

#define FAIL(...)                                                                                                       \
    do {                                                                                                                \
        printf("FAIL: " __VA_ARGS__);                                                                                   \
        printf("\n");                                                                                                   \
        fflush(stdout);                                                                                                 \
        failures++;                                                                                                     \
    } while (0)

static wchar_t g_cli[MAX_PATH * 2];
static wchar_t g_work[MAX_PATH * 2];

/* Run the command line, hidden, from the work folder; its exit code, or -1. */
static int run(const wchar_t *args)
{
    wchar_t cmd[4096];
    _snwprintf(cmd, 4096, L"\"%ls\" %ls", g_cli, args);
    cmd[4095] = 0;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    SetConsoleCtrlHandler(NULL, FALSE);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, g_work, &si, &pi)) return -1;
    WaitForSingleObject(pi.hProcess, 120000);
    DWORD code = (DWORD)-1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
}

/* What the console shows, as one string (malloc'd), or NULL. */
static wchar_t *screen_text(void)
{
    HANDLE out = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                             OPEN_EXISTING, 0, NULL);
    if (out == INVALID_HANDLE_VALUE) return NULL;
    CONSOLE_SCREEN_BUFFER_INFO info;
    wchar_t *text = NULL;
    if (GetConsoleScreenBufferInfo(out, &info)) {
        DWORD cells = (DWORD)info.dwSize.X * (DWORD)info.dwSize.Y, got = 0;
        text = calloc((size_t)cells + 1, sizeof(wchar_t));
        COORD at = {0, 0};
        if (text && !ReadConsoleOutputCharacterW(out, text, cells, at, &got)) got = 0;
        if (text) text[got] = 0;
    }
    CloseHandle(out);
    return text;
}

static int screen_has(const wchar_t *what)
{
    wchar_t *t = screen_text();
    int has = t && wcsstr(t, what) != NULL;
    free(t);
    return has;
}

/* Ctrl+C as typed: the key, down and up, in the console's input. */
static int type_ctrl_c(void)
{
    HANDLE in = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                            OPEN_EXISTING, 0, NULL);
    if (in == INVALID_HANDLE_VALUE) return 0;
    INPUT_RECORD r[2];
    memset(r, 0, sizeof(r));
    for (int i = 0; i < 2; i++) {
        r[i].EventType = KEY_EVENT;
        r[i].Event.KeyEvent.bKeyDown = i == 0;
        r[i].Event.KeyEvent.wRepeatCount = 1;
        r[i].Event.KeyEvent.wVirtualKeyCode = 'C';
        r[i].Event.KeyEvent.wVirtualScanCode = (WORD)MapVirtualKeyW('C', MAPVK_VK_TO_VSC);
        r[i].Event.KeyEvent.uChar.UnicodeChar = 3;
        r[i].Event.KeyEvent.dwControlKeyState = LEFT_CTRL_PRESSED;
    }
    DWORD n = 0;
    BOOL ok = WriteConsoleInputW(in, r, 2, &n);
    CloseHandle(in);
    return ok && n == 2;
}

/* One prompt: run args in a console of its own, wait for prompt on its
 * screen, press Ctrl+C. The command must end with 130 and say cancelled. */
static void ctrl_c_at(const wchar_t *what, const wchar_t *args, const wchar_t *prompt)
{
    wchar_t cmd[4096];
    _snwprintf(cmd, 4096, L"\"%ls\" %ls", g_cli, args);
    cmd[4095] = 0;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    SetConsoleCtrlHandler(NULL, FALSE); /* inherited: the command must not start ignoring Ctrl+C */
    FreeConsole();
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, g_work, &si, &pi)) {
        FAIL("%ls: could not start the command (error %lu)", what, GetLastError());
        return;
    }
    int attached = 0;
    for (int i = 0; i < 200 && !attached; i++) {
        if (AttachConsole(pi.dwProcessId)) attached = 1;
        else if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0) break;
    }
    if (!attached) {
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        FAIL("%ls: could not attach to the command's console (it exited %lu)", what, code);
        TerminateProcess(pi.hProcess, 1);
        goto done;
    }
    /* This test takes no Ctrl+C itself: only the command is to stop. */
    SetConsoleCtrlHandler(NULL, TRUE);
    int asked = 0;
    for (int i = 0; i < 600 && !asked; i++) {
        if (screen_has(prompt)) asked = 1;
        else if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0) break;
    }
    if (!asked) {
        wchar_t *t = screen_text();
        FAIL("%ls: the question \"%ls\" never showed; the screen:\n%ls", what, prompt, t ? t : L"(unreadable)");
        free(t);
        TerminateProcess(pi.hProcess, 1);
        goto done;
    }
    Sleep(300); /* the read is waiting by now */
    const char *how = "typed at the console";
    if (!type_ctrl_c()) FAIL("%ls: could not write Ctrl+C into the console's input", what);
    if (WaitForSingleObject(pi.hProcess, 5000) != WAIT_OBJECT_0) {
        how = "sent to the console as an event";
        GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0);
        if (WaitForSingleObject(pi.hProcess, 15000) != WAIT_OBJECT_0) {
            wchar_t *t = screen_text();
            FAIL("%ls: Ctrl+C, typed or sent, did not end the command; the screen:\n%ls", what, t ? t : L"(unreadable)");
            free(t);
            TerminateProcess(pi.hProcess, 1);
            goto done;
        }
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    int said = screen_has(L"brodalf: cancelled");
    printf("%ls: Ctrl+C %s ended it with exit %lu%s\n", what, how, code, said ? ", saying it was cancelled" : "");
    fflush(stdout);
    if (code != 130) {
        wchar_t *t = screen_text();
        FAIL("%ls: exit %lu after Ctrl+C, expected 130; the screen:\n%ls", what, code, t ? t : L"(unreadable)");
        free(t);
    } else if (!said) {
        FAIL("%ls: the command ended but did not say it was cancelled", what);
    }
done:
    FreeConsole();
    SetConsoleCtrlHandler(NULL, FALSE);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

static void write_file(const wchar_t *path, const char *text)
{
    FILE *f = _wfopen(path, L"wb");
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

int wmain(int argc, wchar_t **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: test_win_ctrl_c <brodalf-cli.exe> <work folder>\n");
        return 2;
    }
    if (!GetFullPathNameW(argv[1], MAX_PATH * 2, g_cli, NULL) || !GetFullPathNameW(argv[2], MAX_PATH * 2, g_work, NULL))
        return 2;
    wchar_t path[MAX_PATH * 3];
    CreateDirectoryW(g_work, NULL);
    _snwprintf(path, MAX_PATH * 3, L"%ls\\src", g_work);
    CreateDirectoryW(path, NULL);
    _snwprintf(path, MAX_PATH * 3, L"%ls\\src\\a.txt", g_work);
    write_file(path, "a file to back up\r\n");
    _snwprintf(path, MAX_PATH * 3, L"%ls\\drive", g_work);
    CreateDirectoryW(path, NULL);
    _snwprintf(path, MAX_PATH * 3, L"%ls\\c.brodalf", g_work);
    DeleteFileW(path);
    SetEnvironmentVariableW(L"BRODALF_PASSPHRASE", NULL);
    SetEnvironmentVariableW(L"BRODALF_RECOVERY_KEY", NULL);
    SetEnvironmentVariableW(L"BRODALF_NEW_PASSPHRASE", NULL);

    if (run(L"new c.brodalf src") != 0) FAIL("new");
    if (run(L"drive c.brodalf drive Disk") != 0) FAIL("drive");
    SetEnvironmentVariableW(L"BRODALF_NEW_PASSPHRASE", L"a good passphrase");
    if (run(L"passphrase c.brodalf") != 0) FAIL("passphrase");
    SetEnvironmentVariableW(L"BRODALF_NEW_PASSPHRASE", NULL);
    if (failures) {
        printf("%d check(s) failed before Ctrl+C could be tried\n", failures);
        return 1;
    }

    /* The passphrase, read without echo. */
    ctrl_c_at(L"the passphrase prompt", L"recovery-key c.brodalf", L"Passphrase:");
    if (run(L"roots c.brodalf") != 0) FAIL("after Ctrl+C at the passphrase prompt, the next command could not open the catalog");

    /* A question to type a name back, read as a line. */
    ctrl_c_at(L"the question to type a drive's name", L"drive-lost c.brodalf Disk lost", L"to go ahead:");
    if (run(L"roots c.brodalf") != 0) FAIL("after Ctrl+C at the question, the next command could not open the catalog");
    /* Nothing was changed: the drive is not marked lost yet, so marking it
     * lost with --yes still works. */
    if (run(L"drive-lost c.brodalf Disk lost --yes") != 0) FAIL("drive-lost --yes after the cancelled question");

    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("Ctrl+C at a prompt ends the command on Windows\n");
    return 0;
}
