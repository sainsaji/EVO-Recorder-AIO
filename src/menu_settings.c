/*
 * menu_settings.c - part of shellui_agent.c: EVO Recorder AIO's own section in
 * the Create menu's settings popup (the sliders button).
 *
 * The popup is a native list (RCTListViewPS) that the menu's JS fills: it
 * sends the row identities, the list asks for rows by index
 * (topListItemUpdate), JS creates each row's views and attaches them one by
 * one (UIManager.manageChildren). Here, on the way through the bridge:
 *   - the row identities grow by SET_ROWS;
 *   - JS never hears of those rows (requests for them are taken out of the
 *     event, indices past its own last row are changed to that row);
 *   - when JS attaches its last row, ours are created and attached after it,
 *     from the same JSON the PS5's own rows use;
 *   - events of our views are handled here.
 * JS keeps its own rows and settings. If anything is not as expected (other
 * JSON, no rec_helper) the popup stays as Sony made it.
 *
 * on_uicall runs on the menu's native-modules thread, on_view_event on its JS
 * thread; an opening is one exchange after the other, never both at once.
 */
#define SET_ROWS 4                     /* heading + three dropdowns */
#define SET_BTN  "options-menu-options-settings_preference-button"
#define SET_BUF  (128 * 1024)
#define SET_EVENTS "topChange topSelect topSelectionChange topPress"   /* TODO: seen name */
#define SET_EVENT_KEY "\"position\": "

static struct {
    int button;                        /* the sliders button's tag */
    volatile time_t pressed;           /* waiting for its popup's list */
    int list, popup, rows;             /* tags, and JS's own row count; 0 = none */
    int base;                          /* our first view tag */
    int uid[SET_ROWS];                 /* item ids the list gave our rows */
    int attached;
} g_set;

struct choice { char label[48]; char value[12]; };
static struct setting {
    const char *key, *title;
    int n, sel;
    struct choice c[6];
} g_setting[SET_ROWS - 1];

static volatile int g_ui_known;        /* g_ui_thread is the menu's */
static pthread_t g_ui_thread;
static int g_ui_busy;                  /* our own calls pass through the hook too */
static int g_ui_mod = -1;
static int g_create = -1, g_update = -1, g_attach = -1, g_children = -1;
static void *g_reg_invoke, *g_reg_batch, *g_reg_mod, *g_reg_meth, *g_ja_parse;
static volatile uint32_t g_ui_reg, g_ui_inst;   /* GC handles, for updates after a choice */

static int settings_init(void)
{
    void *a = m_asm_open(m_root(), "/system_ex/common_ex/lib/ReactNative.PUI.dll");
    void *c = a ? m_class(m_asm_image(a), "ReactNative.Bridge", "NativeModuleRegistry") : NULL;
    void *j = m_asm_open(m_root(), "/system_ex/common_ex/lib/Newtonsoft.Json.PlayStation.dll");
    void *ja = j ? m_class(m_asm_image(j), "Newtonsoft.Json.Linq", "JArray") : NULL;
    if (!c || !ja)
        return 0;
    g_reg_invoke = m_method(c, "Invoke", 4);
    g_reg_batch = m_method(c, "OnBatchComplete", 0);
    g_reg_mod = m_method(c, "GetModuleName", 1);
    g_reg_meth = m_method(c, "GetMethodName", 2);
    g_ja_parse = m_method(ja, "Parse", 1);
    return g_reg_invoke && g_reg_batch && g_reg_mod && g_reg_meth && g_ja_parse;
}

/* The menu's native-modules thread: every opening passes hook_manual on it. */
static void settings_thread(void)
{
    if (!g_ui_known || !pthread_equal(g_ui_thread, pthread_self())) {
        g_ui_known = 0;
        g_ui_thread = pthread_self();
        g_ui_mod = g_create = g_update = g_attach = g_children = -1;
        g_ui_known = 1;
    }
}

/* s as ASCII with line breaks and repeated blanks removed; -1 if it is not
 * ASCII or too long. */
