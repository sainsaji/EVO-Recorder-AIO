/*
 * shellui_agent.c - EVO Recorder AIO's agent inside SceShellUI: the PS5 Create menu's
 * "Start Recording" records with EVO's recorder (rec_helper.c).
 *
 * rec_helper.c runs this ELF inside the SceShellUI process with elfldr's
 * elfldr_exec(): main() runs on a hijacked ShellUI thread, so it only starts
 * the agent thread and leaves through payload_exit(0) (a plain return from
 * main tears down the payload runtime, and a thread that keeps running then
 * crashes ShellUI).
 *
 * The agent thread attaches to Mono and detours
 *   ReactNative.Modules.ShellUI.CaptureMenu.CaptureMenuModule
 *     ::StartVideoRecording(IPromise) / ::StopVideoRecording(IPromise)
 * which the Create menu (React Native app rnps-capture-menu, NPXS40024) calls.
 * While EVO mode is on (rec_helper removes SONY_FLAG) and rec_helper answers,
 * a press queues a TOGGLE for the worker thread and resolves the promise at
 * once; otherwise Sony's original runs. Each toggle ends in a system
 * notification. docs/console/shellui-create-menu.md.
 *
 * ShellUI's sandbox hides /data: everything the agent writes is in /user/temp.
 *   evo_agent.log    log
 *   evo_agent_hooks.<pid>  "<target> <trampoline>" per detour, so a newer
 *                    agent re-points the jump instead of hooking twice
 *   evo_agent_state.<pid>  "<pid> <version> <ok|fail>", read by rec_helper
 * Files are per process in case a firmware runs more than one ShellUI; a
 * trampoline address is only valid in the process that made it.
 *
 * Detour approach as in etaHEN's shellui (GPL-3.0-or-later); notification
 * struct from elfldr (GPL-3.0-or-later); HDE64 by Vyacheslav Patkov.
 * 13.60: the method names are resolved by name at run time; a prologue the
 * detour cannot move (relative branch, RIP-relative operand) is refused.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <ps5/kernel.h>

#include "hde64/hde64.h"

void payload_exit(int code);

#define AGENT_VERSION 22   /* rec_helper.c SHELLUI_AGENT_VERSION */
#ifndef LOG_PATH
#define LOG_PATH      "/user/temp/evo_agent.log"
#endif
#define REG_PATH      "/user/temp/evo_agent_hooks.%d"   /* per ShellUI process */
#define REG_PATH_V5   "/user/temp/evo_agent_hooks"      /* v5 had one ShellUI only */
#define STATE_PATH    "/user/temp/evo_agent_state.%d"
#define SONY_FLAG     "/user/temp/evo_createmenu_sony"
#define SELFTEST_FLAG "/user/temp/evo_agent_selftest"
#define REC_PORT      9787
#define HOOK_LEN      14
#define LOG_MAX       (256 * 1024)

/* ---------- log + notification ---------- */

static void mark(const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line - 1, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if (n > (int)sizeof line - 2)
        n = sizeof line - 2;
    line[n++] = '\n';
    /* several ShellUI processes share this log: prefix the pid */
    char pre[16];
    int pn = snprintf(pre, sizeof pre, "[%d] ", getpid());
    struct stat st;
    int flags = O_WRONLY | O_CREAT | O_APPEND;
    if (stat(LOG_PATH, &st) == 0 && st.st_size > LOG_MAX)
        flags = O_WRONLY | O_CREAT | O_TRUNC;
    int fd = open(LOG_PATH, flags, 0666);
    if (fd >= 0) {
        write(fd, pre, pn);
        write(fd, line, n);
        close(fd);
    }
}

typedef struct notify_request {
    char useless1[45];
    char message[3075];
} notify_request_t;

int sceKernelSendNotificationRequest(int, notify_request_t *, size_t, int);

static void toast(const char *fmt, ...)
{
    notify_request_t req;
    memset(&req, 0, sizeof req);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(req.message, sizeof req.message, fmt, ap);
    va_end(ap);
    sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
}

static int file_exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

/* ---------- rec_helper client ---------- */

