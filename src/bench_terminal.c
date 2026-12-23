/* Whole terminals, from the inside. +terminal works as kitten __benchmark__
   does: it writes to the terminal it runs in, then asks it a question. The
   answer comes once everything before it was read. +versus launches terminals
   in turns with +terminal in each, and puts them side by side.

   render does not trust answers, as a terminal may give them before it draws:
   it waits for a pixel of the window to change on the screen. */

#if defined(_WIN32)
#include <psapi.h>
#endif

#define BENCH_TTY_SAMPLES   10  /* Of each quick case, in every run. */
#define BENCH_TTY_MAX_RUNS  (BENCH_MAX_RUNS / BENCH_TTY_SAMPLES)
#define BENCH_TTY_MARGIN    0.05 /* Smaller differences between terminals are not told apart. */
#define BENCH_TTY_REPLY_MS  60000
#define BENCH_TTY_SEEN_MS   3000
#define BENCH_TTY_SETTLE_MS 100
#define BENCH_VERSUS_MAX    6
#define BENCH_VERSUS_MIN    3
#define BENCH_VERSUS_ROWS   32
#define BENCH_VERSUS_NS     300000000000u /* For all that one launch does. */
#define BENCH_VERSUS_BARE   "pty-only"
#define BENCH_CLOCK_DRIFT   1.3 /* The most that the clock speed may differ between launches. */
#define BENCH_BLOCK_ROWS    5
#define BENCH_BLOCK_COLS    20

#define BENCH_ASK_STATUS "\x1b[5n"
#define BENCH_STATUS     "\x1b[0n"
#define BENCH_ASK_DA1    "\x1b[c"
#define BENCH_ASK_KITTY  "\x1b_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\"
#define BENCH_KITTY      "\x1b_Gi=31;OK"
#define BENCH_ASK_CURSOR "\x1b[6n"
#define BENCH_TTY_RESET  "\x1b[?2026l\x1b[?1049l\x1b[!p\x1b[?25h\x1b[0m\x1b[2J\x1b[H"

typedef struct {
#if defined(_WIN32)
    HANDLE in;
    HANDLE out;
    DWORD  in_mode;
    DWORD  out_mode;
    UINT   cp;
    HWND   window; /* The one this terminal is in, once it was found. */
    POINT  probe;
#else
    int            fd;
    struct termios mode;
#endif
    char   text[4096]; /* What it answered. */
    size_t len;
    bool   kitty;
    bool   sixel;
} bench_tty;

typedef enum {
    BENCH_SEE_BLOCK,
    BENCH_SEE_FULL,
    BENCH_SEE_SCROLL,
    BENCH_SEE_FLOOD,
    BENCH_SEE_CASES,
} bench_see;

/* Without a function, +versus is what measures it. */
typedef struct {
    const char *name;
    void (*run)(bench_tty *t);
} bench_tty_section;

/* One of the terminals in +versus. */
typedef struct {
    char        name[16];
    const char *command; /* NULL for the one that draws nothing. */
    char        size[64];
    bench_row   rows[BENCH_VERSUS_ROWS];
    int         len;
} bench_rival;

typedef struct {
#if defined(_WIN32)
    HANDLE process;
    HANDLE job;
#else
    pid_t process;
#endif
} bench_launch;

static bool BenchTtyOpen(bench_tty *t);
static void BenchTtyClose(bench_tty *t);
static void BenchTtyWrite(bench_tty *t, str s);
static void BenchTtyRead(bench_tty *t, int timeout_ms);
static void BenchTtySize(bench_tty *t);
static bool BenchTtyFind(bench_tty *t);
static void BenchTtyFit(bench_tty *t);
static int BenchTtySeen(bench_tty *t);
static const char *BenchTtyUnseen(bench_tty *t);
static uint64_t BenchTtyMemory(bench_launch *l);
static bool BenchLaunchTerminal(bench_launch *l, const char *command);
static void BenchLaunchEnd(bench_launch *l);

static void
BenchSleep(int ms)
{
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    usleep((useconds_t)ms * 1000);
#endif
}

/* Windows slows down programs without a window in front, such as this one. */
static void
BenchFullSpeed(void)
{
#if defined(_WIN32)
    PROCESS_POWER_THROTTLING_STATE s = {
        .Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION,
        .ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED,
    };

    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &s, sizeof s);
#endif
}

#if defined(_WIN32)
static bool
BenchTtyOpen(bench_tty *t)
{
    t->in = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    t->out = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (!GetConsoleMode(t->in, &t->in_mode) || !GetConsoleMode(t->out, &t->out_mode)) {
        return false;
    }
    t->cp = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    return SetConsoleMode(t->in, ENABLE_VIRTUAL_TERMINAL_INPUT) &&
           SetConsoleMode(t->out, ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING |
                                      DISABLE_NEWLINE_AUTO_RETURN);
}

static void
BenchTtyClose(bench_tty *t)
{
    FlushConsoleInputBuffer(t->in);
    SetConsoleMode(t->in, t->in_mode);
    SetConsoleMode(t->out, t->out_mode);
    SetConsoleOutputCP(t->cp);
}

static void
BenchTtyWrite(bench_tty *t, str s)
{
    while (s.len) {
        DWORD n;

        if (!WriteFile(t->out, s.ptr, (DWORD)MIN(s.len, BENCH_PIECE), &n, NULL)) {
            BenchDie("cannot write to the terminal");
        }
        s = StrDrop(s, n);
    }
}