static int ascii16(const struct mstr *s, char *out, int cap)
{
    int n = 0;
    for (int i = 0; i < s->len; ++i) {
        uint16_t c = s->ch[i];
        if (c == '\r' || c == '\n' || (c == ' ' && n && out[n - 1] == ' '))
            continue;
        if (c < 32 || c > 126 || n + 1 >= cap)
            return -1;
        out[n++] = (char)c;
    }
    out[n] = 0;
    return n;
}

/* ---------- our rows ---------- */

static struct setting *setting(int i, const char *key, const char *title)
{
    struct setting *s = &g_setting[i];
    memset(s, 0, sizeof *s);
    s->key = key;
    s->title = title;
    return s;
}

static void add_choice(struct setting *s, const char *value, int selected, const char *fmt, ...)
{
    struct choice *c = &s->c[s->n];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(c->label, sizeof c->label, fmt, ap);
    va_end(ap);
    snprintf(c->value, sizeof c->value, "%s", value);
    if (selected)
        s->sel = s->n;
    s->n++;
}

/* Fill g_setting from rec_helper; 0 if it does not answer. */
static int load_settings(void)
{
    char r[128], q[16], dir[16], v[12];
    int stop, mbit, usb, gb, ugb;
    if (rec_request("SETTINGS", r, sizeof r, 300) ||
        sscanf(r, "OK %15s %15s %d %d %d %d %d", q, dir, &stop, &mbit, &usb, &gb, &ugb) != 7)
        return 0;
    static const char *qv[] = {"high", "standard", "low"}, *qn[] = {"High", "Standard", "Low"};
    struct setting *s = setting(0, "quality", "Recording Quality");
    for (int i = 0; i < 3; ++i) {
        int half = mbit * 2 >> i;      /* in half Mbit/s */
        if (mbit)
            add_choice(s, qv[i], !strcmp(q, qv[i]), "%s (%d%s Mbps)", qn[i], half / 2,
                       half & 1 ? ".5" : "");
        else
            add_choice(s, qv[i], !strcmp(q, qv[i]), "%s", qn[i]);
    }
    s = setting(1, "save", "Save Recordings To");
    add_choice(s, "internal", !strcmp(dir, "internal"), "Console (%d GB free)", gb);
    if (usb)
        add_choice(s, "usb", !strcmp(dir, "usb"), "USB Drive (%d GB free)", ugb);
    else
        add_choice(s, "usb", !strcmp(dir, "usb"), "USB Drive (not connected)");
    s = setting(2, "stop", "Stop Automatically");
    static const int mins[] = {0, 5, 15, 30, 60};
    for (int i = 0; i < 5; ++i) {
        snprintf(v, sizeof v, "%d", mins[i]);
        if (mins[i])
            add_choice(s, v, stop == mins[i], "After %d Minutes", mins[i]);
        else
            add_choice(s, v, stop == 0, "Off");
    }
    return 1;
}

/* ---------- calls into UIManager ---------- */

static MonoObject *parse_array(const char *json)
{
    void *a[1] = {m_str_new(m_root(), json)};
    MonoObject *exc = NULL, *r = m_invoke(g_ja_parse, NULL, a, &exc);
    if (exc || !r)
        mark("settings: Parse failed: %.80s", json);
    return exc ? NULL : r;
}

static int ui_call(MonoObject *reg, MonoObject *inst, int meth, MonoObject *args)
{
    void *a[4] = {inst, &g_ui_mod, &meth, args};
    MonoObject *exc = NULL;
    if (!args)
        return 0;
    g_ui_busy = 1;
    m_invoke(g_reg_invoke, reg, a, &exc);
    g_ui_busy = 0;
    if (exc)
        mark("settings: exception in UIManager method %d", meth);
    return !exc;
}

static int ui_json(MonoObject *reg, MonoObject *inst, int meth, const char *fmt, ...)
{
    static char j[6000];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(j, sizeof j, fmt, ap);
    va_end(ap);
    return n > 0 && n < (int)sizeof j && ui_call(reg, inst, meth, parse_array(j));
}