/* One request, one reply line. Loopback only; every wait is bounded. */
static int rec_request(const char *req, char *reply, size_t cap, int timeout_ms)
{
    reply[0] = 0;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(REC_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int rc = connect(fd, (struct sockaddr *)&a, sizeof a); /* connect-ok: loopback, non-blocking + poll */
    struct pollfd p = {fd, POLLOUT, 0};
    if (rc != 0 && errno == EINPROGRESS)
        rc = poll(&p, 1, 300) == 1 ? 0 : -1;
    int soerr = 0;
    socklen_t sl = sizeof soerr;
    getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
    if (rc != 0 || soerr) {
        close(fd);
        return -1;
    }
    char line[256];
    int n = snprintf(line, sizeof line, "%s\n", req);
    send(fd, line, n, 0);
    size_t got = 0;
    p.events = POLLIN;
    while (got + 1 < cap && poll(&p, 1, timeout_ms) == 1) {
        ssize_t r = recv(fd, reply + got, cap - 1 - got, 0);
        if (r <= 0)
            break;
        got += r;
        reply[got] = 0;
        if (memchr(reply, '\n', got))
            break;
    }
    close(fd);
    char *nl = strpbrk(reply, "\r\n");
    if (nl)
        *nl = 0;
    return got ? 0 : -1;
}

/* ---------- toggle worker ---------- */

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static int g_toggles;

static void request_toggle(void)
{
    pthread_mutex_lock(&g_mu);
    g_toggles++;
    pthread_cond_signal(&g_cv);
    pthread_mutex_unlock(&g_mu);
}

static void do_toggle(void)
{
    char r[256];
    if (rec_request("TOGGLE", r, sizeof r, 20000)) {
        mark("toggle: rec_helper not answering");
        toast("EVO Recorder AIO is not running. Send it to the console again.");
        return;
    }
    mark("toggle -> '%s'", r);
    if (strncmp(r, "STARTED", 7) == 0) {
        char name[96] = "", res[16] = "", note[16] = "";
        int gb = 0;
        sscanf(r, "STARTED %95s %15s %d %15s", name, res, &gb, note);
        if (strcmp(note, "nousb") == 0)
            toast("EVO Recorder AIO: started, %s, up to %d GB an hour.\nNo USB drive found: saving to the console.",
                  res, gb);
        else
            toast("EVO Recorder AIO: started, %s, up to %d GB an hour.\nCreate > Stop Recording to stop.", res, gb);
    } else if (strncmp(r, "STOPPED", 7) == 0) {
        char name[96] = "", dir[192] = "";
        int frames = 0, mb = 0;
        double secs = 0;
        sscanf(r, "STOPPED %95s %d %lf %d %191s", name, &frames, &secs, &mb, dir);
        int s = (int)(secs + 0.5);
        toast("EVO Recorder AIO: saved %d:%02d, %d MB.\n%s", s / 60, s % 60, mb, dir);
    } else {
        toast("EVO Recorder AIO: %s", strncmp(r, "ERR ", 4) == 0 ? r + 4 : r);
    }
}

static void *worker(void *arg)
{
    (void)arg;
    if (file_exists(SELFTEST_FLAG)) {
        unlink(SELFTEST_FLAG);
        mark("selftest: toggle, 8 s, toggle");
        do_toggle();
        sleep(8);
        do_toggle();
    }
    for (;;) {
        pthread_mutex_lock(&g_mu);
        while (g_toggles == 0)
            pthread_cond_wait(&g_cv, &g_mu);
        g_toggles = 0;
        pthread_mutex_unlock(&g_mu);
        do_toggle();
    }
    return NULL;
}

/* ---------- Mono ---------- */

typedef void MonoObject;
static void *(*m_root)(void);
static void *(*m_attach)(void *);
static void *(*m_asm_open)(void *, const char *);
static void *(*m_asm_image)(void *);
static void *(*m_class)(void *, const char *, const char *);
static void *(*m_method)(void *, const char *, int);
static void *(*m_compile)(void *);
static void *(*m_obj_class)(MonoObject *);
static void *(*m_parent)(void *);
static void *(*m_invoke)(void *, void *, void **, MonoObject **);
static const char *(*m_class_name)(void *);
static void *(*m_field)(void *, const char *);
static uint32_t (*m_field_offset)(void *);
struct mstr;
static struct mstr *(*m_str16)(void *, const uint16_t *, int32_t);
static MonoObject *(*m_to_string)(MonoObject *, MonoObject **);
static MonoObject *(*m_str_new)(void *, const char *);
static uint32_t (*m_gch_new)(MonoObject *, int);
static MonoObject *(*m_gch_target)(uint32_t);

static int bind_mono(void)
{
    uint32_t h = 0;
    if (kernel_dynlib_handle(-1, "libmonosgen-2.0.sprx", &h) || !h)
        return -1;
#define B(var, name)                                   \
    var = (void *)kernel_dynlib_dlsym(-1, h, name);    \
    if (!var) {                                        \
        mark("missing %s", name);                      \
        return -1;                                     \
    }
    B(m_root, "mono_get_root_domain");
    B(m_attach, "mono_thread_attach");
    B(m_asm_open, "mono_domain_assembly_open");
    B(m_asm_image, "mono_assembly_get_image");
    B(m_class, "mono_class_from_name");
    B(m_method, "mono_class_get_method_from_name");
    B(m_compile, "mono_compile_method");
    B(m_obj_class, "mono_object_get_class");
    B(m_parent, "mono_class_get_parent");
    B(m_invoke, "mono_runtime_invoke");
    B(m_class_name, "mono_class_get_name");
    B(m_field, "mono_class_get_field_from_name");
    B(m_field_offset, "mono_field_get_offset");
    B(m_str16, "mono_string_new_utf16");
    B(m_to_string, "mono_object_to_string");
    B(m_str_new, "mono_string_new");
    B(m_gch_new, "mono_gchandle_new");
    B(m_gch_target, "mono_gchandle_get_target");
#undef B
    return 0;
}

static uintptr_t method_code(const char *dll, const char *ns, const char *cls, const char *name,
                             int argc)
{
    char path[160];
    snprintf(path, sizeof path, "/system_ex/common_ex/lib/%s", dll);
    void *a = m_asm_open(m_root(), path);
    void *img = a ? m_asm_image(a) : NULL;
    void *c = img ? m_class(img, ns, cls) : NULL;
    void *m = c ? m_method(c, name, argc) : NULL;
    void *code = m ? m_compile(m) : NULL;
    mark("method %s::%s/%d -> %p", cls, name, argc, code);
    return (uintptr_t)code;
}

/* IPromise.Resolve(null) on the concrete promise object. */
static void resolve_promise(MonoObject *promise)
{
    if (!promise)
        return;
    void *m = NULL;
    for (void *c = m_obj_class(promise); c && !m; c = m_parent(c)) {
        m = m_method(c, "Resolve", 1);
        if (!m)
            m = m_method(c, "ReactNative.Bridge.IPromise.Resolve", 1);
    }
    if (!m) {
        mark("resolve: no Resolve on %s", m_class_name(m_obj_class(promise)));
        return;
    }
    void *args[1] = {NULL};
    MonoObject *exc = NULL;
    m_invoke(m, promise, args, &exc);
    if (exc)
        mark("resolve: exception %p", exc);
}

/* ---------- detours ---------- */

static uint8_t *g_pool;
static size_t g_pool_used;

static uint8_t *pool_alloc(size_t n)
{
    if (!g_pool) {
        void *m = mmap(NULL, 0x4000, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
        /* like the target page in detour(): can fail once right after the injection */
        for (int i = 0; m == MAP_FAILED || kernel_mprotect(getpid(), (intptr_t)m, 0x4000,
                                                           PROT_READ | PROT_WRITE | PROT_EXEC);
             ++i) {
            if (m == MAP_FAILED || i == 20) {
                mark("no memory for trampolines");
                return NULL;
            }
            usleep(100000);
        }
        g_pool = m;
    }
    n = (n + 15) & ~(size_t)15;
    if (g_pool_used + n > 0x4000)
        return NULL;
    uint8_t *p = g_pool + g_pool_used;
    g_pool_used += n;
    return p;
}

static void put_jmp(uint8_t *at, uintptr_t dest)
{
    uint8_t j[HOOK_LEN] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(j + 6, &dest, 8);
    memcpy(at, j, HOOK_LEN);
}

/* This process's registry file. A trampoline is an address in this process
 * only: never take one from another ShellUI process's file. */
static const char *reg_path(void)
{
    static char p[64];
    snprintf(p, sizeof p, REG_PATH, getpid());
    return p;
}

static uintptr_t reg_find(const char *path, uintptr_t target)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    unsigned long t, tr, found = 0;
    while (fscanf(f, "%lx %lx", &t, &tr) == 2)
        if (t == target)
            found = tr;
    fclose(f);
    return found;
}

/* Only asked for a function that already carries our jump in this process.
 * v5's single file was written by the one ShellUI process it hooked, so it
 * can only match there. */
static uintptr_t reg_lookup(uintptr_t target)
{
    uintptr_t tr = reg_find(reg_path(), target);
    return tr ? tr : reg_find(REG_PATH_V5, target);
}

static void reg_add(uintptr_t target, uintptr_t tramp)
{
    FILE *f = fopen(reg_path(), "a");
    if (f) {
        fprintf(f, "%lx %lx\n", (unsigned long)target, (unsigned long)tramp);
        fclose(f);
    }
}

/* Detour target to dest. The trampoline that runs the original is stored in
 * *orig before the jump goes in (a press may come at once) and returned. */
static uintptr_t detour(const char *name, uintptr_t t, void *dest, void **orig)
{
    if (!t)
        return 0;
    uintptr_t page = t & ~(uintptr_t)0x3fff;
    size_t span = ((t + 64) - page + 0x3fff) & ~(size_t)0x3fff;
    /* seen failing once right after the injection, fine moments later */
    for (int i = 0; kernel_mprotect(getpid(), page, span, PROT_READ | PROT_WRITE | PROT_EXEC);
         ++i) {
        if (i == 20) {
            mark("%s: mprotect failed", name);
            return 0;
        }
        usleep(100000);
    }
    uint8_t *code = (uint8_t *)t;
    static const uint8_t jmp6[6] = {0xFF, 0x25, 0, 0, 0, 0};
    if (memcmp(code, jmp6, 6) == 0) {
        uintptr_t old;
        memcpy(&old, code + 6, 8);
        uintptr_t tramp = reg_lookup(t);
        if (!tramp) {
            /* research build's counting thunk: trampoline address at +24 */
            const uint8_t *th = (const uint8_t *)old;
            if (th[0] == 0xF0 && th[1] == 0x48 && th[2] == 0xFF && th[3] == 0x05)
                memcpy(&tramp, th + 24, 8);
        }
        if (!tramp) {
            mark("%s: hooked by someone else (-> %#lx): left alone", name, (unsigned long)old);
            return 0;
        }
        *orig = (void *)tramp;
        put_jmp(code, (uintptr_t)dest);
        reg_add(t, tramp);
        mark("%s: re-pointed (was %#lx)", name, (unsigned long)old);
        return tramp;
    }
    /* Build the trampoline: whole instructions moved as they are, except
     *   mov r64,[rip+d]   -> mov r64,imm64; mov r64,[r64]
     *   call rel32        -> push the original return address and jump, so the
     *                        callee returns into (and Mono unwinds through) the
     *                        original code; only as the last one moved
     * Anything else that depends on its address is refused. */
    uint8_t tb[96];
    unsigned len = 0, tn = 0;
    int ends = 0;
    while (len < HOOK_LEN) {
        const uint8_t *in = code + len;
        hde64s hs;
        unsigned l = hde64_disasm(in, &hs);
        int32_t d;
        if ((hs.flags & F_ERROR) || l == 0 || l > 15)
            goto refuse;
        if (in[0] == 0xE8 && l == 5 && len + l >= HOOK_LEN) {
            memcpy(&d, in + 1, 4);
            uint64_t ret = t + len + l, target = ret + (int64_t)d;
            tb[tn++] = 0x49; tb[tn++] = 0xBB;               /* mov r11, ret */
            memcpy(tb + tn, &ret, 8); tn += 8;
            tb[tn++] = 0x41; tb[tn++] = 0x53;               /* push r11 */
            put_jmp(tb + tn, target); tn += HOOK_LEN;
            ends = 1;
        } else if (l == 7 && in[0] == 0x48 && in[1] == 0x8B && (in[2] & 0xC7) == 0x05 &&
                   ((in[2] >> 3) & 6) != 4) {               /* not rsp/rbp */
            unsigned reg = (in[2] >> 3) & 7;
            memcpy(&d, in + 3, 4);
            uint64_t addr = t + len + l + (int64_t)d;
            tb[tn++] = 0x48; tb[tn++] = 0xB8 | reg;         /* mov reg, addr */
            memcpy(tb + tn, &addr, 8); tn += 8;
            tb[tn++] = 0x48; tb[tn++] = 0x8B; tb[tn++] = reg << 3 | reg;
        } else if ((hs.flags & F_RELATIVE) ||
                   ((hs.flags & F_MODRM) && hs.modrm_mod == 0 && hs.modrm_rm == 5)) {
            goto refuse;
        } else {
            memcpy(tb + tn, in, l);
            tn += l;
        }
        len += l;
        continue;
refuse:
        mark("%s: prologue not relocatable at +%u: refused", name, len);
        return 0;
    }
    if (!ends) {
        put_jmp(tb + tn, t + len);
        tn += HOOK_LEN;
    }
    uint8_t *tramp = pool_alloc(tn);
    if (!tramp)
        return 0;
    memcpy(tramp, tb, tn);
    *orig = tramp;
    put_jmp(code, (uintptr_t)dest);
    reg_add(t, (uintptr_t)tramp);
    mark("%s: hooked %#lx (%u bytes moved)", name, (unsigned long)t, len);
    return (uintptr_t)tramp;
}

/* ---------- the hooks ---------- */

static void (*orig_start)(MonoObject *, MonoObject *);
static void (*orig_stop)(MonoObject *, MonoObject *);

/* EVO takes the press when EVO mode is on and rec_helper answers. */
static int evo_takes_it(void)
{
    if (file_exists(SONY_FLAG))
        return 0;
    char r[64];
    return rec_request("PING", r, sizeof r, 300) == 0 && strncmp(r, "EVO-REC", 7) == 0;
}

static int evo_recording(void);

static void hook_start(MonoObject *self, MonoObject *promise)
{
    if (!evo_takes_it()) {
        mark("StartVideoRecording -> PS5");
        orig_start(self, promise);
        return;
    }
    mark("StartVideoRecording -> EVO");
    request_toggle();
    resolve_promise(promise);
}

static void hook_stop(MonoObject *self, MonoObject *promise)
{
    if (!evo_takes_it()) {
        mark("StopVideoRecording -> PS5");
        orig_stop(self, promise);
        return;
    }
    /* already ended by itself (disk full, mode change): a toggle would start one */
    int rec = evo_recording();
    mark("StopVideoRecording -> EVO%s", rec ? "" : " (not recording)");
    if (rec)
        request_toggle();
    resolve_promise(promise);
}

/* While EVO's recorder holds the capture service, ShellUI tells the menu
 * ExclusionState { bool VideoRecording = true } and the menu then refuses its
 * own Start/Stop Recording button, so a second press never reaches
 * hook_start/hook_stop. While EVO records, the menu is told false instead. */
static void (*orig_excl)(MonoObject *, MonoObject *);
static void (*orig_prohib)(MonoObject *, MonoObject *);

static uint8_t *bool_field(MonoObject *obj, const char *name)
{
    if (!obj)
        return NULL;
    void *f = m_field(m_obj_class(obj), name);
    return f ? (uint8_t *)obj + m_field_offset(f) : NULL;
}

static int evo_recording(void)
{
    char r[256];
    if (rec_request("STATUS", r, sizeof r, 300))
        return 0;
    if (strncmp(r, "QUIET", 5) == 0)
        return 2;    /* a test picture: the menu must not show it */
    return strncmp(r, "REC", 3) == 0 || strncmp(r, "STARTING", 8) == 0;
}

static void hook_excl(MonoObject *self, MonoObject *state)
{
    uint8_t *vr = bool_field(state, "VideoRecording");
    int v = vr ? *vr : -1;
    int cleared = 0;
    if (v == 1 && !file_exists(SONY_FLAG) && evo_recording()) {
        *vr = 0;
        cleared = 1;
    }
    mark("OnUpdateExclusionState VideoRecording=%d%s", v, cleared ? " -> 0 (EVO is recording)" : "");
    orig_excl(self, state);
}

static void hook_prohib(MonoObject *self, MonoObject *state)
{
    uint8_t *ss = bool_field(state, "Screenshot"), *vc = bool_field(state, "VideoClip");
    mark("OnUpdateProhibitionState Screenshot=%d VideoClip=%d", ss ? *ss : -1, vc ? *vc : -1);
    orig_prohib(self, state);
}

/* ---------- the record button on system screens ----------
 *
 * The menu's JS greys Start Recording unless its deeplink says "request":"game"
 * and ShellUI's GetRunningAppList has a focused app; on the home screen it gets
 * "system" and no focused app (docs/findings.md). While EVO takes the button,
 * both are rewritten on their way into the menu's JS, for that one opening. */

struct mstr { void *vt, *sync; int32_t len; uint16_t ch[]; };   /* MonoString */

/* Call logger, then jump to the original with every argument register intact: the
 * original returns (or throws) straight to its caller. keep: store the
 * logger's result in the saved copy of one argument, or nothing. */
#define THUNK(name, logger, keep)                                                      \
    __attribute__((used)) static void *orig_##name;                               \
    __attribute__((naked)) static void thunk_##name(void)                         \
    {                                                                             \
        __asm__("pushq %rbp\n movq %rsp,%rbp\n"                                   \
                "pushq %rax\n pushq %rdi\n pushq %rsi\n pushq %rdx\n"             \
                "pushq %rcx\n pushq %r8\n pushq %r9\n pushq %r10\n pushq %r11\n"  \
                "pushq %rbx\n"                                                    \
                "andq $-16,%rsp\n callq " #logger "\n" keep                       \
                "leaq -80(%rbp),%rsp\n"                                           \
                "popq %rbx\n popq %r11\n popq %r10\n popq %r9\n popq %r8\n"       \
                "popq %rcx\n popq %rdx\n popq %rsi\n popq %rdi\n popq %rax\n"     \
                "popq %rbp\n jmpq *orig_" #name "(%rip)\n");                      \
    }
static void *volatile g_menu_bridge;   /* the menu's bridge while its app list is awaited */
static volatile time_t g_menu_at;
static void *volatile g_open_bridge;   /* the menu's bridge while the menu is open */

#define FAKE_APP                                                                        \
    "[[{\"titleId\":\"NPXS40087\",\"userId\":-1,\"appType\":\"BigApp\",\"appId\":0,"        \
    "\"appCategoryType\":0,\"suspended\":false,\"appAttr\":{\"launchByDebugger\":false,"  \
    "\"launchByWorkspace\":false},\"isFocused\":true,\"isLowEnergyMode\":false}]]"

/* Index of ASCII pat in s, or -1. */
static int find16(const struct mstr *s, const char *pat)
{
    int n = (int)strlen(pat);
    for (int i = 0; i + n <= s->len; ++i) {
        int k = 0;
        while (k < n && s->ch[i + k] == (uint8_t)pat[k])
            ++k;
        if (k == n)
            return i;
    }
    return -1;
}

/* s with the text at index at (length lf) replaced by ASCII to; s if it fails. */
static struct mstr *splice16(struct mstr *s, int at, int lf, const char *to)
{
    uint16_t buf[2100];
    int lt = (int)strlen(to), tail = s->len - at - lf, n = at;
    if (at < 0 || tail < 0 || s->len - lf + lt > 2100)
        return s;
    memcpy(buf, s->ch, at * 2);
    for (int i = 0; i < lt; ++i)
        buf[n++] = (uint8_t)to[i];
    memcpy(buf + n, s->ch + at + lf, tail * 2);
    struct mstr *r = m_str16(m_root(), buf, n + tail);
    return r ? r : s;
}

#include "menu_settings.c"

/* ReactBridge.CallFunction(module, method, args): events into any RN app. */
__attribute__((used)) static struct mstr *on_event(void *self, struct mstr *mod, struct mstr *meth,
                                                   struct mstr *args)
{
    static const char from[] = "\\\"request\\\":\\\"system\\\"", to[] = "\\\"request\\\":\\\"game\\\"";
    static const char idle[] = "\"progress\": \"idle\"", busy[] = "\"progress\": \"recording\"";
    (void)mod;
    if (args && meth && self == g_open_bridge && meth->len == 12 && find16(meth, "receiveEvent") == 0)
        return on_view_event(args);
    if (!args || !meth || meth->len != 4 || meth->ch[0] != 'e' || args->len > 2000)
        return args;
    /* Sony's recorder is idle while EVO records: the menu then offers Start.
     * Told "recording", it shows its own Stop Recording. */
    if (find16(args, "\"onUpdateRecordingState\"") >= 0) {
        int at = find16(args, idle);
        if (at < 0 || file_exists(SONY_FLAG) || evo_recording() != 1)
            return args;
        return splice16(args, at, sizeof idle - 1, busy);
    }
    if (self == g_open_bridge && find16(args, "\"appStateDidChange\"") >= 0 &&
        find16(args, "\"inactive\"") >= 0) {
        g_open_bridge = NULL;
        g_set.list = g_set.button = 0;
        mark("menu closed");
        return args;
    }
    if (find16(args, "urlVshNMApplicationLinkingPS") < 0 ||
        find16(args, "pscapturemenu:main?userId") < 0)
        return args;
    g_menu_bridge = NULL;
    g_open_bridge = self;
    int at = find16(args, from);
    if (at < 0 || !evo_takes_it()) {
        mark("menu opened: %s", at < 0 ? "in an app" : "system screen, left to the PS5");
        return args;
    }
    struct mstr *r = splice16(args, at, sizeof from - 1, to);
    if (r == args)
        return args;
    g_menu_at = time(NULL);
    g_menu_bridge = self;
    mark("menu opened: system screen, record button on");
    return r;
}

/* ReactBridge.InvokeCallback(id, args): the first app list after that event. */
__attribute__((used)) static struct mstr *on_reply(void *self, int id, struct mstr *args)
{
    (void)id;
    if (!g_menu_bridge || self != g_menu_bridge || !args)
        return args;
    if (time(NULL) - g_menu_at > 5) {
        g_menu_bridge = NULL;
        return args;
    }
    char c[5] = "";
    int n = 0;
    for (int i = 0; i < args->len && n < 5; ++i)
        if (args->ch[i] > ' ') {
            if (n < 4)
                c[n] = (char)args->ch[i];
            ++n;
        }
    int empty = n == 4 && memcmp(c, "[[]]", 4) == 0;
    if (!empty && (find16(args, "\"isFocused\"") < 0 || find16(args, "\"appCategoryType\"") < 0))
        return args;
    g_menu_bridge = NULL;
    uint16_t buf[sizeof FAKE_APP];
    for (unsigned i = 0; i < sizeof FAKE_APP - 1; ++i)
        buf[i] = FAKE_APP[i];
    struct mstr *r = m_str16(m_root(), buf, sizeof FAKE_APP - 1);
    mark("menu app list (%s) -> home screen entry", empty ? "empty" : "apps in the background");
    return r ? r : args;
}

THUNK(callfn, on_event, "movq %rax,-40(%rbp)\n")    /* rcx */
THUNK(callback, on_reply, "movq %rax,-32(%rbp)\n")  /* rdx */

/* CaptureMenuModule.IsManualVideoRecording(promise): every opening asks, so it
 * is where the module object is picked up; Sony's answer stands. */
static void (*orig_manual)(MonoObject *, MonoObject *);
static volatile uint32_t g_module;     /* GC handle of the CaptureMenuModule */

static void hook_manual(MonoObject *self, MonoObject *promise)
{
    settings_thread();
    if (!g_module || m_gch_target(g_module) != self)
        g_module = m_gch_new(self, 0);
    orig_manual(self, promise);
}

/* The menu needs the recording state repeated: it resets itself while loading,
 * and without an app running the PS5 sends the state only once. Send it every
 * second while the menu is open and EVO records, and once more when it ends. */
static int replaced(void)
{
    char path[64];
    int pid = 0, v = 0;
    snprintf(path, sizeof path, STATE_PATH, getpid());
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    int n = fscanf(f, "%d %d", &pid, &v);
    fclose(f);
    return n == 2 && v > AGENT_VERSION;
}

#include "menu_pad.c"

static void *state_thread(void *arg)
{
    (void)arg;
    m_attach(m_root());
    void *as = m_asm_open(m_root(), "/system_ex/common_ex/lib/Newtonsoft.Json.PlayStation.dll");
    void *jo = as ? m_class(m_asm_image(as), "Newtonsoft.Json.Linq", "JObject") : NULL;
    void *parse = jo ? m_method(jo, "Parse", 1) : NULL, *send = NULL;
    mark("state repeater: %s", parse ? "ready" : "no JObject.Parse");
    int told = 0;
    while (parse) {
        usleep(told ? 1000000 : 300000);
        if (!g_open_bridge || !g_module) {
            told = 0;
            continue;
        }
        if (replaced())
            break;   /* a newer agent has the hooks: two repeaters would disagree */
        char st[256], js[200];
        double secs = 0;
        int rec = !file_exists(SONY_FLAG) && rec_request("STATUS", st, sizeof st, 300) == 0 &&
                  sscanf(st, "REC %lf", &secs) == 1;   /* not STARTING: no resolution yet */
        if (!rec && !told)
            continue;
        MonoObject *exc = NULL, *mod = m_gch_target(g_module);
        if (mod && !send)
            send = m_method(m_obj_class(mod), "EventDispatch", 2);
        if (!mod || !send)
            continue;
        /* milliseconds; with 0 the menu greys Stop Recording */
        snprintf(js, sizeof js,
                 "{\"activeFiles\":0,\"elapsedTime\":%d,\"recordedDuration\":%d,\"progress\":\"%s\"}",
                 (int)(secs * 1000), (int)(secs * 1000), rec ? "recording" : "idle");
        void *a[1] = {m_str_new(m_root(), js)};
        MonoObject *data = m_invoke(parse, NULL, a, &exc);
        void *e[2] = {m_str_new(m_root(), "onUpdateRecordingState"), data};
        if (!exc && data)
            m_invoke(send, mod, e, &exc);
        if (exc)
            mark("state repeater: exception");
        else if (rec != told)
            mark("menu told: %s", rec ? "recording" : "idle");
        told = rec;
    }
    return NULL;
}

/* ReactTextShadowNode.SetTextObjectToTranslate(JObject): a label. After the
 * menu's Start and Stop labels goes our name (one line only); the PS5's own text stays,
 * in the system language. */
__attribute__((used)) static MonoObject *on_label(void *self, MonoObject *obj)
{
    (void)self;
    if (!g_open_bridge || !obj)
        return obj;
    MonoObject *exc = NULL;
    struct mstr *t = (struct mstr *)m_to_string(obj, &exc);
    if (exc || !t || t->len > 300)
        return obj;
    int stop = find16(t, "\"msgid_stop_recording\"") >= 0;
    if ((!stop && find16(t, "\"msgid_record_video\"") < 0) || find16(t, "textValue") >= 0)
        return obj;
    char line[64] = "EVO Recorder AIO", orig[304], prefix[96] = "", json[900], r[256], res[16];
    for (int i = 0; i < t->len; ++i)
        orig[i] = (char)t->ch[i];
    orig[t->len] = 0;
    const char *p = strstr(orig, "\"prefix\": \"");
    if (!p || sscanf(p, "\"prefix\": \"%95[^\"]", prefix) != 1 || !evo_takes_it())
        return obj;
    /* "REC <secs> <bytes> <frames> <res> <name>" */
    if (stop && rec_request("STATUS", r, sizeof r, 300) == 0 &&
        sscanf(r, "REC %*s %*s %*s %15s", res) == 1)
        snprintf(line, sizeof line, "EVO Recorder AIO  \\u00b7  %s 60 fps", res);
    snprintf(json, sizeof json,
             "{\"prefix\":\"%s\",\"textValue\":\"%%0%%%%1%%\",\"values\":{\"0\":%s,"
             "\"1\":{\"textValue\":\"  \\u00b7  %s\",\"prefix\":\"%s\"}}}",
             prefix, orig, line, prefix);
    void *parse = m_method(m_obj_class(obj), "Parse", 1);
    void *a[1] = {m_str_new(m_root(), json)};
    MonoObject *n = parse ? m_invoke(parse, NULL, a, &exc) : NULL;
    if (exc || !n) {
        mark("label: Parse failed");
        return obj;
    }
    mark("label: %s", line);
    return n;
}
THUNK(label, on_label, "movq %rax,-24(%rbp)\n")      /* rsi */

static void write_state(int ok)
{
    char path[64];
    snprintf(path, sizeof path, STATE_PATH, getpid());
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "%d %d %s\n", getpid(), AGENT_VERSION, ok ? "ok" : "fail");
        fclose(f);
    }
}