/* Key releases and focus changes come here too, so not with ReadFile. */
static void
BenchTtyRead(bench_tty *t, int timeout_ms)
{
    INPUT_RECORD in[128];
    DWORD n;

    if (WaitForSingleObject(t->in, (DWORD)timeout_ms) != WAIT_OBJECT_0 || !ReadConsoleInputW(t->in, in, 128, &n)) {
        return;
    }
    for (DWORD i = 0; i < n; i++) {
        WCHAR c = in[i].Event.KeyEvent.uChar.UnicodeChar;

        if (in[i].EventType == KEY_EVENT && in[i].Event.KeyEvent.bKeyDown && c && c < 128 && t->len < sizeof t->text - 1) {
            t->text[t->len++] = (char)c;
        }
    }
}

static void
BenchTtySize(bench_tty *t)
{
    CONSOLE_SCREEN_BUFFER_INFO b;

    if (!GetConsoleScreenBufferInfo(t->out, &b)) {
        BenchDie("cannot get the size of the terminal");
    }
    bench_opt.cols = (uint16_t)(b.srWindow.Right - b.srWindow.Left + 1);
    bench_opt.rows = (uint16_t)(b.srWindow.Bottom - b.srWindow.Top + 1);
}

static BOOL CALLBACK
BenchTtyFindWindow(HWND window, LPARAM arg)
{
    bench_tty *t = (bench_tty *)arg;
    char title[256], want[48];

    stbsp_snprintf(want, sizeof want, "velocitty-bench-%d", PlatformPid());
    if (IsWindowVisible(window) && GetWindowTextA(window, title, sizeof title) && strstr(title, want)) {
        t->window = window;
    }
    return !t->window;
}

