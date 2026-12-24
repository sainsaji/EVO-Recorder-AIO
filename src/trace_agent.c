/*
 * trace_agent.c - research: log what the React Native apps in SceShellUI ask
 * C# and what C# answers, to find what greys Create > Start New Recording.
 * Loaded by inject.c; reuses shellui_agent.c's Mono binding and detour.
 * With /user/temp/rec_rules it also rewrites what the capture menu receives,
 * one rule a line, tab-separated:
 *   R <Module.Method> <json>   reply of that call (whole argument array)
 *   E <find> <replace>         text inside C>J events
 * /user/temp/rec_call (one line "module<TAB>method<TAB>json args") is sent once
 * into the capture menu's JS, e.g. a button's topClick.
 * The trace can hold account data: never commit it.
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
#define ARG_MAX_   7000

static char g_buf[BUF_SZ];
static size_t g_len;
static unsigned long g_dropped;
static pthread_mutex_t g_tmu = PTHREAD_MUTEX_INITIALIZER;
static MonoObject *(*m_to_string)(MonoObject *, MonoObject **);
static void *g_getmod, *g_getmeth, *g_syncm;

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
                                 "Token", "Telemetry", "PsnAccount", "PsnEnt", NULL};
    for (int i = 0; skip[i]; ++i)
        if (strstr(w, skip[i]))
            return 1;
    return 0;
}

#define RULES_PATH "/user/temp/rec_rules"
static MonoObject *(*m_str_new)(void *, const char *);
static MonoObject *volatile g_menu_reg;      /* the capture menu's registry (last seen) */
static volatile uint32_t g_menu_inst;        /* GC handle: the menu's ReactInstance */
static struct { int id; char what[100]; } g_pend[16];
static unsigned g_npend;

/* The R rule for exactly this method. */
static int rule(char kind, const char *text, char *key, size_t kcap, char *val, size_t vcap)
{
    FILE *f = fopen(RULES_PATH, "r");
    if (!f)
        return 0;
    char ln[4096];
    int hit = 0;
    while (!hit && fgets(ln, sizeof ln, f)) {
        ln[strcspn(ln, "\r\n")] = 0;
        char *k = strchr(ln, '\t'), *v = k ? strchr(k + 1, '\t') : NULL;
        if (ln[0] != kind || !v)
            continue;
        *v++ = 0;
        ++k;
        if (strcmp(text, k) == 0) {
            snprintf(key, kcap, "%s", k);
            snprintf(val, vcap, "%s", v);
            hit = 1;
        }
    }
    fclose(f);
    return hit;
}

/* Apply every E rule once to t (o is scratch of the same size). */
static int edit_event(char *t, char *o, size_t cap)
{
    FILE *f = fopen(RULES_PATH, "r");
    if (!f)
        return 0;
    char ln[2048];
    int hits = 0;
    while (fgets(ln, sizeof ln, f)) {
        ln[strcspn(ln, "\r\n")] = 0;
        char *v = strncmp(ln, "E\t", 2) == 0 ? strchr(ln + 2, '\t') : NULL;
        if (!v)
            continue;
        *v++ = 0;
        char *at = strstr(t, ln + 2);
        if (!at)
            continue;
        snprintf(o, cap, "%.*s%s%s", (int)(at - t), t, v, at + strlen(ln + 2));
        memcpy(t, o, cap);
        ++hits;
    }
    fclose(f);
    return hits;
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
    if (reg == g_menu_reg && strstr(w, "UIManager")) {
        /* the menu's own views, with the method */
        struct mstr *t = args ? (struct mstr *)m_to_string(args, &exc) : NULL;
        struct mstr *ms = exc ? NULL : m_invoke(g_getmeth, reg, a2, &exc);
        w[n++] = '.';
        put_mstr(w + n, sizeof w - n, exc ? NULL : ms);
        emit("UI ", reg, w, exc ? NULL : t);
        return;
    }
    if (noisy(w))
        return;
    s = m_invoke(g_getmeth, reg, a2, &exc);
    if (exc || !s)
        return;
    w[n++] = '.';
    put_mstr(w + n, sizeof w - n, s);
    struct mstr *as = args ? (struct mstr *)m_to_string(args, &exc) : NULL;
    emit(kind, reg, w, exc ? NULL : as);
    if (strncmp(w, "VshNMCaptureMenu", 16) == 0)
        g_menu_reg = reg;
    if (g_menu_reg == reg && strcmp(kind, "J>C") == 0 && strstr(w, "IsManualVideoRecording"))
        settings_thread();
    if (reg == g_menu_reg && as && !exc && (strstr(w, "GetRunningAppList") || strstr(w, "IsManualVideoRecording"))) {
        char a[64];
        int res;
        put_mstr(a, sizeof a, as);
        if (sscanf(a, " [ %d", &res) == 1) {
            unsigned i = g_npend++ % 16;
            snprintf(g_pend[i].what, sizeof g_pend[i].what, "%s", w);
            g_pend[i].id = res;
        }
    }
}

