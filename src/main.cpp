#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <atomic>
#include <thread>

#include "platform.h"
#include "shared.h"
#include "proclaunch.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <pthread.h>
#endif

static std::atomic<bool> stop_flag{false};
static std::atomic<bool> cleaned{false};
static FILE *g_log = NULL;
static char g_self[512];
static pl_process g_child[2];
static int g_running[2] = {0, 0};

/* Вызывается ТОЛЬКО под замком! Сама замок не берёт. */
static void log_line(const char *fmt, ...) {
    char tb[64];
    now_string(tb, sizeof tb);
    fprintf(g_log, "%s pid=%lld ", tb, (long long)my_pid());
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fprintf(g_log, "\n");
    fflush(g_log);
}

/* ---- Режим копии ---- */
static int run_copy(int which) {
    if (!shared_open("/lab3_shm")) return 1;
    g_log = fopen("lab3.log", "a");
    if (!g_log) { shared_close(); return 1; }

    shared_lock();
    log_line("start (copy %d)", which);
    if (which == 1) {
        shared_data()->counter += 10;
        log_line("exit (copy 1)");
        shared_unlock();
    } else {
        shared_data()->counter *= 2;
        shared_unlock();          /* замок НЕ держим во время паузы! */
        sleep_ms(2000);
        shared_lock();
        shared_data()->counter /= 2;
        log_line("exit (copy 2)");
        shared_unlock();
    }
    fclose(g_log);
    shared_close();
    return 0;
}

/* ---- Поток таймера ---- */
static void timer_thread() {
    int64_t next_tick   = mono_ms() + 300;
    int64_t next_log    = mono_ms() + 1000;
    int64_t next_copies = mono_ms() + 3000;

    while (!stop_flag) {
        int64_t left = next_tick - mono_ms();
        if (left > 0) { sleep_ms((int)(left < 50 ? left : 50)); continue; }
        next_tick += 300;                       /* от расписания! */

        int64_t now = mono_ms();
        shared_lock();
        SharedData *d = shared_data();
        d->counter += 1;

        if (d->leader_pid == my_pid()) {
            d->leader_beat = now;
        } else if (d->leader_pid == 0 || now - d->leader_beat > 1000) {
            d->leader_pid = my_pid();
            d->leader_beat = now;
            log_line("became the leader");
        }
        bool leader = (d->leader_pid == my_pid());

        /* забираем завершившиеся копии, чтобы не было зомби */
        for (int i = 0; i < 2; i++) {
            if (g_running[i]) {
                int code;
                if (pl_poll(&g_child[i], &code) == 1) g_running[i] = 0;
            }
        }

        if (leader) {
            if (now >= next_log) {
                next_log += 1000;
                if (next_log <= now) next_log = now + 1000;
                log_line("counter=%lld", (long long)d->counter);
            }
            if (now >= next_copies) {
                next_copies += 3000;
                if (next_copies <= now) next_copies = now + 3000;
                for (int i = 0; i < 2; i++) {
                    if (g_running[i]) {
                        int code;
                        if (pl_poll(&g_child[i], &code) == 0) {
                            log_line("copy %d (pid %ld) is still running, not started",
                                     i + 1, g_child[i].pid);
                            continue;
                        }
                        g_running[i] = 0;
                    }
                    const char *args[] = { g_self, i == 0 ? "--copy1" : "--copy2", NULL };
                    g_running[i] = (pl_start(args, &g_child[i]) == 0);
                }
            }
        }
        shared_unlock();
    }
}

/* ---- Ctrl+C ---- */
#ifdef _WIN32
static BOOL WINAPI ctrl_handler(DWORD) {
    stop_flag = true;
    CloseHandle(GetStdHandle(STD_INPUT_HANDLE));  /* fgets вернёт NULL */
    for (int i = 0; i < 50 && !cleaned; i++) Sleep(100);
    return TRUE;
}
#else
static void on_sigint(int) { stop_flag = true; }
#endif

int main(int argc, char **argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    if (argc >= 2 && strcmp(argv[1], "--copy1") == 0) return run_copy(1);
    if (argc >= 2 && strcmp(argv[1], "--copy2") == 0) return run_copy(2);

    if (!self_path(g_self, sizeof g_self)) { fprintf(stderr, "no self path\n"); return 1; }
    if (!shared_open("/lab3_shm"))        { fprintf(stderr, "no shared mem\n"); return 1; }

    g_log = fopen("lab3.log", "a");
    if (!g_log) { shared_close(); return 1; }

    shared_lock();
    log_line("start");
    shared_unlock();

#ifdef _WIN32
    SetConsoleCtrlHandler(ctrl_handler, TRUE);
    std::thread timer(timer_thread);
#else
    sigset_t set, old;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    pthread_sigmask(SIG_BLOCK, &set, &old);
    std::thread timer(timer_thread);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    struct sigaction sa = {};
    sa.sa_handler = on_sigint;      /* без SA_RESTART: fgets прервётся */
    sigaction(SIGINT, &sa, NULL);
#endif

    printf("Enter number to set counter, 'q' to quit\n");
    char line[256];
    while (!stop_flag && fgets(line, sizeof line, stdin)) {
        if (line[0] == 'q') break;
        char *end;
        long long v = strtoll(line, &end, 10);
        if (end != line) {
            shared_lock();
            shared_data()->counter = v;
            log_line("counter set to %lld", v);
            shared_unlock();
        }
    }

    /* ---- уборка при выходе ---- */
    stop_flag = true;
    timer.join();

    shared_lock();
    if (shared_data()->leader_pid == my_pid())
        shared_data()->leader_pid = 0;      /* освобождаем место ведущего */
    log_line("exit");
    shared_unlock();

    for (int i = 0; i < 2; i++) {
        if (g_running[i]) { int code; pl_wait(&g_child[i], &code); g_running[i] = 0; }
    }

    fclose(g_log);
    shared_close();
    cleaned = true;
    return 0;
}