/* By its title, which the terminal takes from here. */
static bool
BenchTtyFind(bench_tty *t)
{
    char title[64];
    uint64_t start = PlatformTime();
    RECT client;

    if (t->window) {
        return true;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    stbsp_snprintf(title, sizeof title, "\x1b]0;velocitty-bench-%d\x07", PlatformPid());
    BenchTtyWrite(t, StrCstr(title));
    while (!t->window && PlatformTime() - start < BENCH_TTY_SEEN_MS * 1000000ull) {
        EnumWindows(BenchTtyFindWindow, (LPARAM)t);
        Sleep(1);
    }
    if (!t->window) {
        return false;
    }
    if (bench_opt.report) {
        SetWindowPos(t->window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    }
    GetClientRect(t->window, &client);
    t->probe = (POINT){ client.right / 2, client.bottom / 2 };
    ClientToScreen(t->window, &t->probe);
    return true;
}

/* Few terminals have an option for their size, so the window is resized. */
static void
BenchTtyFit(bench_tty *t)
{
    int cols = bench_opt.cols, rows = bench_opt.rows;

    for (int i = 0; i < 12; i++) {
        RECT w, c;

        BenchTtySize(t);
        if (!t->window || (bench_opt.cols == cols && bench_opt.rows == rows)) {
            break;
        }
        GetWindowRect(t->window, &w);
        GetClientRect(t->window, &c);
        SetWindowPos(t->window, NULL, 0, 0, w.right - w.left + (cols - bench_opt.cols) * c.right / bench_opt.cols,
                     w.bottom - w.top + (rows - bench_opt.rows) * c.bottom / bench_opt.rows, SWP_NOZORDER | SWP_NOACTIVATE);
        Sleep(300);
    }
    if (t->window) {
        RECT c;

        GetClientRect(t->window, &c);
        t->probe = (POINT){ c.right / 2, c.bottom / 2 };
        ClientToScreen(t->window, &t->probe);
    }
}

/* What is on the screen: 1 for red, 0 for blue, -1 for anything else. */
static int
BenchTtySeen(bench_tty *t)
{
    HDC screen;
    COLORREF c;

    if (GetAncestor(WindowFromPoint(t->probe), GA_ROOT) != t->window) {
        return -1;
    }
    screen = GetDC(NULL);
    c = GetPixel(screen, t->probe.x, t->probe.y);
    ReleaseDC(NULL, screen);
    if (c == CLR_INVALID || abs(GetRValue(c) - GetBValue(c)) < 100) {
        return -1;
    }
    return GetRValue(c) > GetBValue(c);
}

/* Why a change was not seen. */
static const char *
BenchTtyUnseen(bench_tty *t)
{
    if (IsIconic(t->window)) {
        return "the window is minimized";
    }
    if (GetAncestor(WindowFromPoint(t->probe), GA_ROOT) != t->window) {
        return "another window covers the middle of this one";
    }
    return BenchTtySeen(t) < 0 ? "the middle of the window shows something else" : "the window still shows what was there before";
}

/* In a job, so that all it starts ends with it. */
static bool
BenchLaunchTerminal(bench_launch *l, const char *command)
{
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = { .BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE };
    STARTUPINFOW si = { .cb = sizeof si };
    PROCESS_INFORMATION pi;
    WCHAR wide[SPAWN_PATH_MAX];

    if (!MultiByteToWideChar(CP_UTF8, 0, command, -1, wide, SPAWN_PATH_MAX)) {
        return false;
    }
    l->job = CreateJobObjectW(NULL, NULL);
    SetInformationJobObject(l->job, JobObjectExtendedLimitInformation, &limit, sizeof limit);
    if (!CreateProcessW(NULL, wide, NULL, NULL, FALSE, DETACHED_PROCESS | CREATE_SUSPENDED, NULL, NULL, &si, &pi)) {
        CloseHandle(l->job);
        return false;
    }
    AssignProcessToJobObject(l->job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    l->process = pi.hProcess;
    return true;
}

static void
BenchLaunchEnd(bench_launch *l)
{
    WaitForSingleObject(l->process, 2000);
    CloseHandle(l->job);
    WaitForSingleObject(l->process, 2000);
    CloseHandle(l->process);
}

/* 0 if it only passed the command on to another process. */
static uint64_t
BenchTtyMemory(bench_launch *l)
{
    PROCESS_MEMORY_COUNTERS_EX m = { .cb = sizeof m };

    if (WaitForSingleObject(l->process, 0) == WAIT_OBJECT_0 ||
        !GetProcessMemoryInfo(l->process, (PROCESS_MEMORY_COUNTERS *)&m, sizeof m)) {
        return 0;
    }
    return m.PrivateUsage;
}
#else
static bool
BenchTtyOpen(bench_tty *t)
{
    struct termios raw;

    t->fd = open("/dev/tty", O_RDWR);
    if (t->fd < 0 || tcgetattr(t->fd, &t->mode)) {
        return false;
    }
    raw = t->mode;
    cfmakeraw(&raw);
    return !tcsetattr(t->fd, TCSANOW, &raw);
}

static void
BenchTtyClose(bench_tty *t)
{
    tcsetattr(t->fd, TCSAFLUSH, &t->mode);
    close(t->fd);
}

static void
BenchTtyWrite(bench_tty *t, str s)
{
    while (s.len) {
        ssize_t n = write(t->fd, s.ptr, MIN(s.len, BENCH_PIECE));

        if (n < 0 && errno != EINTR) {
            BenchDie("cannot write to the terminal");
        }
        s = StrDrop(s, (size_t)MAX(n, 0));
    }
}

static void
BenchTtyRead(bench_tty *t, int timeout_ms)
{
    struct pollfd p = { t->fd, POLLIN, 0 };
    ssize_t n;

    if (poll(&p, 1, timeout_ms) > 0 && t->len < sizeof t->text - 1) {
        n = read(t->fd, t->text + t->len, sizeof t->text - 1 - t->len);
        t->len += (size_t)MAX(n, 0);
    }
}

static void
BenchTtySize(bench_tty *t)
{
    struct winsize w;

    if (ioctl(t->fd, TIOCGWINSZ, &w) || !w.ws_col || !w.ws_row) {
        BenchDie("cannot get the size of the terminal");
    }
    bench_opt.cols = w.ws_col;
    bench_opt.rows = w.ws_row;
}

/* Wayland lets no program see the screen or another's window. */
static bool
BenchTtyFind(bench_tty *t)
{
    (void)t;
    return false;
}

static void
BenchTtyFit(bench_tty *t)
{
    BenchTtySize(t);
}

static int
BenchTtySeen(bench_tty *t)
{
    (void)t;
    return -1;
}

static const char *
BenchTtyUnseen(bench_tty *t)
{
    (void)t;
    return "";
}

static bool
BenchLaunchTerminal(bench_launch *l, const char *command)
{
    char line[SPAWN_PATH_MAX + 8];

    stbsp_snprintf(line, sizeof line, "exec %s", command);
    l->process = fork();
    if (!l->process) {
        setsid();
        execl("/bin/sh", "sh", "-c", line, (char *)NULL);
        _exit(127);
    }
    return l->process > 0;
}

static void
BenchLaunchEnd(bench_launch *l)
{
    for (int i = 0; i < 200; i++) {
        if (waitpid(l->process, NULL, WNOHANG)) {
            return;
        }
        usleep(10000);
    }
    kill(-l->process, SIGKILL);
    waitpid(l->process, NULL, 0);
}

static uint64_t
BenchTtyMemory(bench_launch *l)
{
    char path[64], line[128];
    unsigned long long kib = 0;
    FILE *f;

    stbsp_snprintf(path, sizeof path, "/proc/%d/status", (int)l->process);
    f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        if (sscanf(line, "RssAnon: %llu", &kib) == 1) {
            break;
        }
    }
    if (f) {
        fclose(f);
    }
    return kib << 10;
}
#endif

/* Send s, then wait until the answer has `until` in it. */
static bool
BenchTtyAsk(bench_tty *t, str s, const char *until, int timeout_ms)
{
    uint64_t start = PlatformTime();

    t->len = 0;
    BenchTtyWrite(t, s);
    while (PlatformTime() - start < (uint64_t)timeout_ms * 1000000u) {
        BenchTtyRead(t, 10);
        t->text[t->len] = '\0';
        if (strstr(t->text, until)) {
            return true;
        }
        if (t->len == sizeof t->text - 1) {
            t->len = 0;
        }
    }
    return false;
}

static void
BenchTtySync(bench_tty *t)
{
    if (!BenchTtyAsk(t, STR(BENCH_ASK_STATUS), BENCH_STATUS, BENCH_TTY_REPLY_MS)) {
        BenchDie("the terminal stopped answering");
    }
}

/* Not all that draw sixels say so, but with one the cursor moves down. */
static bool
BenchTtyHasSixel(bench_tty *t)
{
    bench_gen g = { 0 };
    const char *at;
    unsigned row = 0;

    BenchPut(&g, STR(BENCH_TTY_RESET));
    BenchGenSixel(&g);
    g.out.len = StrFindStr(StrBufView(&g.out), STR("\x1b\\")) + 2;
    BenchPut(&g, STR(BENCH_ASK_CURSOR BENCH_ASK_STATUS));
    BenchTtyAsk(t, StrBufView(&g.out), BENCH_STATUS, BENCH_TTY_REPLY_MS);
    ArenaRelease(&g.out.memory);
    at = strstr(t->text, "\x1b[");
    return at && sscanf(at, "\x1b[%u;", &row) == 1 && row > 1;
}

/* An empty screen, and nothing left to do or draw. */
static void
BenchTtyReset(bench_tty *t)
{
    if (t->kitty) {
        BenchTtyWrite(t, STR("\x1b_Ga=d,d=A,q=2\x1b\\"));
    }
    BenchTtyWrite(t, STR(BENCH_TTY_RESET));
    BenchTtySync(t);
    BenchSleep(BENCH_TTY_SETTLE_MS);
}

static void
BenchTtyAdd(bench_row *r, uint64_t ns)
{
    BenchAdd(r, (double)ns, 0);
    if (bench_report) {
        fprintf(bench_report, "sample %s %.0f %llu\n", r->name, r->bytes, (unsigned long long)ns);
        fflush(bench_report);
    }
}

/* Tell +versus, and give it time to look at the terminal. */
static void
BenchTtyMark(const char *what)
{
    if (bench_report) {
        fprintf(bench_report, "%s\n", what);
        fflush(bench_report);
        BenchSleep(300);
    }
}

static void
BenchTtyParse(bench_tty *t)
{
    enum { N = sizeof bench_workloads / sizeof *bench_workloads };
    bench_row *rows[N] = { 0 };
    str_buf data[N];

    for (int i = 0; i < N; i++) {
        const char *name = bench_workloads[i].name;
        bool images = !strcmp(name, "kitty") || !strcmp(name, "tui");

        /* A terminal without images would skip them, which is no work. */
        if ((images && !t->kitty) || (!strcmp(name, "sixel") && !t->sixel)) {
            continue;
        }
        rows[i] = BenchRow("parse", name, 0);
        if (rows[i]) {
            data[i] = BenchGenerate(&bench_workloads[i], bench_opt.bytes);
            rows[i]->bytes = (double)data[i].len;
            if (!StrBufAppend(&data[i], STR(BENCH_ASK_STATUS))) {
                BenchDie("out of memory");
            }
        }
    }
    for (int run = 0; run < bench_opt.runs; run++) {
        for (int i = 0; i < N; i++) {
            uint64_t start;

            if (!rows[i]) {
                continue;
            }
            BenchTtyReset(t);
            start = PlatformTime();
            if (!BenchTtyAsk(t, StrBufView(&data[i]), BENCH_STATUS, BENCH_TTY_REPLY_MS)) {
                BenchDie("no answer after %s", rows[i]->name);
            }
            BenchTtyAdd(rows[i], PlatformTime() - start);
        }
    }
    for (int i = 0; i < N; i++) {
        if (rows[i]) {
            ArenaRelease(&data[i].memory);
        }
    }
    BenchTtyReset(t);
}

/* In the middle of the window, where the pixel is that BenchTtySeen looks at. */
static void
BenchPutBlock(bench_gen *g, bool red)
{
    uint32_t row = (bench_opt.rows - BENCH_BLOCK_ROWS) / 2u + 1, col = (bench_opt.cols - BENCH_BLOCK_COLS) / 2u + 1;

    BenchPut(g, red ? STR("\x1b[48;2;255;0;0m") : STR("\x1b[48;2;0;0;255m"));
    for (uint32_t i = 0; i < BENCH_BLOCK_ROWS; i++) {
        BENCH_PUTF(g, "\x1b[%u;%uH%*s", row + i, col, BENCH_BLOCK_COLS, "");
    }
    BenchPut(g, STR("\x1b[0m"));
}

static void
BenchPutScreen(bench_gen *g, const char *style)
{
    for (uint32_t row = 1; row <= bench_opt.rows; row++) {
        BENCH_PUTF(g, "\x1b[%u;1H%s\x1b[2K", row, style);
        BenchPutWord(g, bench_opt.cols - 1u);
    }
    BenchPut(g, STR("\x1b[0m"));
}

static bool
BenchTtyAwait(bench_tty *t, bool red)
{
    uint64_t start = PlatformTime();

    while (PlatformTime() - start < BENCH_TTY_SEEN_MS * 1000000ull) {
        if (BenchTtySeen(t) == red) {
            return true;
        }
    }
    return false;
}

static void
BenchTtyRender(bench_tty *t)
{
    static const char *const names[BENCH_SEE_CASES] = {
        [BENCH_SEE_BLOCK] = "block",
        [BENCH_SEE_FULL] = "full",
        [BENCH_SEE_SCROLL] = "scroll",
        [BENCH_SEE_FLOOD] = "flood",
    };
    bench_gen g = { .rng = 1 };

    if (!BenchTtyFind(t)) {
        fprintf(stderr, "render: skipped, as the window cannot be seen from here\n");
        return;
    }
    for (int i = 0; i < BENCH_SEE_CASES; i++) {
        bench_row *row = BenchRow("render", names[i], 0);
        bool red = false;

        if (!row) {
            continue;
        }
        BenchTtyReset(t);
        g.out.len = 0;
        BenchPut(&g, STR("\x1b[?25l"));
        BenchPutScreen(&g, "");
        BenchPutBlock(&g, red);
        BenchTtyWrite(t, StrBufView(&g.out));
        if (!BenchTtyAwait(t, red)) {
            BenchDie("%s: %s", row->name, BenchTtyUnseen(t));
        }
        for (int n = 0; n < bench_opt.runs * BENCH_TTY_SAMPLES; n++) {
            uint64_t start;

            red = !red;
            g.out.len = 0;
            if (i == BENCH_SEE_FULL) {
                BenchPutScreen(&g, red ? "\x1b[30;42m" : "\x1b[30;43m");
            } else if (i == BENCH_SEE_SCROLL) {
                BENCH_PUTF(&g, "\x1b[%u;1H\r\n", bench_opt.rows);
                BenchPutWord(&g, bench_opt.cols - 1u);
            } else if (i == BENCH_SEE_FLOOD) {
                BENCH_PUTF(&g, "\x1b[%u;1H\r\n", bench_opt.rows);
                while (g.out.len < 1u << 20) {
                    BenchGenAscii(&g);
                }
            }
            BenchPutBlock(&g, red);
            /* At any point between two refreshes of the screen. */
            BenchSleep(50);
            start = PlatformTime() + BenchBelow(&g, 33000000);
            while (PlatformTime() < start) {
            }
            start = PlatformTime();
            BenchTtyWrite(t, StrBufView(&g.out));
            if (!BenchTtyAwait(t, red)) {
                BenchDie("%s: no change in %d ms: %s", row->name, BENCH_TTY_SEEN_MS, BenchTtyUnseen(t));
            }
            BenchTtyAdd(row, PlatformTime() - start);
        }
    }
    ArenaRelease(&g.out.memory);
    BenchTtyReset(t);
}

static void
BenchTtyLatency(bench_tty *t)
{
    bench_row *idle = BenchRow("latency", "idle", 0), *serial = BenchRow("latency", "serial", 0), *busy = BenchRow("latency", "busy", 0);
    bench_gen g = { .rng = 1 };

    while (g.out.len < BENCH_PIECE) {
        BenchGenAscii(&g);
    }
    BenchPut(&g, STR(BENCH_ASK_STATUS));
    BenchTtyReset(t);
    for (int n = 0; n < bench_opt.runs * BENCH_TTY_SAMPLES; n++) {
        uint64_t start;

        BenchSleep(50 + (int)BenchBelow(&g, 33));
        start = PlatformTime();
        BenchTtySync(t);
        if (idle) {
            BenchTtyAdd(idle, PlatformTime() - start);
        }
        start = PlatformTime();
        BenchTtySync(t);
        if (serial) {
            BenchTtyAdd(serial, PlatformTime() - start);
        }
        if (busy) {
            BenchSleep(50);
            start = PlatformTime();
            if (!BenchTtyAsk(t, StrBufView(&g.out), BENCH_STATUS, BENCH_TTY_REPLY_MS)) {
                BenchDie("the terminal stopped answering");
            }
            BenchTtyAdd(busy, PlatformTime() - start);
        }
    }
    ArenaRelease(&g.out.memory);
    BenchTtyReset(t);
}

/* From the launch, which only +versus knows. */
static void
BenchTtyStartup(bench_tty *t, uint64_t began)
{
    bench_row *client = BenchRow("startup", "client", 0), *answer = BenchRow("startup", "answer", 0), *seen;
    bench_gen g = { 0 };
    uint16_t cols = bench_opt.cols, rows = bench_opt.rows;

    if (client) {
        BenchTtyAdd(client, began - bench_opt.launched);
    }
    BenchTtySync(t);
    if (answer) {
        BenchTtyAdd(answer, PlatformTime() - bench_opt.launched);
    }
    BenchTtySize(t); /* It gets the size that was asked for later. */
    BenchPutBlock(&g, true);
    BenchTtyWrite(t, StrBufView(&g.out));
    ArenaRelease(&g.out.memory);
    bench_opt.cols = cols;
    bench_opt.rows = rows;
    if (BenchTtyFind(t) && BenchTtyAwait(t, true)) {
        seen = BenchRow("startup", "seen", 0);
        if (seen) {
            BenchTtyAdd(seen, PlatformTime() - bench_opt.launched);
        }
    }
}

static const bench_tty_section bench_tty_sections[] = {
    { "startup", NULL },
    { "parse", BenchTtyParse },
    { "render", BenchTtyRender },
    { "latency", BenchTtyLatency },
    { "memory", NULL },
};

/* Whether a list of names, or no list, has this one. */
static bool
BenchTtyWants(int argc, char **argv, const char *name)
{
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], name)) {
            return true;
        }
    }
    return !argc;
}

