#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "poof.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#ifndef POOF_CC
#if defined(__MINGW32__) || defined(__GNUC__)
#define POOF_CC "gcc"
#else
#define POOF_CC "cl"
#endif
#endif
#else
#include <arpa/inet.h>
#include <dirent.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#define POOF_CC "cc"
#endif

#define POOF_CMD_MAX 256
#define POOF_TEXT_MAX 8192

typedef struct {
    const char *argv[POOF_CMD_MAX + 1];
    int argc;
    char text[POOF_TEXT_MAX];
    size_t used;
    int full;
} poof_args;

typedef struct {
    const char *optimization[4];
    const char *debug;
    const char *define;
    const char *include;
    const char *output[2];
    const char *lib[2];
} poof_syntax;

static const poof_syntax poof_gcc = {
    { "-O0", "-O1", "-O2", "-O3" }, "-g", "-D", "-I", { "-o", "-o" }, { "-l", "" },
};

static const poof_syntax poof_msvc = {
    { "/Od", "/O1", "/O2", "/O2" }, "/Zi", "/D", "/I", { "/Fe:", "/Fo:" }, { "", ".lib" },
};

static void
PoofArg(poof_args *args, const char *prefix, const char *value, const char *suffix)
{
    if (!value) {
        return;
    }

    char *at = args->text + args->used;
    size_t room = sizeof args->text - args->used;
    int len = snprintf(at, room, "%s%s%s", prefix, value, suffix);
    if (args->argc == POOF_CMD_MAX || len < 0 || (size_t)len >= room) {
        args->full = 1;
        return;
    }

    args->used += (size_t)len + 1;
    args->argv[args->argc++] = at;
}

static void
PoofArgList(poof_args *args, const char *prefix, const char *const *list, const char *suffix)
{
    for (int i = 0; i < POOF_LIST_MAX && list[i]; i++) {
        PoofArg(args, prefix, list[i], suffix);
    }
}

#if defined(_WIN32)
static int
PoofCommandLine(char *line, size_t size, const char **argv)
{
    char *p = line;
    for (int i = 0; argv[i]; i++) {
        const char *arg = argv[i];
        int quote = !*arg || strpbrk(arg, " \t\"");
        if ((size_t)(p - line) + 2 * strlen(arg) + 4 > size) {
            return -1;
        }

        *p++ = ' ';
        if (quote) {
            *p++ = '"';
        }

        for (const char *c = arg;; c++) {
            size_t slashes = strspn(c, "\\");
            c += slashes;
            size_t emit = (*c == '"' || (!*c && quote)) ? slashes * 2 + (*c == '"') : slashes;
            memset(p, '\\', emit);
            p += emit;
            if (!*c) {
                break;
            }
            *p++ = *c;
        }

        if (quote) {
            *p++ = '"';
        }
    }

    *p = '\0';
    return 0;
}
#endif