__attribute__((used)) static MonoObject *on_invoke(MonoObject *reg, MonoObject *inst, int mod, int meth,
                                            MonoObject *args)
{
    args = on_uicall(reg, inst, mod, meth, args);
    log_call("J>C", reg, mod, meth, args);
    if (inst && reg == g_menu_reg && (!g_menu_inst || m_gch_target(g_menu_inst) != inst))
        g_menu_inst = m_gch_new(inst, 0);
    return args;
}

__attribute__((used)) static void on_sync(MonoObject *reg, MonoObject *inst, int mod, int meth,
                                          MonoObject *args)
{
    log_call("J=C", reg, mod, meth, args);
    /* the events a kind of view declares: ask again, only to log the answer */
    struct mstr *s = args ? (struct mstr *)m_to_string(args, &(MonoObject *){NULL}) : NULL;
    if (s && find16(s, "RCTMenuListDropdown") >= 0) {
        void *a[4] = {inst, &mod, &meth, args};
        MonoObject *exc = NULL, *r = m_invoke(g_syncm, reg, a, &exc);
        if (r && !exc)
            emit("CONST", reg, "RCTMenuListDropdown", (struct mstr *)m_to_string(r, &exc));
    }
}

#define CALL_PATH "/user/temp/rec_call"

/* trace_thread: send a requested call; InvokeFunction queues it for the JS thread. */
static void poll_call(void)
{
    char ln[2048] = "";
    FILE *f = fopen(CALL_PATH, "r");
    if (!f)
        return;
    fgets(ln, sizeof ln, f);
    fclose(f);
    unlink(CALL_PATH);
    ln[strcspn(ln, "\r\n")] = 0;
    char *me = strchr(ln, '\t'), *ar = me ? strchr(me + 1, '\t') : NULL;
    MonoObject *exc = NULL, *inst = g_menu_inst ? m_gch_target(g_menu_inst) : NULL;
    void *as = m_asm_open(m_root(), "/system_ex/common_ex/lib/Newtonsoft.Json.PlayStation.dll");
    void *ja = as ? m_class(m_asm_image(as), "Newtonsoft.Json.Linq", "JArray") : NULL;
    void *parse = ja ? m_method(ja, "Parse", 1) : NULL;
    void *call = inst ? m_method(m_obj_class(inst), "InvokeFunction", 4) : NULL;
    if (!ar || !parse || !call) {
        mark("call: args %d parse %d instance %d method %d", !!ar, !!parse, !!inst, !!call);
        return;
    }
    *me++ = 0;
    *ar++ = 0;
    void *p[1] = {m_str_new(m_root(), ar)};
    MonoObject *arr = m_invoke(parse, NULL, p, &exc);
    if (!exc && arr) {
        void *a[4] = {m_str_new(m_root(), ln), m_str_new(m_root(), me), arr, m_str_new(m_root(), "t")};
        m_invoke(call, inst, a, &exc);
    }
    mark("call: %s.%s %s%s", ln, me, ar, exc ? " -> exception" : "");
}