static void
BenchTtyCheckSections(int argc, char **argv)
{
    enum { N = sizeof bench_tty_sections / sizeof *bench_tty_sections };

    for (int i = 0; i < argc; i++) {
        int k = 0;

        while (k < N && strcmp(argv[i], bench_tty_sections[k].name)) {
            k++;
        }
        if (k == N) {
            BenchDie("no section '%s'; see --help", argv[i]);
        }
        if (!bench_opt.report && !bench_tty_sections[k].run) {
            BenchDie("%s needs +versus, which launches the terminal", argv[i]);
        }
    }
}

static int
BenchTerminal(int argc, char **argv)
{
    enum { N = sizeof bench_tty_sections / sizeof *bench_tty_sections };
    uint64_t began = PlatformTime();
    static bench_tty t;

    BenchTtyCheckSections(argc, argv);
    if (bench_opt.runs > BENCH_TTY_MAX_RUNS) {
        BenchDie("at most --runs=%d here", BENCH_TTY_MAX_RUNS);
    }
    if (!BenchTtyOpen(&t)) {
        BenchDie("+terminal must run in a terminal");
    }
    BenchFullSpeed();
    bench_opt.tty = true;
    if (bench_opt.report) {
        bench_report = fopen(bench_opt.report, "a");
        if (!bench_report) {
            BenchDie("cannot write %s", bench_opt.report);
        }
        if (BenchTtyWants(argc, argv, "startup")) {
            BenchTtyStartup(&t, began);
        } else {
            BenchTtyFind(&t);
        }
        BenchTtyFit(&t);
    } else {
        BenchTtySize(&t);
    }
    /* What it knows of images. All have answered once the last did. */
    if (!BenchTtyAsk(&t, STR(BENCH_ASK_KITTY BENCH_ASK_DA1 BENCH_ASK_STATUS), BENCH_STATUS, BENCH_TTY_SEEN_MS)) {
        BenchTtyClose(&t);
        BenchDie("this terminal does not answer, so nothing can be timed");
    }
    t.kitty = strstr(t.text, BENCH_KITTY) != NULL;
    t.sixel = BenchTtyHasSixel(&t);
    if (bench_report) {
#if defined(_WIN32)
        RECT c;

        if (t.window && GetClientRect(t.window, &c)) {
            fprintf(bench_report, "size %ux%u, %ldx%ld px\n", bench_opt.cols, bench_opt.rows, c.right, c.bottom);
        } else
#endif
        fprintf(bench_report, "size %ux%u\n", bench_opt.cols, bench_opt.rows);
    }
    if (bench_opt.rows < BENCH_BLOCK_ROWS + 2 || bench_opt.cols < BENCH_BLOCK_COLS + 2) {
        BenchTtyClose(&t);
        BenchDie("the terminal is too small");
    }
    BenchTtyMark("start");
    for (int k = 0; k < N; k++) {
        if (bench_tty_sections[k].run && BenchTtyWants(argc, argv, bench_tty_sections[k].name)) {
            bench_tty_sections[k].run(&t);
        }
    }
    BenchTtyMark("end");
    BenchTtyClose(&t);
    if (bench_report) {
        fclose(bench_report);
        return 0;
    }
    printf("velocitty-bench +terminal runs=%d mib=%u grid=%ux%u\n", bench_opt.runs, (unsigned)(bench_opt.bytes >> 20), bench_opt.cols,
           bench_opt.rows);
    if (bench_opt.compare) {
        BenchLoad(bench_opt.compare);
    }
    for (int k = 0; k < N; k++) {
        size_t len = strlen(bench_tty_sections[k].name);

        bench_head = bench_tty_sections[k].name;
        for (int i = 0; i < bench_rows_len; i++) {
            if (!strncmp(bench_rows[i].name, bench_tty_sections[k].name, len) && bench_rows[i].name[len] == '/') {
                BenchPrint(&bench_rows[i], "", "");
            }
        }
    }
    if (bench_opt.save) {
        BenchSave(bench_opt.save);
    }
    return 0;
}

