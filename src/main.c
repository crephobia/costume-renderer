#include "settings.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <shellapi.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

static RenderSkin *render_skin;
static const char *fighter, *out_folder;
static char poses[1024];
static char **skins;
static int skin_count, next_skin, failures;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static size_t get_folder_length(const char *path)
{
    size_t length = strlen(path);
    while (length && path[length - 1] != '/' && path[length - 1] != '\\') length--;
    return length;
}

static void get_output_name(const char *skin, char *out, size_t size)
{
    size_t folder = get_folder_length(skin);
    const char *name = skin + folder, *dot = strrchr(name, '.');
    int length = dot ? (int)(dot - name) : (int)strlen(name);
    if (out_folder) {
        snprintf(out, size, "%s/%.*s", out_folder, length, name);
    } else {
        snprintf(out, size, "%.*s%.*s", (int)folder, skin, length, name);
    }
}

static void *work(void *unused)
{
    (void)unused;
    for (;;) {
        pthread_mutex_lock(&lock);
        int i = next_skin++;
        pthread_mutex_unlock(&lock);
        if (i >= skin_count) return 0;
        char out[1024];
        get_output_name(skins[i], out, sizeof out);
        const char *problem = render_skin(skins[i], poses, fighter, out, &settings);
        pthread_mutex_lock(&lock);
        if (problem) failures++;
        printf("%s: %s\n", skins[i] + get_folder_length(skins[i]), problem ? problem : "done");
        fflush(stdout);
        pthread_mutex_unlock(&lock);
    }
}

#ifdef _WIN32
static char *to_utf8(const wchar_t *text)
{
    int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, 0, 0, 0, 0);
    char *out = malloc(size);
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out, size, 0, 0);
    return out;
}

static char **get_arguments(int *count)
{
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), count);
    char **arguments = calloc(*count, sizeof *arguments);
    for (int i = 0; i < *count; i++) arguments[i] = to_utf8(wide[i]);
    return arguments;
}

static void make_folder(const char *path)
{
    wchar_t wide[1024];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1024);
    CreateDirectoryW(wide, 0);
}

static void find_program(char *path, int size)
{
    wchar_t wide[1024];
    GetModuleFileNameW(0, wide, 1024);
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, path, size, 0, 0);
}

static int count_cores(void)
{
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwNumberOfProcessors;
}

// a window opened just for this would close before anyone could read it
static void wait_if_own_window(void)
{
    DWORD process;
    STARTUPINFOW start;
    GetStartupInfoW(&start);
    int is_hidden = !GetConsoleWindow() || (start.dwFlags & STARTF_USESHOWWINDOW && start.wShowWindow == SW_HIDE);
    if (is_hidden || !_isatty(0) || !_isatty(1) || GetConsoleProcessList(&process, 1) != 1) return;
    puts("press enter to close");
    getchar();
}
#else
static void make_folder(const char *path) { mkdir(path, 0777); }

static void find_program(char *path, int size)
{
    ssize_t length = readlink("/proc/self/exe", path, size - 1);
    path[length > 0 ? length : 0] = 0;
}

static int count_cores(void) { return sysconf(_SC_NPROCESSORS_ONLN); }
static void wait_if_own_window(void) {}
#endif

static FILE *open_settings(const char *path)
{
#ifdef _WIN32
    wchar_t wide[1024];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1024);
    return _wfopen(wide, L"r");
#else
    return fopen(path, "r");
#endif
}

static void make_folders(const char *path)
{
    char part[1024];
    for (size_t i = 1; i <= strlen(path) && i < sizeof part; i++) {
        if (path[i] && path[i] != '/' && path[i] != '\\') continue;
        snprintf(part, sizeof part, "%.*s", (int)i, path);
        make_folder(part);
    }
}

static int run(int argc, char **argv)
{
    char program[900];
    find_program(program, sizeof program);
    snprintf(poses, sizeof poses, "%.*sposes", (int)get_folder_length(program), program);
    char path[1024];
    snprintf(path, sizeof path, "%.*ssettings.txt", (int)get_folder_length(program), program);
    FILE *file = open_settings(path);
    if (file) read_settings(file), fclose(file);

    skins = calloc(argc, sizeof *skins);
    for (int i = 1; i < argc; i++) {
        int has_value = i + 1 < argc;
        if (!strcmp(argv[i], "-o") && has_value) {
            out_folder = argv[++i];
        } else if (!strcmp(argv[i], "-f") && has_value) {
            fighter = argv[++i];
        } else if (!strcmp(argv[i], "-p") && has_value) {
            snprintf(poses, sizeof poses, "%s", argv[++i]);
        } else if (!strcmp(argv[i], "-large")) {
            settings.size = LARGE;
        } else if (!strcmp(argv[i], "-hd")) {
            settings.size = HD;
        } else if (!strcmp(argv[i], "-tuned")) {
            settings.tuned = 1;
        } else if (!strcmp(argv[i], "-csp")) {
            settings.only_csp = 1;
        } else if (!strcmp(argv[i], "-norim")) {
            settings.rim_light = 0;
        } else if (argv[i][0] == '-') {
            const char *problem = change_setting(argv[i] + 1, has_value ? argv[i + 1] : "");
            if (problem) return printf("%s %s\n", argv[i], problem), 2;
            i++;
        } else {
            skins[skin_count++] = argv[i];
        }
    }
    if (!skin_count) {
        puts("usage: render [-large | -hd] [-csp] [-tuned] [-norim] [-o folder] [-f fighter] [-p poses] skin.pac ...");
        puts("anything in settings.txt works too, like -shine 0.5");
        return 2;
    }

    if (out_folder) make_folders(out_folder);

    __builtin_cpu_init();
    int modern = __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
    render_skin = modern ? render_skin_avx2 : render_skin_sse2;
    modern ? prepare_avx2() : prepare_sse2();

    enum { MAX_THREADS = 16 };
    pthread_t threads[MAX_THREADS];
    int count = count_cores();
    if (count > skin_count) count = skin_count;
    if (count > MAX_THREADS) count = MAX_THREADS;
    // hd takes a few hundred megabytes for each skin
    if (settings.size == HD && count > 4) count = 4;
    for (int i = 0; i < count; i++) pthread_create(&threads[i], 0, work, 0);
    for (int i = 0; i < count; i++) pthread_join(threads[i], 0);
    return failures != 0;
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    argv = get_arguments(&argc);
#endif
    int code = run(argc, argv);
    wait_if_own_window();
    return code;
}