#define TEXT_P "\"prefix\":\"rnps-capture-menu\""
#define SCALE  "\"sceneFontScalingStatus\":{\"fontScalingLevel\":\"small\",\"fontEmboldeningLevel\":\"normal\"}"

static int dropdown_tag(int i) { return g_set.base + 20 + 4 * i; }

/* One list item around view child, attached to nothing yet. */
static int make_item(MonoObject *reg, MonoObject *inst, int row, int tag, int child)
{
    int index = g_set.rows + row, uid = g_set.uid[row] ? g_set.uid[row] : index + 1;
    return ui_json(reg, inst, g_create,
                   "[%d,\"RCTListItemPS\",1,{\"position\":\"relative\",\"itemUniqueId\":\"%d\","
                   "\"updateItem\":{\"index\":%d,\"time\":%lld},"
                   "\"itemPosition\":{\"itemIndex\":%d,\"sectionIndex\":0}}]",
                   tag, uid, index, (long long)time(NULL) * 1000, index) &&
           ui_json(reg, inst, g_children, "[%d,[%d]]", tag, child);
}

/* Create the rows' views; the item tags go to item[]. */
static int make_rows(MonoObject *reg, MonoObject *inst, int *item)
{
    int b = g_set.base;
    int ok =
        ui_json(reg, inst, g_create, "[%d,\"RCTSeparator\",1,{\"styleAttr\":\"normal\",\"height\":32,"
                "\"marginHorizontal\":16}]", b) &&
        ui_json(reg, inst, g_create, "[%d,\"RCTVirtualTextObject\",1,{\"textToTranslate\":"
                "{\"textValue\":\"EVO Recorder AIO\"," TEXT_P "},\"fontSize\":24,"
                "\"fontWeight\":\"normal\",\"opacity\":0.7}]", b + 2) &&
        ui_json(reg, inst, g_create, "[%d,\"RCTText\",1,{\"fontSize\":24,\"fontWeight\":\"normal\","
                "\"opacity\":0.7,\"allowFontScaling\":true,\"ellipsizeMode\":\"tail\"}]", b + 4) &&
        ui_json(reg, inst, g_children, "[%d,[%d]]", b + 4, b + 2) &&
        ui_json(reg, inst, g_create, "[%d,\"RCTView\",1,{\"width\":\"100%%\",\"flexDirection\":\"row\","
                "\"paddingLeft\":16,\"paddingRight\":48,\"paddingBottom\":8,\"paddingTop\":4,"
                "\"marginTop\":0}]", b + 6) &&
        ui_json(reg, inst, g_children, "[%d,[%d]]", b + 6, b + 4) &&
        ui_json(reg, inst, g_create, "[%d,\"RCTView\",1,{\"accessibilitySpeakable\":false,"
                "\"maxWidth\":1180,\"paddingLeft\":8,\"paddingRight\":8}]", b + 8) &&
        ui_json(reg, inst, g_children, "[%d,[%d,%d]]", b + 8, b, b + 6) &&
        make_item(reg, inst, 0, item[0] = b + 10, b + 8);
    for (int i = 0; ok && i < SET_ROWS - 1; ++i) {
        const struct setting *s = &g_setting[i];
        char items[1600];
        int n = 0;
        for (int k = 0; k < s->n; ++k)
            n += snprintf(items + n, sizeof items - n,
                          "%s{\"label\":{\"textValue\":\"%s\"," TEXT_P ",\"_type\":"
                          "\"RCTVirtualTextObject\",\"children\":[]},\"value\":\"%s\","
                          "\"testID\":\"evo-%s-%s\",\"iconSource\":null}",
                          k ? "," : "", s->c[k].label, s->c[k].value, s->key, s->c[k].value);
        ok = ui_json(reg, inst, g_create,
                     "[%d,\"RCTMenuListDropdown\",1,{\"isPopupMenuItem\":true,\"label\":"
                     "{\"textValue\":\"%s\"," TEXT_P ",\"_type\":\"RCTVirtualTextObject\","
                     "\"children\":[]},\"value\":%d,\"disabled\":false,\"testID\":\"evo-%s\","
                     "\"focusCustomSettings\":{\"focusStyle\":\"rectangle\"},"
                     "\"menuPosition\":\"right\",\"singleLine\":true,\"maxWidth\":1180,"
                     "\"paddingLeft\":8,\"paddingRight\":8," SCALE ",\"items\":[%s],"
                     "\"iconSource\":null,\"iconFallbackSource\":null}]",
                     dropdown_tag(i), s->title, s->sel, s->key, items) &&
             make_item(reg, inst, i + 1, item[i + 1] = dropdown_tag(i) + 2, dropdown_tag(i));
    }
    return ok;
}