/* In GHz, once the processor is awake. */
static double
BenchClock(void)
{
    double best = 0;

    for (uint64_t start = PlatformTime(); PlatformTime() - start < 30000000u;) {
        uint64_t t = PlatformTime();

        BenchSpeed();
        best = MAX(best, BENCH_CHAIN / (double)(PlatformTime() - t));
    }
    return best;
}

static bench_row *
BenchRivalRow(bench_rival *v, const char *name)
{
    for (int i = 0; i < v->len; i++) {
        if (!strcmp(v->rows[i].name, name)) {
            return &v->rows[i];
        }
    }
    if (v->len == BENCH_VERSUS_ROWS) {
        BenchDie("too many cases");
    }
    stbsp_snprintf(v->rows[v->len].name, BENCH_NAME, "%s", name);
    return &v->rows[v->len++];
}

/* Nothing that was started may stay. */
static void
BenchLaunchFail(bench_rival *v, bench_launch *l, FILE *f, const char *why)
{
    fclose(f);
    if (v->command) {
        BenchLaunchEnd(l);
    }
    BenchDie("%s: %.*s", v->name, (int)strcspn(why, "\r\n"), why);
}

/* Take the lines that are whole. True after the last. */
static bool
BenchRivalRead(bench_rival *v, bench_launch *l, FILE *f, long *at)
{
    char line[256];

    fseek(f, *at, SEEK_SET);
    while (fgets(line, sizeof line, f) && strchr(line, '\n')) {
        char name[BENCH_NAME];
        double bytes, ns;
        bool start = !strncmp(line, "start", 5), end = !strncmp(line, "end", 3);

        *at = ftell(f);
        if (!strncmp(line, "error ", 6)) {
            BenchLaunchFail(v, l, f, line + 6);
        }
        line[strcspn(line, "\r\n")] = '\0';
        if (sscanf(line, "sample %39s %lf %lf", name, &bytes, &ns) == 3) {
            bench_row *r = BenchRivalRow(v, name);

            r->bytes = bytes;
            if (r->n < BENCH_MAX_RUNS) {
                BenchAdd(r, ns, 0);
            }
        } else if (!strncmp(line, "size ", 5)) {
            stbsp_snprintf(v->size, sizeof v->size, "%s", line + 5);
        } else if ((start || end) && v->command && bench_opt.memory) {
            uint64_t bytes_now = BenchTtyMemory(l);

            if (bytes_now) {
                BenchAdd(BenchRivalRow(v, start ? "memory/before" : "memory/after"), (double)bytes_now, 0);
            }
        }
        if (end) {
            return true;
        }
    }
    clearerr(f);
    return false;
}

