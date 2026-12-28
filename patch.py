import re, sys
def rep(s, a, b, n=1):
    assert s.count(a) >= 1, a
    return s.replace(a, b, n)
def gui(p):
    s = open(p, encoding="utf-8", newline="").read(); crlf = "\r\n" in s; s = s.replace("\r\n", "\n")
    s = rep(s, "#define MessageBoxW(owner, text, caption, flags) msg_box(owner, text, caption, flags)\n", '''#define MessageBoxW(owner, text, caption, flags) msg_box(owner, text, caption, flags)
#include <stdio.h>
#include <stdarg.h>
static void trace_(const char *f, ...)
{
    FILE *t = fopen("C:\\\\trace.txt", "a");
    SYSTEMTIME st; va_list a;
    if (!t) return;
    GetLocalTime(&st);
    fprintf(t, "%02d:%02d:%02d.%03d [%lu] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, GetCurrentThreadId());
    va_start(a, f); vfprintf(t, f, a); va_end(a);
    fputc('\\n', t); fclose(t);
}
''')
    m = re.search(r"static int msg_box\([^;{]*\)\n\{\n", s); s = s[:m.end()] + '    trace_("msg_box: %ls", text);\n' + s[m.end():]
    s = rep(s, '''    case WM_DEVICECHANGE:
''', '''    case WM_DEVICECHANGE:
        trace_("devicechange %lx type %d mask %lx busy %d kind %d", (unsigned long)wp, lp ? (int)((DEV_BROADCAST_HDR *)lp)->dbch_devicetype : -1,
               lp && ((DEV_BROADCAST_HDR *)lp)->dbch_devicetype == DBT_DEVTYP_VOLUME ? ((DEV_BROADCAST_VOLUME *)lp)->dbcv_unitmask : 0ul, g_busy, g_busy ? (int)g_running_kind : -1);
''')
    s = rep(s, "        int gone = bd_media_look_all(g_cat); /* unplugged, formatted or emptied since */\n", '''        trace_("drives job: arrived %lx plugged_in %d changed_only %d mask %lx", (unsigned long)j->arrived, j->plugged_in, j->changed_only, GetLogicalDrives());
        int gone = bd_media_look_all(g_cat); /* unplugged, formatted or emptied since */
        trace_("  look_all: gone %d, T there %d", gone, is_brodalf_drive("T:\\\\"));
''')
    s = rep(s, "        j->unchanged = j->changed_only && !gone", '''        trace_("  end: new %d other %d unchanged %d; T there %d; %ls", j->n_new, j->n_other, bd_catalog_changes(g_cat) == changes, is_brodalf_drive("T:\\\\"), j->summary);
        j->unchanged = j->changed_only && !gone''')
    s = rep(s, "    return bd_media_connect(g_cat, root, media_id, job_log, j) == BD_OK;\n", '''    bd_status cs_ = bd_media_connect(g_cat, root, media_id, job_log, j);
    trace_("  connect %s: %d id %lld %s", root, (int)cs_, (long long)*media_id, cs_ == BD_OK ? "" : bd_catalog_error(g_cat));
    return cs_ == BD_OK;
''')
    s = rep(s, "static void cmd_backup_all(void)\n{\n", '''static void cmd_backup_all(void)
{
    trace_("cmd_backup_all: busy %d kind %d", g_busy, g_busy ? (int)g_running_kind : -1);
''')
    m = re.search(r"static int is_brodalf_drive\(const char \*root\)\n\{", s)
    i = s.index("static DWORD WINAPI worker(LPVOID arg)"); assert m.start() < i
    if crlf: s = s.replace("\n", "\r\n")
    open(p, "w", encoding="utf-8", newline="").write(s)
def shots(p, turns):
    s = open(p, encoding="utf-8", newline="").read(); crlf = "\r\n" in s; s = s.replace("\r\n", "\n")
    s = rep(s, "            Run();\n", "            RunWaiting();\n")
    s = rep(s, "    static void WaitingQuestions() {\n", '''    static void RunWaiting() {
        string here = Path.GetDirectoryName(db);
        string f = Path.Combine(here, "Waiting questions.brodalf"), v = Path.Combine(vhdDir, "tiny.vhdx");
        File.Copy(f, f + ".p", true); File.Copy(v, v + ".p", true);
        Diskpart("detach-red.txt"); Diskpart("detach-new.txt");
        for (int i = 0; i < TURNS; i++) {
            File.AppendAllText("C:\\\\trace.txt", "######## turn " + i + "\\n");
            File.Copy(f + ".p", f, true); File.Copy(v + ".p", v, true);
            int was = failures.Count;
            if (i % 2 == 1) { Diskpart("attach-red.txt"); Thread.Sleep(1500); Diskpart("detach-red.txt"); }
            WaitingQuestions();
            File.AppendAllText("C:\\\\trace.txt", (failures.Count > was ? "######## FAILED" : "######## fine") + " turn " + i + "\\n");
        }
    }

    static void WaitingQuestions() {
'''.replace("TURNS", str(turns)))
    if crlf: s = s.replace("\n", "\r\n")
    open(p, "w", encoding="utf-8", newline="").write(s)
