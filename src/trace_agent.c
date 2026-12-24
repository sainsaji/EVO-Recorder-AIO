/*
 * trace_agent.c - research: log what the React Native apps in SceShellUI ask
 * C# and what C# answers, to find what greys Create > Start New Recording.
 * Only reads. Loaded by inject.c; reuses shellui_agent.c's Mono binding and
 * detour. The trace can hold account data: never commit it.
 *
 *   J>C  NativeModuleRegistry.Invoke              module.method(args)
 *   J=C  NativeModuleRegistry.CallSerializable..  synchronous calls
 *   C>J  ReactBridge.CallFunction                 events
 *   CB   ReactBridge.InvokeCallback               promise results
 */
#define LOG_PATH "/user/temp/rec_trace_agent.log"
#define main shellui_agent_main
#include "shellui_agent.c"
#undef main

#define TRACE_PATH "/user/temp/rec_trace.log"
#define TRACE_MAX  (6 * 1024 * 1024)
#define BUF_SZ     (1024 * 1024)
#define ARG_MAX_   1500

static char g_buf[BUF_SZ];
static size_t g_len;
static unsigned long g_dropped;
static pthread_mutex_t g_tmu = PTHREAD_MUTEX_INITIALIZER;
static MonoObject *(*m_to_string)(MonoObject *, MonoObject **);
static void *g_getmod, *g_getmeth;

struct mstr { void *vt, *sync; int32_t len; uint16_t ch[]; };

static size_t put_mstr(char *out, size_t cap, const struct mstr *s)
{
    size_t n = 0;
    if (!s)
        return (size_t)snprintf(out, cap, "null");
    for (int i = 0; i < s->len && n + 1 < cap; ++i) {
        uint16_t c = s->ch[i];
        if (c == '\r' || c == '\n')
            continue;
        if (c == ' ' && n && out[n - 1] == ' ')
            continue;
        out[n++] = c < 32 || c > 126 ? '?' : (char)c;
    }
    out[n] = 0;
    return n;
}

static void emit(const char *kind, void *self, const char *what, const struct mstr *args)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    char line[ARG_MAX_ + 400];
    int n = snprintf(line, sizeof line, "%ld.%03ld t%lx %s %lx %s ", (long)ts.tv_sec,
                     ts.tv_nsec / 1000000, ((unsigned long)pthread_self() >> 4) & 0xffffff, kind,
                     (unsigned long)self & 0xffffffff, what);
    if (args)
        n += put_mstr(line + n, ARG_MAX_, args);
    line[n++] = '\n';
    pthread_mutex_lock(&g_tmu);
    if (g_len + n <= BUF_SZ) {
        memcpy(g_buf + g_len, line, n);
        g_len += n;
    } else {
        ++g_dropped;
    }
    pthread_mutex_unlock(&g_tmu);
}

static int noisy(const char *w)
{
    static const char *skip[] = {"UIManager", "Timing", "JSTimers", "RCTEventEmitter", "Animated",
                                 "RCTNetworking", "Networking", "WebSocket", "Tracing", "Auth",
                                 "Token", "Telemetry", NULL};
    for (int i = 0; skip[i]; ++i)
        if (strstr(w, skip[i]))
            return 1;
    return 0;
}

static void log_call(const char *kind, MonoObject *reg, int mod, int meth, MonoObject *args)
{
    char w[200];
    void *a1[1] = {&mod}, *a2[2] = {&mod, &meth};
    MonoObject *exc = NULL;
    struct mstr *s = m_invoke(g_getmod, reg, a1, &exc);
    if (exc || !s)
        return;
    size_t n = put_mstr(w, 100, s);
    if (noisy(w))
        return;
    s = m_invoke(g_getmeth, reg, a2, &exc);
    if (exc || !s)
        return;
    w[n++] = '.';
    put_mstr(w + n, sizeof w - n, s);
    struct mstr *as = args ? (struct mstr *)m_to_string(args, &exc) : NULL;
    emit(kind, reg, w, exc ? NULL : as);
}

__attribute__((used)) static void on_invoke(MonoObject *reg, MonoObject *inst, int mod, int meth,
                                            MonoObject *args)
{
    (void)inst;
    log_call("J>C", reg, mod, meth, args);
}

__attribute__((used)) static void on_sync(MonoObject *reg, MonoObject *inst, int mod, int meth,
                                          MonoObject *args)
{
    (void)inst;
    log_call("J=C", reg, mod, meth, args);
}