/* ---------- JS -> C# ---------- */

/* Add SET_ROWS row identities to a dataSource for rows rows. */
static int grow_rows(char *t, int cap, int rows)
{
    char a[40], b[40], add[80] = "", *p;
    snprintf(a, sizeof a, "\"_cachedRowCount\": %d,", rows);
    snprintf(b, sizeof b, "\"%d\" ], [] ]", rows - 1);
    char *c = strstr(t, a), *r = strstr(t, "\"rowIdentities\": [ [ \"0\"");
    p = r ? strstr(r, b) : NULL;
    if (!c || !p || c > r || strstr(p + 1, "\"rowIdentities\""))
        return 0;
    int n = 0;
    for (int i = 0; i < SET_ROWS; ++i)
        n += snprintf(add + n, sizeof add - n, ", \"%d\"", rows + i);
    p = strchr(p + 1, '"') + 1;        /* after the last identity */
    int len = (int)strlen(t);
    char cnt[40];
    int cn = snprintf(cnt, sizeof cnt, "\"_cachedRowCount\": %d,", rows + SET_ROWS);
    int an = (int)strlen(a);
    if (len + n + cn - an + 1 > cap)
        return 0;
    memmove(p + n, p, strlen(p) + 1);
    memcpy(p, add, n);
    memmove(c + cn, c + an, strlen(c + an) + 1);
    memcpy(c, cnt, cn);
    return 1;
}

static int method_id(MonoObject *reg, int meth, int *known, const char *name)
{
    char w[40];
    if (*known >= 0)
        return *known == meth;
    void *a[2] = {&g_ui_mod, &meth};
    MonoObject *exc = NULL;
    struct mstr *s = m_invoke(g_reg_meth, reg, a, &exc);
    if (exc || !s || ascii16(s, w, sizeof w) < 0 || strcmp(w, name) != 0)
        return 0;
    *known = meth;
    return 1;
}

/* NativeModuleRegistry.Invoke(instance, module, method, args): every native
 * call of every React Native app; only the open menu's UIManager matters. */