static int
PoofRun(poof_args *args)
{
    if (args->full) {
        fprintf(stderr, "[poof] %s: too many arguments\n", args->argv[0]);
        return -1;
    }

    fprintf(stderr, "[poof]");
    for (int i = 0; i < args->argc; i++) {
        fprintf(stderr, strchr(args->argv[i], ' ') ? " '%s'" : " %s", args->argv[i]);
    }
    fprintf(stderr, "\n");

#if defined(_WIN32)
    char line[32768];
    STARTUPINFOA startup = { .cb = sizeof startup };
    PROCESS_INFORMATION process;
    if (PoofCommandLine(line, sizeof line, args->argv) < 0 ||
        !CreateProcessA(NULL, line + 1, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) {
        fprintf(stderr, "[poof] %s: could not start\n", args->argv[0]);
        return 127;
    }

    DWORD code = 0;
    WaitForSingleObject(process.hProcess, INFINITE);
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return (int)code;
#else
    pid_t pid = fork();
    if (pid == 0) {
        execvp(args->argv[0], (char *const *)args->argv);
        fprintf(stderr, "[poof] %s: %s\n", args->argv[0], strerror(errno));
        _exit(127);
    }

    int status;
    if (pid < 0 || waitpid(pid, &status, 0) < 0) {
        perror("[poof]");
        return -1;
    }

    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

static int
PoofCmdInternal(const char *program, ...)
{
    poof_args args = { 0 };
    va_list list;
    va_start(list, program);
    for (const char *arg = program; arg; arg = va_arg(list, const char *)) {
        PoofArg(&args, "", arg, "");
    }
    va_end(list);

    return PoofRun(&args);
}

static int
PoofIsMsvc(const char *compiler)
{
    const char *name = compiler;
    for (const char *c = compiler; *c; c++) {
        name = (*c == '/' || *c == '\\') ? c + 1 : name;
    }

    return !strcmp(name, "cl") || !strcmp(name, "cl.exe") ||
           !strcmp(name, "clang-cl") || !strcmp(name, "clang-cl.exe");
}

static int
PoofCompile(poof_compile_flags flags)
{
    const char *compiler = flags.compiler ? flags.compiler : POOF_CC;
    const poof_syntax *syntax = PoofIsMsvc(compiler) ? &poof_msvc : &poof_gcc;

    int object = 0;
    for (int i = 0; i < POOF_LIST_MAX && flags.flags[i]; i++) {
        object |= !strcmp(flags.flags[i], "-c") || !strcmp(flags.flags[i], "/c");
    }

    poof_args args = { 0 };
    PoofArg(&args, "", compiler, "");
    PoofArgList(&args, "", flags.flags, "");
    PoofArg(&args, "", syntax->optimization[flags.optimization > 3 ? 3 : flags.optimization], "");
    PoofArg(&args, "", flags.debug ? syntax->debug : NULL, "");
    PoofArgList(&args, syntax->define, flags.defines, "");
    PoofArgList(&args, syntax->include, flags.includes, "");
    PoofArg(&args, syntax->output[object], flags.output, "");
    PoofArgList(&args, "", flags.inputs, "");
    PoofArgList(&args, syntax->lib[0], flags.libs, syntax->lib[1]);

    return PoofRun(&args);
}

#if defined(_WIN32)
typedef SOCKET poof_socket;
typedef HANDLE poof_process;
#define POOF_NO_SOCKET INVALID_SOCKET
#define POOF_NO_PROCESS NULL
#else
typedef int poof_socket;
typedef pid_t poof_process;
#define POOF_NO_SOCKET (-1)
#define POOF_NO_PROCESS 0
#endif

#define POOF_REQUEST_MAX 65536

static volatile long poof_generation;
static uint16_t poof_target;

static const char poof_script[] =
    "<script>(function(){var v=%ld;function p(){fetch('/__poof?v='+v,{cache:'no-store'})"
    ".then(function(r){return r.text()}).then(function(t){if(t!==String(v))location.reload();else p()})"
    ".catch(function(){setTimeout(p,1000)})}p()})();</script>";

static void
PoofSleep(int ms)
{
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&t, NULL);
#endif
}

static void
PoofClose(poof_socket s)
{
#if defined(_WIN32)
    closesocket(s);
#else
    close(s);
#endif
}

static int
PoofStat(const char *path, int64_t *time, int64_t *size, int *dir)
{
    struct stat st;

    if (stat(path, &st)) {
        return -1;
    }
    *time = (int64_t)st.st_mtime * 1000000000;
#if defined(__linux__)
    *time += st.st_mtim.tv_nsec;
#endif
    *size = (int64_t)st.st_size;
#if defined(S_ISDIR)
    *dir = S_ISDIR(st.st_mode);
#else
    *dir = (st.st_mode & _S_IFMT) == _S_IFDIR;
#endif
    return 0;
}

static int
PoofStaleInternal(const char *output, ...)
{
    int64_t out_time, time, size;
    int dir, stale;
    va_list list;

    if (PoofStat(output, &out_time, &size, &dir)) {
        return 1;
    }
    stale = 0;
    va_start(list, output);
    for (const char *input = va_arg(list, const char *); input; input = va_arg(list, const char *)) {
        stale |= PoofStat(input, &time, &size, &dir) || time > out_time;
    }
    va_end(list);
    return stale;
}

static uint64_t
PoofHash(uint64_t h, const void *data, size_t len)
{
    const unsigned char *p = data;

    for (size_t i = 0; i < len; i++) {
        h = (h ^ p[i]) * 0x100000001b3ull;
    }
    return h;
}

static uint64_t
PoofScan(const char *path, const char *const *ignore)
{
    uint64_t sum = 0;
    int64_t time, size;
    int dir;

    for (int i = 0; i < POOF_LIST_MAX && ignore[i]; i++) {
        if (!strcmp(path, ignore[i])) {
            return 0;
        }
    }
    if (PoofStat(path, &time, &size, &dir)) {
        return PoofHash(0xcbf29ce484222325ull, path, strlen(path));
    }
    if (!dir) {
        uint64_t h = PoofHash(0xcbf29ce484222325ull, path, strlen(path));
        h = PoofHash(h, &time, sizeof time);
        return PoofHash(h, &size, sizeof size);
    }

#if defined(_WIN32)
    char pattern[1024];
    WIN32_FIND_DATAA entry;
    HANDLE find;

    snprintf(pattern, sizeof pattern, "%s/*", path);
    find = FindFirstFileA(pattern, &entry);
    if (find == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        char child[1024];
        if (entry.cFileName[0] != '.' &&
            (size_t)snprintf(child, sizeof child, "%s/%s", path, entry.cFileName) < sizeof child) {
            sum += PoofScan(child, ignore);
        }
    } while (FindNextFileA(find, &entry));
    FindClose(find);
#else
    DIR *d = opendir(path);
    struct dirent *entry;

    if (!d) {
        return 0;
    }
    while ((entry = readdir(d))) {
        char child[1024];
        if (entry->d_name[0] != '.' &&
            (size_t)snprintf(child, sizeof child, "%s/%s", path, entry->d_name) < sizeof child) {
            sum += PoofScan(child, ignore);
        }
    }
    closedir(d);
#endif
    return sum;
}

static uint64_t
PoofScanList(const char *const *paths, const char *const *ignore)
{
    uint64_t sum = 0;

    for (int i = 0; i < POOF_LIST_MAX && paths[i]; i++) {
        sum += PoofScan(paths[i], ignore);
    }
    return sum;
}

static poof_process
PoofSpawn(const char *const *run)
{
    const char *argv[POOF_LIST_MAX + 1] = { 0 };

    for (int i = 0; i < POOF_LIST_MAX && run[i]; i++) {
        argv[i] = run[i];
    }
#if defined(_WIN32)
    char line[32768];
    STARTUPINFOA startup = { .cb = sizeof startup };
    PROCESS_INFORMATION process;

    if (PoofCommandLine(line, sizeof line, argv) < 0 ||
        !CreateProcessA(NULL, line + 1, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) {
        return POOF_NO_PROCESS;
    }
    CloseHandle(process.hThread);
    return process.hProcess;
#else
    pid_t pid = fork();

    if (pid == 0) {
        execvp(argv[0], (char *const *)argv);
        fprintf(stderr, "[poof] %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    return pid < 0 ? POOF_NO_PROCESS : pid;
#endif
}

static int
PoofExited(poof_process p)
{
#if defined(_WIN32)
    if (WaitForSingleObject(p, 0) != WAIT_OBJECT_0) {
        return 0;
    }
    CloseHandle(p);
    return 1;
#else
    return waitpid(p, NULL, WNOHANG) == p;
#endif
}

static void
PoofKill(poof_process p)
{
#if defined(_WIN32)
    TerminateProcess(p, 1);
    WaitForSingleObject(p, 5000);
    CloseHandle(p);
#else
    kill(p, SIGTERM);
    for (int i = 0; i < 50; i++) {
        if (waitpid(p, NULL, WNOHANG) == p) {
            return;
        }
        PoofSleep(100);
    }
    kill(p, SIGKILL);
    waitpid(p, NULL, 0);
#endif
}

static poof_socket
PoofConnect(uint16_t port)
{
    struct sockaddr_in addr = { 0 };
    poof_socket s = socket(AF_INET, SOCK_STREAM, 0);

    if (s == POOF_NO_SOCKET) {
        return s;
    }
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, (struct sockaddr *)&addr, sizeof addr)) {
        PoofClose(s);
        return POOF_NO_SOCKET;
    }
    return s;
}

static int
PoofSend(poof_socket s, const char *data, size_t len)
{
    while (len) {
        int n = send(s, data, (int)(len > 65536 ? 65536 : len), 0);
        if (n <= 0) {
            return -1;
        }
        data += n;
        len -= (size_t)n;
    }
    return 0;
}

static int
PoofHeaderIs(const char *line, const char *name)
{
    size_t i = 0;

    for (; name[i]; i++) {
        char c = line[i];
        if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != name[i]) {
            return 0;
        }
    }
    return line[i] == ':';
}

static const char *
PoofHeader(const char *head, const char *end, const char *name)
{
    for (const char *line = strstr(head, "\r\n"); line && line + 2 < end; line = strstr(line + 2, "\r\n")) {
        if (PoofHeaderIs(line + 2, name)) {
            return line + 2 + strlen(name) + 1;
        }
    }
    return NULL;
}

static int
PoofHeaderHas(const char *value, const char *word)
{
    const char *end = value ? strstr(value, "\r\n") : NULL;
    size_t n = strlen(word);

    for (const char *at = value; end && at + n <= end; at++) {
        size_t i = 0;

        while (i < n && (at[i] >= 'A' && at[i] <= 'Z' ? at[i] + 32 : at[i]) == word[i]) {
            i++;
        }
        if (i == n) {
            return 1;
        }
    }
    return 0;
}

static const char *
PoofFindBody(const char *data, size_t len)
{
    for (size_t i = 0; i + 4 <= len; i++) {
        if (!memcmp(data + i, "\r\n\r\n", 4)) {
            return data + i + 4;
        }
    }
    return NULL;
}

static void
PoofReply(poof_socket c, const char *status, const char *type, const char *body, size_t len)
{
    char head[256];
    int n = snprintf(head, sizeof head,
        "HTTP/1.1 %s\r\nContent-Type: %s\r\nCache-Control: no-store\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
        status, type, len);

    PoofSend(c, head, (size_t)n);
    PoofSend(c, body, len);
}

static void
PoofWaiting(poof_socket c)
{
    char page[1024];
    int n = snprintf(page, sizeof page,
        "<!doctype html><meta charset=\"utf-8\"><title>Poof</title>"
        "<p style=\"font:16px system-ui;margin:2rem\">The site is not running yet. See the terminal; "
        "this page reloads on its own.</p>");

    n += snprintf(page + n, sizeof page - (size_t)n, poof_script, poof_generation);
    PoofReply(c, "503 Service Unavailable", "text/html; charset=utf-8", page, (size_t)n);
}

static void
PoofProxy(poof_socket c, char *req, size_t have, size_t head_len)
{
    const char *drop[] = { "connection", "keep-alive", "accept-encoding", "proxy-connection",
                           "if-none-match", "if-modified-since" };
    const char *length = PoofHeader(req, req + head_len, "content-length");
    size_t want = head_len + (length ? strtoul(length, NULL, 10) : 0);
    char *out = NULL;
    char *res = NULL;
    size_t out_len = 0, res_len = 0, res_cap = 65536;
    poof_socket b;

    if (want > POOF_REQUEST_MAX) {
        PoofReply(c, "413 Content Too Large", "text/plain", "too large\n", 10);
        return;
    }
    while (have < want) {
        int n = recv(c, req + have, (int)(want - have), 0);
        if (n <= 0) {
            return;
        }
        have += (size_t)n;
    }

    b = PoofConnect(poof_target);
    if (b == POOF_NO_SOCKET) {
        PoofWaiting(c);
        return;
    }

    out = malloc(have + 64);
    res = malloc(res_cap);
    if (!out || !res) {
        goto done;
    }
    for (const char *line = req; line < req + head_len - 2;) {
        const char *next = strstr(line, "\r\n") + 2;
        int keep = 1;

        for (size_t k = 0; k < sizeof drop / sizeof drop[0] && line != req; k++) {
            keep &= !PoofHeaderIs(line, drop[k]);
        }
        if (keep) {
            memcpy(out + out_len, line, (size_t)(next - line));
            out_len += (size_t)(next - line);
        }
        line = next;
    }
    out_len += (size_t)sprintf(out + out_len, "Connection: close\r\n\r\n");
    memcpy(out + out_len, req + head_len, have - head_len);
    out_len += have - head_len;
    if (PoofSend(b, out, out_len)) {
        goto done;
    }

    for (;;) {
        int n;
        if (res_len == res_cap) {
            char *grown = realloc(res, res_cap * 2);
            if (!grown) {
                goto done;
            }
            res = grown;
            res_cap *= 2;
        }
        n = recv(b, res + res_len, (int)(res_cap - res_len), 0);
        if (n <= 0) {
            break;
        }
        res_len += (size_t)n;
    }

    {
        const char *body = PoofFindBody(res, res_len);
        const char *type = body ? PoofHeader(res, body, "content-type") : NULL;
        const char *chunked = body ? PoofHeader(res, body, "transfer-encoding") : NULL;
        int inject = PoofHeaderHas(type, "text/html") && !PoofHeaderHas(chunked, "chunked") &&
                     strncmp(req, "HEAD ", 5);
        char script[sizeof poof_script + 32];
        size_t script_len = 0, body_len, at;

        if (!body) {
            PoofSend(c, res, res_len);
            goto done;
        }
        body_len = res_len - (size_t)(body - res);
        at = body_len;
        for (size_t i = body_len; inject && i >= 7; i--) {
            if (!strncmp(body + i - 7, "</body>", 7) || !strncmp(body + i - 7, "</BODY>", 7)) {
                at = i - 7;
                break;
            }
        }
        inject = inject && at < body_len;
        if (inject) {
            script_len = (size_t)snprintf(script, sizeof script, poof_script, poof_generation);
        }
        free(out);
        out = malloc(res_len + script_len + 128);
        if (!out) {
            goto done;
        }
        out_len = 0;
        for (const char *line = res; line < body - 2;) {
            const char *next = strstr(line, "\r\n") + 2;
            int keep = line == res || !(PoofHeaderIs(line, "connection") || PoofHeaderIs(line, "keep-alive") ||
                                        PoofHeaderIs(line, "cache-control") || PoofHeaderIs(line, "expires") ||
                                        PoofHeaderIs(line, "etag") || PoofHeaderIs(line, "last-modified") ||
                                        (inject && PoofHeaderIs(line, "content-length")));
            if (keep) {
                memcpy(out + out_len, line, (size_t)(next - line));
                out_len += (size_t)(next - line);
            }
            line = next;
        }
        if (inject) {
            out_len += (size_t)sprintf(out + out_len, "Content-Length: %zu\r\n", body_len + script_len);
        }
        out_len += (size_t)sprintf(out + out_len, "Cache-Control: no-store\r\nConnection: close\r\n\r\n");
        memcpy(out + out_len, body, at);
        out_len += at;
        memcpy(out + out_len, script, script_len);
        out_len += script_len;
        memcpy(out + out_len, body + at, body_len - at);
        out_len += body_len - at;
        PoofSend(c, out, out_len);
    }

done:
    free(out);
    free(res);
    PoofClose(b);
}

static void
PoofServe(poof_socket c)
{
    char *req = malloc(POOF_REQUEST_MAX + 1);
    const char *body = NULL;
    size_t have = 0;

    while (req && !body && have < POOF_REQUEST_MAX) {
        int n = recv(c, req + have, (int)(POOF_REQUEST_MAX - have), 0);
        if (n <= 0) {
            break;
        }
        have += (size_t)n;
        req[have] = '\0';
        body = PoofFindBody(req, have);
    }

    if (body && !strncmp(strchr(req, ' ') ? strchr(req, ' ') + 1 : "", "/__poof", 7)) {
        const char *v = strstr(req, "v=");
        long seen = v ? strtol(v + 2, NULL, 10) : -1;
        char text[32];
        int n;

        for (int i = 0; i < 250 && poof_generation == seen; i++) {
            PoofSleep(100);
        }
        n = snprintf(text, sizeof text, "%ld", poof_generation);
        PoofReply(c, "200 OK", "text/plain", text, (size_t)n);
    } else if (body) {
        PoofProxy(c, req, have, (size_t)(body - req));
    }
    free(req);
    PoofClose(c);
}

#if defined(_WIN32)
static DWORD WINAPI
PoofServeThread(LPVOID arg)
{
    PoofServe((poof_socket)(uintptr_t)arg);
    return 0;
}
#else
static void *
PoofServeThread(void *arg)
{
    PoofServe((poof_socket)(intptr_t)arg);
    return NULL;
}
#endif

#if defined(_WIN32)
static DWORD WINAPI
PoofAcceptThread(LPVOID arg)
#else
static void *
PoofAcceptThread(void *arg)
#endif
{
    poof_socket listener = (poof_socket)(uintptr_t)arg;

    for (;;) {
        poof_socket c = accept(listener, NULL, NULL);

        if (c == POOF_NO_SOCKET) {
            continue;
        }
#if defined(_WIN32)
        HANDLE t = CreateThread(NULL, 0, PoofServeThread, (LPVOID)(uintptr_t)c, 0, NULL);
        if (t) {
            CloseHandle(t);
        } else {
            PoofClose(c);
        }
#else
        pthread_t t;
        if (pthread_create(&t, NULL, PoofServeThread, (void *)(intptr_t)c)) {
            PoofClose(c);
        } else {
            pthread_detach(t);
        }
#endif
    }
#if defined(_WIN32)
    return 0;
#else
    return NULL;
#endif
}

static poof_process
PoofRestart(poof_live *live, poof_process site)
{
    if (site != POOF_NO_PROCESS) {
        PoofKill(site);
    }
    site = PoofSpawn(live->run);
    if (site == POOF_NO_PROCESS) {
        fprintf(stderr, "[poof] %s: could not start\n", live->run[0]);
        return site;
    }
    for (int i = 0; i < 100; i++) {
        poof_socket s = PoofConnect(live->target);
        if (s != POOF_NO_SOCKET) {
            PoofClose(s);
            break;
        }
        PoofSleep(100);
    }
    poof_generation++;
    fprintf(stderr, "[poof] live at http://localhost:%u\n", live->port);
    return site;
}

static int
PoofLive(poof_live live)
{
    struct sockaddr_in addr = { 0 };
    poof_process site = POOF_NO_PROCESS;
    poof_socket listener;
    uint64_t watched, reloaded;
    int one = 1;

#if defined(_WIN32)
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) {
        return 1;
    }
#else
    signal(SIGPIPE, SIG_IGN);
#endif

    poof_target = live.target;
    listener = socket(AF_INET, SOCK_STREAM, 0);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(live.port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
    if (listener == POOF_NO_SOCKET || bind(listener, (struct sockaddr *)&addr, sizeof addr) || listen(listener, 64)) {
        fprintf(stderr, "[poof] cannot listen on port %u\n", live.port);
        return 1;
    }
#if defined(_WIN32)
    HANDLE t = CreateThread(NULL, 0, PoofAcceptThread, (LPVOID)(uintptr_t)listener, 0, NULL);
    if (!t) {
        return 1;
    }
    CloseHandle(t);
#else
    pthread_t t;
    if (pthread_create(&t, NULL, PoofAcceptThread, (void *)(intptr_t)listener)) {
        return 1;
    }
    pthread_detach(t);
#endif

    watched = PoofScanList(live.watch, live.ignore);
    reloaded = PoofScanList(live.reload, live.ignore);
    if (live.build() == 0) {
        site = PoofRestart(&live, site);
    } else {
        fprintf(stderr, "[poof] build failed; fix it and save to try again\n");
    }

    for (;;) {
        uint64_t now;

        PoofSleep(200);
        if (site != POOF_NO_PROCESS && PoofExited(site)) {
            fprintf(stderr, "[poof] the site stopped; save a file to start it again\n");
            site = POOF_NO_PROCESS;
        }
        now = PoofScanList(live.watch, live.ignore);
        if (now != watched) {
            do {
                watched = now;
                PoofSleep(100);
                now = PoofScanList(live.watch, live.ignore);
            } while (now != watched);
            fprintf(stderr, "[poof] change, rebuilding\n");
            if (live.build() == 0) {
                site = PoofRestart(&live, site);
            } else {
                fprintf(stderr, "[poof] build failed; still serving the last build\n");
            }
            watched = PoofScanList(live.watch, live.ignore);
            continue;
        }
        now = PoofScanList(live.reload, live.ignore);
        if (now != reloaded) {
            reloaded = now;
            poof_generation++;
            fprintf(stderr, "[poof] reload\n");
        }
    }
}

static void
PoofRebuildInternal(int argc, char **argv, const char *source)
{
    static const char poof_source[] = __FILE__;
    char header[1024];
    char binary[1024];
    char old[1040];
    size_t len = strlen(poof_source);
    int n;

    snprintf(header, sizeof header, "%.*s.h", (int)(len > 2 ? len - 2 : len), poof_source);
#if defined(_WIN32)
    len = strlen(argv[0]);
    n = snprintf(binary, sizeof binary, "%s%s", argv[0],
                 len > 4 && (!strcmp(argv[0] + len - 4, ".exe") || !strcmp(argv[0] + len - 4, ".EXE")) ? "" : ".exe");
#else
    n = snprintf(binary, sizeof binary, "%s", argv[0]);
#endif
    if (n < 0 || (size_t)n >= sizeof binary || !PoofStale(binary, source, poof_source, header)) {
        return;
    }

    fprintf(stderr, "[poof] %s changed, rebuilding %s\n", source, binary);
    snprintf(old, sizeof old, "%s.old", binary);
    remove(old);
    if (rename(binary, old)) {
        fprintf(stderr, "[poof] cannot move %s aside\n", binary);
        exit(1);
    }
#if defined(_WIN32)
    if (PoofCompile((poof_compile_flags){ .output = binary, .inputs = { source }, .libs = { "ws2_32" } })) {
#else
    if (PoofCompile((poof_compile_flags){ .output = binary, .inputs = { source } })) {
#endif
        rename(old, binary);
        fprintf(stderr, "[poof] rebuilding %s failed\n", binary);
        exit(1);
    }

#if defined(_WIN32)
    {
        poof_args args = { 0 };

        PoofArg(&args, "", binary, "");
        for (int i = 1; i < argc; i++) {
            PoofArg(&args, "", argv[i], "");
        }
        exit(PoofRun(&args));
    }
#else
    (void)argc;
    remove(old);
    execv(binary, argv);
    fprintf(stderr, "[poof] %s: %s\n", binary, strerror(errno));
    exit(1);
#endif
}
