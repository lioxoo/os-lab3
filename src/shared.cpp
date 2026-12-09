#include "shared.h"
#include <cstring>
#include <cstdio>

static const uint32_t MAGIC = 0x4C414233; /* "LAB3" */

#ifdef _WIN32
#include <windows.h>

static HANDLE g_mutex = NULL;
static HANDLE g_mapping = NULL;
static SharedData *g_data = NULL;

bool shared_open(const char *name) {
    (void)name;
    g_mutex = CreateMutexA(NULL, FALSE, "Local\\lab3_mutex");
    if (!g_mutex) return false;

    DWORD w = WaitForSingleObject(g_mutex, INFINITE);
    if (w != WAIT_OBJECT_0 && w != WAIT_ABANDONED) return false;

    g_mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE,
                                   0, sizeof(SharedData), "Local\\lab3_shm");
    if (!g_mapping) { ReleaseMutex(g_mutex); return false; }

    g_data = (SharedData *)MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS,
                                         0, 0, sizeof(SharedData));
    if (!g_data) { ReleaseMutex(g_mutex); return false; }

    if (g_data->magic != MAGIC) {
        memset(g_data, 0, sizeof *g_data);
        g_data->magic = MAGIC;
    }
    g_data->attached++;
    ReleaseMutex(g_mutex);
    return true;
}

void shared_close() {
    if (!g_data) return;
    DWORD w = WaitForSingleObject(g_mutex, INFINITE);
    if (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED) {
        g_data->attached--;
        ReleaseMutex(g_mutex);
    }
    UnmapViewOfFile(g_data);
    g_data = NULL;
    CloseHandle(g_mapping);
    CloseHandle(g_mutex);
    g_mapping = NULL;
    g_mutex = NULL;
}

void shared_lock()   { WaitForSingleObject(g_mutex, INFINITE); }
void shared_unlock() { ReleaseMutex(g_mutex); }
SharedData *shared_data() { return g_data; }

#else
#include <semaphore.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

static sem_t *g_sem = NULL;
static SharedData *g_data = NULL;
static char g_shm_name[64] = "";

bool shared_open(const char *name) {
    snprintf(g_shm_name, sizeof g_shm_name, "%s", name);

    g_sem = sem_open("/lab3_sem", O_CREAT, 0600, 1);
    if (g_sem == SEM_FAILED) return false;
    if (sem_wait(g_sem) != 0) return false;

    int fd = shm_open(name, O_CREAT | O_RDWR, 0600);
    if (fd < 0) { sem_post(g_sem); return false; }
    if (ftruncate(fd, sizeof(SharedData)) != 0) {
        close(fd); sem_post(g_sem); return false;
    }

    g_data = (SharedData *)mmap(NULL, sizeof(SharedData),
                                PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (g_data == MAP_FAILED) { g_data = NULL; sem_post(g_sem); return false; }

    if (g_data->magic != MAGIC) {
        memset(g_data, 0, sizeof *g_data);
        g_data->magic = MAGIC;
    }
    g_data->attached++;
    sem_post(g_sem);
    return true;
}

void shared_close() {
    if (!g_data) return;
    sem_wait(g_sem);
    g_data->attached--;
    if (g_data->attached == 0)
        shm_unlink(g_shm_name);
    sem_post(g_sem);
    munmap(g_data, sizeof(SharedData));
    g_data = NULL;
    sem_close(g_sem);
    g_sem = NULL;
    /* sem_unlink НЕ делаем: следующий процесс создал бы новый семафор */
}

void shared_lock()   { sem_wait(g_sem); }
void shared_unlock() { sem_post(g_sem); }
SharedData *shared_data() { return g_data; }

#endif