__attribute__((used)) static MonoObject *on_uicall(MonoObject *reg, MonoObject *inst, int mod,
                                                   int meth, MonoObject *args)
{
    static char t[24000];
    if (!g_open_bridge || !g_ui_known || !args || !pthread_equal(pthread_self(), g_ui_thread) ||
        g_ui_busy)
        return args;
    MonoObject *exc = NULL;
    if (g_ui_mod < 0) {
        void *a[1] = {&mod};
        struct mstr *s = m_invoke(g_reg_mod, reg, a, &exc);
        if (exc || !s || s->len != 9 || find16(s, "UIManager") != 0)
            return args;
        g_ui_mod = mod;
    }
    if (mod != g_ui_mod)
        return args;
    int create = method_id(reg, meth, &g_create, "createView");
    int update = !create && method_id(reg, meth, &g_update, "updateView");
    int attach = !create && !update && method_id(reg, meth, &g_attach, "manageChildren");
    if (!create && !update && !attach) {
        method_id(reg, meth, &g_children, "setChildren");
        return args;
    }
    /* buttons are looked at to find ours, the rest only while its popup is up */
    if (!create && !g_set.list)
        return args;
    struct mstr *s = (struct mstr *)m_to_string(args, &exc);
    if (exc || !s || ascii16(s, t, sizeof t) < 0)
        return args;
    int tag = 0;
    char view[40] = "";
    sscanf(t, "[ %d, \"%39[^\"]", &tag, view);

    if (create && strcmp(view, "RCTButton") == 0) {
        if (strstr(t, "\"" SET_BTN "\""))
            g_set.button = tag;
        return args;
    }
    if (create && strcmp(view, "RCTListViewPS") == 0 && g_set.pressed) {
        time_t at = g_set.pressed;
        char *c = strstr(t, "\"_cachedRowCount\": ");
        int rows = c ? atoi(c + 19) : 0;
        g_set.pressed = 0;
        g_set.list = 0;
        if (time(NULL) - at > 3 || rows < 1 || rows > 20 || !strstr(t, "\"contextItems\"") ||
            g_children < 0 || !evo_takes_it() || !load_settings())
            return args;
        if (!grow_rows(t, sizeof t, rows)) {
            mark("settings: row list not as expected");
            return args;
        }
        MonoObject *n = parse_array(t);
        if (!n)
            return args;
        static int opened;
        g_set.base = 900000 + 40 * (opened++ % 2000);
        memset(g_set.uid, 0, sizeof g_set.uid);
        g_set.attached = g_set.popup = 0;
        g_set.rows = rows;
        g_set.list = tag;
        if (g_ui_reg == 0 || m_gch_target(g_ui_reg) != reg) {
            g_ui_reg = m_gch_new(reg, 0);
            g_ui_inst = m_gch_new(inst, 0);
        }
        return n;
    }
    if (create && strcmp(view, "RCTPopupMenu") == 0 && g_set.list && !g_set.popup)
        g_set.popup = tag;
    if (update && tag == g_set.list && strstr(t, "\"dataSource\"")) {
        MonoObject *n = grow_rows(t, sizeof t, g_set.rows) ? parse_array(t) : NULL;
        if (!n)
            mark("settings: row list update not as expected");
        return n ? n : args;
    }
    if (attach && tag == g_set.list && !g_set.attached) {
        char last[32];
        int item[SET_ROWS];
        snprintf(last, sizeof last, "[ %d ], []]", g_set.rows - 1);
        if (!strstr(t, last))
            return args;
        g_set.attached = 1;
        if (!make_rows(reg, inst, item) || !ui_call(reg, inst, meth, args))
            return args;
        /* JS's call is done; the hooked call carries our last row */
        for (int i = 0; i < SET_ROWS - 1; ++i)
            ui_json(reg, inst, meth, "[%d,[],[],[%d],[%d],[]]", g_set.list, item[i],
                    g_set.rows + i);
        char j[80];
        snprintf(j, sizeof j, "[%d,[],[],[%d],[%d],[]]", g_set.list, item[SET_ROWS - 1],
                 g_set.rows + SET_ROWS - 1);
        MonoObject *n = parse_array(j);
        mark("settings: section added (%s, %s, %s)", g_setting[0].c[g_setting[0].sel].label,
             g_setting[1].c[g_setting[1].sel].label, g_setting[2].c[g_setting[2].sel].label);
        return n ? n : args;
    }
    return args;
}
THUNK(uicall, on_uicall, "movq %rax,-48(%rbp)\n")    /* r8 */

/* ---------- events -> JS ---------- */

/* The number after key at p, or -1. */
static int num_after(const char *p, const char *key)
{
    const char *k = strstr(p, key);
    return k ? atoi(k + strlen(key)) : -1;
}

/* Take our rows out of a topListItemUpdate and note their ids. */
static void hide_rows(char *t)
{
    char *in = strstr(t, "\"item\": [");
    if (!in)
        return;
    in += 9;
    char *out = in;
    int kept = 0;
    while (*in == ' ' || *in == ',') ++in;
    while (*in == '{') {
        char *e = in;
        int depth = 0;
        do {
            depth += *e == '{';
            depth -= *e == '}';
        } while (*e++ && depth);
        char save = *e;
        *e = 0;
        int row = num_after(in, "\"itemIndex\": ") - g_set.rows;
        int uid = num_after(in, "\"targetItemUniqueId\": ");
        int ours = row >= 0 && row < SET_ROWS && num_after(in, "\"sectionIndex\": ") == 0;
        size_t n = strlen(in);
        *e = save;
        if (ours) {
            if (uid > 0)
                g_set.uid[row] = uid;
        } else {
            if (kept++)
                *out++ = ',';
            memmove(out, in, n);
            out += n;
        }
        in = e;
        while (*in == ' ' || *in == ',') ++in;
    }
    memmove(out, in, strlen(in) + 1);
}

