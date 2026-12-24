/*
 * restart_shellui.c - research: end SceShellUI (NPXS40087); the system starts
 * it again. Aborts unless there is exactly one ShellUI.
 * Log: /data/rec_inject.log. GPL-3.0-or-later.
 */
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <ps5/kernel.h>


int sceKernelGetAppInfo(int pid, void *info);

static void say(const char *fmt, ...)
{
    FILE *f = fopen("/data/rec_inject.log", "a");
    if (!f)
        return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static int has_lib(pid_t pid, const char *name)
{
    uint32_t h = 0;
    return kernel_dynlib_handle(pid, name, &h) == 0 && h;
}

int main(void)
{
    pid_t target = -1;
    int n = 0;
    intptr_t p = 0;
    kernel_copyout(KERNEL_ADDRESS_ALLPROC, &p, sizeof p);
    for (int guard = 0; p && guard < 4000; ++guard) {
        int pid = 0;
        intptr_t next = 0;
        if (kernel_copyout(p + KERNEL_OFFSET_PROC_P_PID, &pid, sizeof pid) ||
            kernel_copyout(p, &next, sizeof next))
            break;
        p = next;
        if (pid <= 0 || pid == getpid() || !has_lib(pid, "libmonosgen-2.0.sprx") ||
            !has_lib(pid, "app.exe.sprx"))
            continue;
        unsigned char info[0x80];
        memset(info, 0, sizeof info);
        if (sceKernelGetAppInfo(pid, info) == 0 && memcmp(info + 16, "NPXS40087", 10) == 0) {
            target = pid;
            ++n;
        }
    }
    if (n != 1) {
        say("found %d ShellUI: abort", n);
        return 1;
    }
    say("pid %d: kill -> %d", target, kill(target, SIGKILL));
    return 0;
}