/* What a pty costs by itself: this reads all, and answers. */
static void
BenchRivalBare(pty *p, char tail[16], char *buf, size_t cap)
{
    int n = PlatformPtyRead(p, buf, cap);
    size_t keep;

    if (n <= 0) {
        PlatformPtyWait(p, NULL, 10);
        return;
    }
    /* Whoever asks then waits, so a question is always last. */
    keep = MIN((size_t)n, 15);
    memmove(tail, tail + keep, 15 - keep);
    memcpy(tail + 15 - keep, buf + (size_t)n - keep, keep);
    if (StrEndsWith((str){ tail, 15 }, STR(BENCH_ASK_DA1 BENCH_ASK_STATUS))) {
        PlatformPtyWrite(p, STR(BENCH_KITTY "\x1b\\\x1b[?62;4;22c"));
    } else if (StrEndsWith((str){ tail, 15 }, STR(BENCH_ASK_CURSOR BENCH_ASK_STATUS))) {
        PlatformPtyWrite(p, STR("\x1b[4;1R"));
    }
    if (StrEndsWith((str){ tail, 15 }, STR(BENCH_ASK_STATUS))) {
        PlatformPtyWrite(p, STR(BENCH_STATUS));
    }
    PlatformPtyFlush(p);
}

static void
BenchRivalRun(bench_rival *v, int argc, char **argv, const char *report)
{
    static char buf[BENCH_PIECE];
    static pty bare = { .memory = { .size = TAB_PTY_RESERVE } };
    char launched[48], file[SPAWN_PATH_MAX], mib[24], grid[24], only[256], command[SPAWN_PATH_MAX], tail[16] = "";
    const char *args[20];
    int n = 0;
    size_t len = 0;
    bench_launch l = { 0 };
    FILE *f = fopen(report, "w");
    uint64_t start;
    long at = 0;
    bool done = false;

    if (!f || fclose(f) || !(f = fopen(report, "r"))) {
        BenchDie("cannot write %s", report);
    }
    stbsp_snprintf(file, sizeof file, "--report=%s", report);
    stbsp_snprintf(mib, sizeof mib, "--mib=%u", (unsigned)(bench_opt.bytes >> 20));
    stbsp_snprintf(grid, sizeof grid, "--grid=%ux%u", bench_opt.cols, bench_opt.rows);
    args[n++] = bench_self;
    args[n++] = "+terminal";
    args[n++] = launched;
    args[n++] = file;
    args[n++] = "--runs=1";
    args[n++] = mib;
    args[n++] = grid;
    if (bench_opt.only) {
        stbsp_snprintf(only, sizeof only, "--only=%s", bench_opt.only);
        args[n++] = only;
    }
    for (int i = 0; i < argc; i++) {
        args[n++] = argv[i];
    }
    args[n] = NULL;
    start = PlatformTime();
    stbsp_snprintf(launched, sizeof launched, "--launched=%llu", (unsigned long long)start);
    if (v->command) {
        len = (size_t)stbsp_snprintf(command, sizeof command, "%s", v->command);
        for (int i = 0; i < n && len < sizeof command; i++) {
            len += (size_t)stbsp_snprintf(command + len, (int)(sizeof command - len), strpbrk(args[i], " \t") ? " \"%s\"" : " %s", args[i]);
        }
        if (len >= sizeof command - 1) {
            BenchDie("the command for %s is too long", v->name);
        }
        if (!BenchLaunchTerminal(&l, command)) {
            BenchDie("cannot run %s", v->command);
        }
    } else {
        if (PlatformPtyOpen(&bare, (dimensions){ bench_opt.cols, bench_opt.rows, 0, 0 }, (spawn_options){ .argv = args })) {
            BenchDie("cannot open a pty");
        }
#if defined(_WIN32)
        /* ConPTY asks as it starts, and waits for this. */
        PlatformPtyWrite(&bare, STR("\x1b[?62;4;22c"));
#endif
    }
    while (!done && PlatformTime() - start < BENCH_VERSUS_NS) {
        if (v->command) {
            BenchSleep(10);
        } else {
            for (int i = 0; i < 64; i++) {
                BenchRivalBare(&bare, tail, buf, sizeof buf);
            }
        }
        done = BenchRivalRead(v, &l, f, &at);
        if (!at && PlatformTime() - start > BENCH_LAUNCH_NS) {
            break;
        }
    }
    if (!done) {
        BenchLaunchFail(v, &l, f, at ? "stopped before the end" : "did not run +terminal");
    }
    fclose(f);
    if (v->command) {
        BenchLaunchEnd(&l);
    } else {
        PlatformPtyClose(&bare);
    }
}