__attribute__((used)) static struct mstr *on_callfn(MonoObject *self, struct mstr *mod, struct mstr *meth,
                                            struct mstr *args)
{
    char w[200];
    args = on_event(self, mod, meth, args);   /* the real agent's work, then log it */
    size_t n = put_mstr(w, 100, mod);
    if (noisy(w) && strcmp(w, "RCTEventEmitter"))
        return args;
    w[n++] = '.';
    put_mstr(w + n, sizeof w - n, meth);
    emit("C>J", self, w, args);
    /* only the capture menu's own events, ASCII only so a rebuild is exact */
    if (args && args->len < 3000) {
        char t[4200], o[4200];
        int ascii = 1;
        for (int i = 0; i < args->len; ++i) {
            ascii &= args->ch[i] < 128;
            t[i] = (char)args->ch[i];
        }
        t[args->len] = 0;
        if (ascii && (strstr(t, "pscapturemenu:main") || strstr(t, "onUpdateRecordingState") ||
                      strstr(t, "VshNMCaptureMenu")) &&
            edit_event(t, o, sizeof t)) {
            args = (struct mstr *)m_str_new(m_root(), t);
            emit("C>J*", self, w, args);
        }
    }
    return args;
}

__attribute__((used)) static struct mstr *on_callback(MonoObject *self, int id, struct mstr *args)
{
    char w[24];
    args = on_reply(self, id, args);
    snprintf(w, sizeof w, "#%d", id);
    emit("CB ", self, w, args);
    for (int i = 0; i < 16; ++i) {
        if (!id || g_pend[i].id != id)
            continue;
        char k[100], v[3000];
        g_pend[i].id = 0;
        if (rule('R', g_pend[i].what, k, sizeof k, v, sizeof v)) {
            args = (struct mstr *)m_str_new(m_root(), v);
            emit("CB*", self, k, args);
        }
    }
    return args;
}

THUNK(invoke, on_invoke, "movq %rax,-48(%rbp)\n")       /* r8 */
THUNK(sync, on_sync, "")
THUNK(tcallfn, on_callfn, "movq %rax,-40(%rbp)\n")     /* rcx */
THUNK(tcallback, on_callback, "movq %rax,-32(%rbp)\n") /* rdx */

static void *trace_thread(void *arg)
{
    (void)arg;
    mark("trace agent in pid %d", getpid());
    uint32_t h = 0;
    if (bind_mono() || kernel_dynlib_handle(-1, "libmonosgen-2.0.sprx", &h))
        return NULL;
    m_to_string = (void *)kernel_dynlib_dlsym(-1, h, "mono_object_to_string");
    m_str_new = (void *)kernel_dynlib_dlsym(-1, h, "mono_string_new");
    if (!m_to_string || !m_str_new) {
        mark("no mono_object_to_string/mono_string_new");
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
    g_syncm = c ? m_method(c, "CallSerializableNativeHook", 4) : NULL;
    mark("settings: %s", settings_init() ? "ready" : "NOT ready");
    if (!g_getmod || !g_getmeth || !g_syncm) {
        mark("no registry names");
        return NULL;
    }
    uintptr_t f1 = method_code(dll, ns, "NativeModuleRegistry", "Invoke", 4);
    uintptr_t f2 = method_code(dll, ns, "NativeModuleRegistry", "CallSerializableNativeHook", 4);
    uintptr_t f3 = method_code(dll, ns, "ReactBridge", "CallFunction", 3);
    uintptr_t f4 = method_code(dll, ns, "ReactBridge", "InvokeCallback", 2);
    detour("Invoke", f1, (void *)thunk_invoke, &orig_invoke);
    detour("CallSerializableNativeHook", f2, (void *)thunk_sync, &orig_sync);
    detour("CallFunction", f3, (void *)thunk_tcallfn, &orig_tcallfn);
    detour("InvokeCallback", f4, (void *)thunk_tcallback, &orig_tcallback);
    mark("trace ready");

    static char out[BUF_SZ];
    size_t total = 0;
    unlink(TRACE_PATH);
    while (total < TRACE_MAX) {
        usleep(500000);
        poll_call();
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