__attribute__((used)) static void on_callfn(MonoObject *self, struct mstr *mod, struct mstr *meth,
                                            struct mstr *args)
{
    char w[200];
    size_t n = put_mstr(w, 100, mod);
    if (noisy(w))
        return;
    w[n++] = '.';
    put_mstr(w + n, sizeof w - n, meth);
    emit("C>J", self, w, args);
}

__attribute__((used)) static void on_callback(MonoObject *self, int id, struct mstr *args)
{
    char w[24];
    snprintf(w, sizeof w, "#%d", id);
    emit("CB ", self, w, args);
}

/* Log, then jump to the original with every argument register intact: the
 * original returns (or throws) straight to its caller. */
#define THUNK(name, logger)                                                       \
    __attribute__((used)) static void *orig_##name;                               \
    __attribute__((naked)) static void thunk_##name(void)                         \
    {                                                                             \
        __asm__("pushq %rbp\n movq %rsp,%rbp\n"                                   \
                "pushq %rax\n pushq %rdi\n pushq %rsi\n pushq %rdx\n"             \
                "pushq %rcx\n pushq %r8\n pushq %r9\n pushq %r10\n pushq %r11\n"  \
                "pushq %rbx\n"                                                    \
                "andq $-16,%rsp\n callq " #logger "\n"                            \
                "leaq -80(%rbp),%rsp\n"                                           \
                "popq %rbx\n popq %r11\n popq %r10\n popq %r9\n popq %r8\n"       \
                "popq %rcx\n popq %rdx\n popq %rsi\n popq %rdi\n popq %rax\n"     \
                "popq %rbp\n jmpq *orig_" #name "(%rip)\n");                      \
    }
THUNK(invoke, on_invoke)
THUNK(sync, on_sync)
THUNK(callfn, on_callfn)
THUNK(callback, on_callback)

static void *trace_thread(void *arg)
{
    (void)arg;
    mark("trace agent in pid %d", getpid());
    uint32_t h = 0;
    if (bind_mono() || kernel_dynlib_handle(-1, "libmonosgen-2.0.sprx", &h))
        return NULL;
    m_to_string = (void *)kernel_dynlib_dlsym(-1, h, "mono_object_to_string");
    if (!m_to_string) {
        mark("no mono_object_to_string");
        return NULL;
    }
    m_attach(m_root());
    const char *dll = "ReactNative.PUI.dll", *ns = "ReactNative.Bridge";
    char path[96];
    snprintf(path, sizeof path, "/system_ex/common_ex/lib/%s", dll);
    void *a = m_asm_open(m_root(), path);
    void *c = a ? m_class(m_asm_image(a), ns, "NativeModuleRegistry") : NULL;
    g_getmod = c ? m_method(c, "GetModuleName", 1) : NULL;
    g_getmeth = c ? m_method(c, "GetMethodName", 2) : NULL;
    if (!g_getmod || !g_getmeth) {
        mark("no registry names");
        return NULL;
    }
    uintptr_t f1 = method_code(dll, ns, "NativeModuleRegistry", "Invoke", 4);
    uintptr_t f2 = method_code(dll, ns, "NativeModuleRegistry", "CallSerializableNativeHook", 4);
    uintptr_t f3 = method_code(dll, ns, "ReactBridge", "CallFunction", 3);
    uintptr_t f4 = method_code(dll, ns, "ReactBridge", "InvokeCallback", 2);
    detour("Invoke", f1, (void *)thunk_invoke, &orig_invoke);
    detour("CallSerializableNativeHook", f2, (void *)thunk_sync, &orig_sync);
    detour("CallFunction", f3, (void *)thunk_callfn, &orig_callfn);
    detour("InvokeCallback", f4, (void *)thunk_callback, &orig_callback);
    mark("trace ready");

    static char out[BUF_SZ];
    size_t total = 0;
    unlink(TRACE_PATH);
    while (total < TRACE_MAX) {
        usleep(500000);
        pthread_mutex_lock(&g_tmu);
        size_t n = g_len;
        memcpy(out, g_buf, n);
        g_len = 0;
        pthread_mutex_unlock(&g_tmu);
        if (!n)
            continue;
        int fd = open(TRACE_PATH, O_WRONLY | O_CREAT | O_APPEND, 0666);
        if (fd >= 0) {
            write(fd, out, n);
            close(fd);
        }
        total += n;
    }
    mark("trace full, dropped %lu", g_dropped);
    return NULL;
}

int main(void)
{
    pthread_t t;
    if (pthread_create(&t, NULL, trace_thread, NULL) == 0)
        pthread_detach(t);
    payload_exit(0);
    return 0;
}