/* One cost for each terminal, where less is better. Color marks those that
   differ from the first by more than noise. */
static void
BenchVersusPrint(bench_rival *rivals, int n)
{
    const bench_row *names[BENCH_VERSUS_MAX * BENCH_VERSUS_ROWS];
    int len = 0, wide = 0;

    for (int v = 0; v < n; v++) {
        wide = MAX(wide, (int)strlen(rivals[v].name));
        for (int i = 0; i < rivals[v].len; i++) {
            int k = 0;

            while (k < len && strcmp(names[k]->name, rivals[v].rows[i].name)) {
                k++;
            }
            if (k == len) {
                names[len++] = &rivals[v].rows[i];
            }
        }
    }
    for (size_t s = 0; s < sizeof bench_tty_sections / sizeof *bench_tty_sections; s++) {
        const char *section = bench_tty_sections[s].name;
        bool memory = !strcmp(section, "memory"), head = false;
        const char *unit = memory ? "mib" : "ms";

        for (int k = 0; k < len; k++) {
            const bench_row *base = NULL;
            size_t cut = strlen(section);

            if (strncmp(names[k]->name, section, cut) || names[k]->name[cut] != '/') {
                continue;
            }
            if (!head) {
                char line[BENCH_VERSUS_MAX * 24 + 16];
                int at = stbsp_snprintf(line, sizeof line, "%-10s", "case");

                for (int v = 0; v < n; v++) {
                    at += stbsp_snprintf(line + at, (int)sizeof line - at, "  %*s_%s", wide + 3 - (int)strlen(unit),
                                         rivals[v].name, unit);
                }
                BenchHead(section, line);
                head = true;
            }
            printf("%-10s", names[k]->name + cut + 1);
            for (int v = 0; v < n; v++) {
                const bench_row *r = NULL;
                const char *color = "";
                bench_stats s;

                for (int i = 0; i < rivals[v].len; i++) {
                    r = !strcmp(rivals[v].rows[i].name, names[k]->name) ? &rivals[v].rows[i] : r;
                }
                if (!r) {
                    printf("  %*s", wide + 4, "-");
                    continue;
                }
                s = BenchCost(r);
                base = v ? base : r;
                /* Too few runs show no noise, not that there is none. */
                if (base && MIN(r->n, base->n) >= BENCH_VERSUS_MIN) {
                    bench_stats first = BenchCost(base);
                    double change = s.median / first.median - 1;

                    /* Two medians of noise are closer than this 19 times out of 20. */
                    if (fabs(change) >= MAX(5 * MAX(s.spread, first.spread) / sqrt(MIN(r->n, base->n)), BENCH_TTY_MARGIN)) {
                        color = change < 0 ? BENCH_GREEN : BENCH_RED;
                    }
                }
                printf("  %s%*.2f%s", BenchStyle(color), wide + 4, s.median / (memory ? 1048576 : 1e6), BenchStyle(*color ? BENCH_PLAIN : ""));
            }
            putchar('\n');
        }
    }
}