/* Every "<key>N" with N past JS's last row becomes that row (never longer). */
static int clamp_key(char *t, const char *key)
{
    int hits = 0;
    for (char *p = t; (p = strstr(p, key)) != NULL;) {
        p += strlen(key);
        char *e;
        long v = strtol(p, &e, 10);
        if (e == p || v < g_set.rows || v >= g_set.rows + SET_ROWS)
            continue;
        char d[16];
        int n = snprintf(d, sizeof d, "%d", g_set.rows - 1);
        if (n > e - p)
            continue;
        memcpy(p, d, n);
        memmove(p + n, e, strlen(e) + 1);
        ++hits;
    }
    return hits;
}

/* A choice in one of our dropdowns: tell rec_helper, then show it. */
static void choose(int i, int k)
{
    struct setting *s = &g_setting[i];
    char q[48], r[64];
    if (k < 0 || k >= s->n)
        return;
    snprintf(q, sizeof q, "SET %s %s", s->key, s->c[k].value);
    int ok = rec_request(q, r, sizeof r, 1000) == 0 && strcmp(r, "OK") == 0;
    mark("settings: %s -> %s", q, ok ? "OK" : r[0] ? r : "no answer");
    if (ok)
        s->sel = k;
    MonoObject *reg = m_gch_target(g_ui_reg), *inst = m_gch_target(g_ui_inst), *exc = NULL;
    if (!reg || !inst || g_update < 0)
        return;
    ui_json(reg, inst, g_update, "[%d,\"RCTMenuListDropdown\",{\"value\":%d}]", dropdown_tag(i),
            s->sel);
    m_invoke(g_reg_batch, reg, NULL, &exc);
    if (exc)
        mark("settings: OnBatchComplete exception");
}

/* RCTEventEmitter.receiveEvent of the open menu: [ tag, "topName", {...}]. */
static struct mstr *on_view_event(struct mstr *args)
{
    char h[100];
    int tag = 0, n = args->len < 99 ? args->len : 99, k = 0;
    char name[48] = "";
    for (int i = 0; i < n; ++i)
        if (args->ch[i] > ' ')
            h[k++] = (char)args->ch[i];
    h[k] = 0;
    if (sscanf(h, "[%d,\"%47[^\"]", &tag, name) != 2)
        return args;
    if (tag == g_set.button && tag && strcmp(name, "topPress") == 0) {
        g_set.pressed = time(NULL);
        return args;
    }
    if (!g_set.list)
        return args;
    if (tag >= g_set.base && tag < g_set.base + 40) {
        char t[700];
        if (ascii16(args, t, sizeof t) < 0)
            return args;
        for (int i = 0; i < SET_ROWS - 1; ++i)
            if (tag == dropdown_tag(i) && strstr(SET_EVENTS, name)) {
                mark("settings: event %s", t);
                choose(i, num_after(t, SET_EVENT_KEY));
            }
        return args;   /* JS does not know the view and drops it */
    }
    if (tag != g_set.list && tag != g_set.popup)
        return args;
    char *t = malloc(SET_BUF);
    if (!t)
        return args;
    struct mstr *r = args;
    if (ascii16(args, t, SET_BUF) >= 0) {
        if (strcmp(name, "topListItemUpdate") == 0)
            hide_rows(t);
        clamp_key(t, "ndex\": ");      /* itemIndex, oldItemIndex, firstVisible... */
        clamp_key(t, "owID\": \"");
        clamp_key(t, "\"position\": ");
        r = (struct mstr *)m_str_new(m_root(), t);
    }
    free(t);
    return r ? r : args;
}
