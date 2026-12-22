/* The shells installed here, for the picker and for naming tabs. */

#define SHELLS_MAX      32
#define SHELLS_ARG      128
#define SHELLS_LXSS     L"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss"
#define SHELLS_GIT      L"SOFTWARE\\GitForWindows"

typedef struct {
    tab_shell   about;
    char        args[2][SHELLS_ARG];
    const char *argv[4];
} win32_shell;

static win32_shell win32_shells[SHELLS_MAX];
static int win32_shells_len;

static void
Win32ShellAdd(const char *name, const WCHAR *program, const WCHAR *icon, const char *arg0, const char *arg1)
{
    win32_shell *s = &win32_shells[win32_shells_len];
    const char *args[2] = { arg0, arg1 };

    if (win32_shells_len == SHELLS_MAX || GetFileAttributesW(program) == INVALID_FILE_ATTRIBUTES) {
        return;
    }
    memset(s, 0, sizeof *s);
    stbsp_snprintf(s->about.name, sizeof s->about.name, "%s", name);
    if (!Win32Utf16To8(program, -1, s->about.program, sizeof s->about.program) ||
        !Win32Utf16To8(icon, -1, s->about.icon, sizeof s->about.icon)) {
        return;
    }
    s->argv[0] = s->about.program;
    for (int i = 0; i < 2 && args[i]; i++) {
        stbsp_snprintf(s->args[i], SHELLS_ARG, "%s", args[i]);
        s->argv[i + 1] = s->args[i];
    }
    win32_shells_len++;
}

static void
Win32ShellAddDistros(const WCHAR *wsl)
{
    WCHAR key[64], name[SHELLS_ARG];
    char distro[SHELLS_ARG];
    HKEY lxss;

    if (RegOpenKeyExW(HKEY_CURRENT_USER, SHELLS_LXSS, 0, KEY_READ, &lxss)) {
        return;
    }
    for (DWORD i = 0, len = 64; !RegEnumKeyExW(lxss, i, key, &len, NULL, NULL, NULL, NULL); i++, len = 64) {
        DWORD size = sizeof name;

        /* Docker's own are not for people. */
        if (!RegGetValueW(lxss, key, L"DistributionName", RRF_RT_REG_SZ, NULL, name, &size) &&
            wcsncmp(name, L"docker-desktop", 14) && Win32Utf16To8(name, -1, distro, sizeof distro)) {
            Win32ShellAdd(distro, wsl, wsl, "-d", distro);
        }
    }
    RegCloseKey(lxss);
}

static void
Win32ShellsFind(void)
{
    static WCHAR env[WIN32_CMDLINE];
    WCHAR system[MAX_PATH], path[WIN32_FILE_PATH], icon[WIN32_FILE_PATH], git[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"PATH", env, WIN32_CMDLINE), size = sizeof git;

    win32_shells_len = 0;
    /* Only PATH: the current folder is not to be trusted with a shell. */
    if (n && n < WIN32_CMDLINE && (n = SearchPathW(env, L"pwsh.exe", NULL, WIN32_FILE_PATH, path, NULL)) && n < WIN32_FILE_PATH) {
        Win32ShellAdd("PowerShell", path, path, NULL, NULL);
    }
    if (GetSystemDirectoryW(system, MAX_PATH)) {
        swprintf(path, WIN32_FILE_PATH, L"%ls\\WindowsPowerShell\\v1.0\\powershell.exe", system);
        Win32ShellAdd("Windows PowerShell", path, path, NULL, NULL);
        swprintf(path, WIN32_FILE_PATH, L"%ls\\cmd.exe", system);
        Win32ShellAdd("Command Prompt", path, path, NULL, NULL);
    }
    if (!RegGetValueW(HKEY_LOCAL_MACHINE, SHELLS_GIT, L"InstallPath", RRF_RT_REG_SZ, NULL, git, &size) ||
        (size = sizeof git, !RegGetValueW(HKEY_CURRENT_USER, SHELLS_GIT, L"InstallPath", RRF_RT_REG_SZ, NULL, git, &size))) {
        swprintf(path, WIN32_FILE_PATH, L"%ls\\bin\\bash.exe", git);
        swprintf(icon, WIN32_FILE_PATH, L"%ls\\git-bash.exe", git);
        Win32ShellAdd("Git Bash", path, icon, "--login", "-i");
    }
    if (GetSystemDirectoryW(system, MAX_PATH)) {
        swprintf(path, WIN32_FILE_PATH, L"%ls\\wsl.exe", system);
        Win32ShellAddDistros(path);
    }
}

/* The shell as a command line. The quotes are those that ConfigShell takes. */
static void
Win32ShellCommand(const win32_shell *s, char *out, int cap)
{
    int n = 0;

    out[0] = 0;
    for (int i = 0; s->argv[i] && n < cap; i++) {
        const char *quote = strpbrk(s->argv[i], " \t") ? "\"" : "";

        n += stbsp_snprintf(out + n, cap - n, "%s%s%s%s", i ? " " : "", quote, s->argv[i], quote);
    }
}

static bool
Win32ShellRuns(const win32_shell *s, const char *program, const char *const *argv)
{
    int i = 1;

    if (lstrcmpiA(s->about.program, program)) {
        return false;
    }
    while (s->argv[i] && argv[i] && !strcmp(s->argv[i], argv[i])) {
        i++;
    }
    return !s->argv[i] && !argv[i];
}

static const char *const *
PlatformShellArgv(int at)
{
    return at >= 0 && at < win32_shells_len ? win32_shells[at].argv : NULL;
}

/* What a command line starts, and what to call it. */
static void
PlatformShellAbout(const char *const *argv, tab_shell *out)
{
    static const char *const none[] = { NULL, NULL };
    WCHAR name[WIN32_FILE_PATH], path[WIN32_FILE_PATH];
    char comspec[SPAWN_PATH_MAX] = "cmd.exe";
    const char *first, *base;
    DWORD n;
    str s;

    memset(out, 0, sizeof *out);
    if (!argv || !argv[0]) {
        PlatformEnvGet("COMSPEC", comspec, sizeof comspec, &s);
        argv = none;
        first = comspec;
    } else {
        first = argv[0];
    }
    n = Win32Utf8To16(first, name, WIN32_FILE_PATH) ? SearchPathW(NULL, name, L".exe", WIN32_FILE_PATH, path, NULL) : 0;
    if (!n || n >= WIN32_FILE_PATH || !Win32Utf16To8(path, -1, out->program, sizeof out->program)) {
        stbsp_snprintf(out->program, sizeof out->program, "%s", first);
    }
    if (!win32_shells_len) {
        Win32ShellsFind();
    }
    for (int i = 0; i < win32_shells_len; i++) {
        if (Win32ShellRuns(&win32_shells[i], out->program, argv)) {
            *out = win32_shells[i].about;
            return;
        }
    }
    memcpy(out->icon, out->program, sizeof out->icon);
    base = out->program;
    for (const char *c = base; *c; c++) {
        base = *c == '\\' || *c == '/' ? c + 1 : base;
    }
    stbsp_snprintf(out->name, sizeof out->name, "%.*s", (int)sizeof out->name - 1, base);
    n = (DWORD)strlen(out->name);
    if (n > 4 && !lstrcmpiA(out->name + n - 4, ".exe")) {
        out->name[n - 4] = 0;
    }
}