static int
BenchVersus(int argc, char **argv)
{
    static bench_rival rivals[BENCH_VERSUS_MAX];
    static char sections[256];
    char *want[8], dir[SPAWN_PATH_MAX - 64];
    int wants = 0;
    double slowest = 0, fastest = 0;
    str tmp;

    if (argc < 1 || argc > BENCH_VERSUS_MAX) {
        BenchDie("+versus needs 1 to %d terminals, as NAME=COMMAND or " BENCH_VERSUS_BARE, BENCH_VERSUS_MAX);
    }
    if (bench_opt.runs > BENCH_TTY_MAX_RUNS) {
        BenchDie("at most --runs=%d here", BENCH_TTY_MAX_RUNS);
    }
    for (int i = 0; i < argc; i++) {
        const char *cut = strchr(argv[i], '=');
        size_t len = cut ? (size_t)(cut - argv[i]) : strlen(argv[i]);

        if (!len || len >= sizeof rivals[i].name || (!cut && strcmp(argv[i], BENCH_VERSUS_BARE))) {
            BenchDie("'%s': expected NAME=COMMAND or " BENCH_VERSUS_BARE, argv[i]);
        }
        memcpy(rivals[i].name, argv[i], len);
        rivals[i].command = cut ? cut + 1 : NULL;
    }
    if (bench_opt.sections) {
        stbsp_snprintf(sections, sizeof sections, "%s", bench_opt.sections);
        for (char *s = strtok(sections, ","); s && wants < 8; s = strtok(NULL, ",")) {
            want[wants++] = s;
        }
    }
    BenchFullSpeed();
    bench_opt.report = "";
    BenchTtyCheckSections(wants, want);
    bench_opt.memory = BenchTtyWants(wants, want, "memory") &&
                       (!bench_opt.only || strstr(bench_opt.only, "before") || strstr(bench_opt.only, "after"));
#if defined(_WIN32)
    if (!PlatformInit()) {
        BenchDie("cannot start");
    }
    tmp = PlatformEnvGet("TEMP", dir, sizeof dir, &tmp) ? tmp : STR(".");
#else
    signal(SIGPIPE, SIG_IGN);
    tmp = PlatformEnvGet("TMPDIR", dir, sizeof dir, &tmp) ? tmp : STR("/tmp");
#endif
    stbsp_snprintf(bench_temp, sizeof bench_temp, "%.*s/velocitty-bench-%d.txt", (int)tmp.len, tmp.ptr, PlatformPid());
    printf("velocitty-bench +versus runs=%d mib=%u grid=%ux%u\n", bench_opt.runs, (unsigned)(bench_opt.bytes >> 20), bench_opt.cols,
           bench_opt.rows);
    for (int run = 0; run < bench_opt.runs; run++) {
        for (int i = 0; i < argc; i++) {
            /* Each goes first as often as the others. */
            bench_rival *v = &rivals[(run + i) % argc];
            double clock;

            fprintf(stderr, "\rrun %d of %d: %-16s", run + 1, bench_opt.runs, v->name);
            BenchSleep((int)bench_opt.rest * 1000);
            BenchRivalRun(v, wants, want, bench_temp);
            clock = BenchClock();
            slowest = slowest > 0 ? MIN(slowest, clock) : clock;
            fastest = MAX(fastest, clock);
        }
    }
    fprintf(stderr, "\r%40s\r", "");
    remove(bench_temp);
    for (int i = 0; i < argc; i++) {
        unsigned cols = 0, rows = 0;

        printf("%-15s  %-20s  %s\n", rivals[i].name, rivals[i].size, rivals[i].command ? rivals[i].command : "");
        sscanf(rivals[i].size, "%ux%u", &cols, &rows);
        if (cols != bench_opt.cols || rows != bench_opt.rows) {
            printf("%-15s  NOT %ux%u, so its results cannot be compared\n", "", bench_opt.cols, bench_opt.rows);
        }
    }
    printf("%-15s  %.1f to %.1f GHz\n", "clock", slowest, fastest);
    if (fastest > slowest * BENCH_CLOCK_DRIFT) {
        printf("%-15s  %sTOO UNEVEN%s: the processor got hot or saved power, so run this again with --rest\n", "", BenchStyle(BENCH_RED),
               BenchStyle(BENCH_PLAIN));
    }
    BenchVersusPrint(rivals, argc);
    return 0;
}