static void *agent_thread(void *arg)
{
    (void)arg;
    mark("agent v%d in pid %d", AGENT_VERSION, getpid());
    if (bind_mono()) {
        mark("mono bind failed");
        write_state(0);
        return NULL;
    }
    m_attach(m_root());
    const char *dll = "Sce.Vsh.ShellUI.ReactNativeShellApp.dll";
    const char *ns = "ReactNative.Modules.ShellUI.CaptureMenu";
    uintptr_t start = method_code(dll, ns, "CaptureMenuModule", "StartVideoRecording", 1);
    uintptr_t stop = method_code(dll, ns, "CaptureMenuModule", "StopVideoRecording", 1);

    pthread_t w;
    if (pthread_create(&w, NULL, worker, NULL) == 0)
        pthread_detach(w);

    uintptr_t ts = detour("StartVideoRecording", start, (void *)hook_start, (void **)&orig_start);
    uintptr_t tp = detour("StopVideoRecording", stop, (void *)hook_stop, (void **)&orig_stop);
    uintptr_t excl = method_code(dll, ns, "CaptureMenuModule", "OnUpdateExclusionState", 1);
    uintptr_t prohib = method_code(dll, ns, "CaptureMenuModule", "OnUpdateProhibitionState", 1);
    uintptr_t te = detour("OnUpdateExclusionState", excl, (void *)hook_excl, (void **)&orig_excl);
    uintptr_t tq = detour("OnUpdateProhibitionState", prohib, (void *)hook_prohib,
                          (void **)&orig_prohib);
    mark("state hooks: exclusion %s, prohibition %s", te ? "hooked" : "NOT hooked",
         tq ? "hooked" : "NOT hooked");
    const char *rn = "ReactNative.PUI.dll", *br = "ReactNative.Bridge";
    uintptr_t ev = method_code(rn, br, "ReactBridge", "CallFunction", 3);
    uintptr_t cb = method_code(rn, br, "ReactBridge", "InvokeCallback", 2);
    /* the reply hook first: an event arms it */
    uintptr_t tc = detour("InvokeCallback", cb, (void *)thunk_callback, &orig_callback);
    uintptr_t tv = tc ? detour("CallFunction", ev, (void *)thunk_callfn, &orig_callfn) : 0;
    uintptr_t mn = method_code(dll, ns, "CaptureMenuModule", "IsManualVideoRecording", 1);
    uintptr_t lb = method_code(rn, "ReactNative.Views.UI3.View", "ReactTextShadowNode",
                               "SetTextObjectToTranslate", 1);
    uintptr_t tm = detour("IsManualVideoRecording", mn, (void *)hook_manual, (void **)&orig_manual);
    uintptr_t tl = detour("SetTextObjectToTranslate", lb, (void *)thunk_label, &orig_label);
    if (tm && tv && pthread_create(&w, NULL, state_thread, NULL) == 0)
        pthread_detach(w);
    uintptr_t uc = method_code(rn, br, "NativeModuleRegistry", "Invoke", 4);
    uintptr_t tu = tv && tm && settings_init()
                       ? detour("Invoke", uc, (void *)thunk_uicall, &orig_uicall) : 0;
    mark("settings section: %s", tu ? "hooked" : "NOT hooked");
    uintptr_t gd = method_code("Sce.PlayStation.Core.dll", "Sce.PlayStation.Core.Input", "GamePad",
                               "GetData", 1);
    uintptr_t tg = detour("GamePad.GetData", gd, (void *)hook_getdata, (void **)&orig_getdata);
    if (tg && pthread_create(&w, NULL, pad_thread, NULL) == 0)
        pthread_detach(w);
    mark("module %s, labels %s", tm ? "hooked" : "NOT hooked", tl ? "hooked" : "NOT hooked");
    mark("record button on system screens: %s", tv ? "hooked" : "NOT hooked");
    mark("agent v%d ready: start %s, stop %s", AGENT_VERSION, ts ? "hooked" : "NOT hooked",
         tp ? "hooked" : "NOT hooked");
    write_state(ts && tp);
    return NULL;
}

int main(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, agent_thread, NULL) == 0)
        pthread_detach(t);
    payload_exit(0);
    return 0;
}
