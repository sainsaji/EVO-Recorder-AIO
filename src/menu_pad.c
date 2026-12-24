/*
 * menu_pad.c - part of shellui_agent.c: press controller buttons in the PS5's
 * own menus without a controller, for testing (tools/pad.py).
 *
 * PUI reads the pad with Sce.PlayStation.Core.Input.GamePad.GetData(index).
 * That call is hooked: the real controller's data passes through and our
 * buttons are added. Only SceShellUI is affected, never a game. The PS and
 * Create buttons do not come this way (use the deeplinks).
 *
 * PAD_PATH holds one line of words, done one after the other, then the file
 * is gone: "down down cross wait500 circle".
 */
#define PAD_PATH "/user/temp/evo_pad"
#define PAD_HOLD_MS 90
#define PAD_GAP_MS  210

struct pad_data {                  /* GamePadData */
    int32_t skip;                  /* bool */
    uint32_t now, prev, down, up;
    float lx, ly, rx, ry;
};

static const struct { const char *name; uint32_t bits; } g_pad_keys[] = {
    {"left", 0x1}, {"up", 0x2}, {"right", 0x4}, {"down", 0x8},
    {"square", 0x10}, {"triangle", 0x20},
    {"circle", 0x40 | 0x20000}, {"cross", 0x80 | 0x10000},   /* + Back, + Enter */
    {"options", 0x100}, {"l1", 0x400}, {"r1", 0x800}, {"l2", 0x1000}, {"r2", 0x2000},
};

static volatile uint32_t g_pad_bits;       /* held now */
static volatile uint32_t g_pad_calls, g_pad_index = 99;
static struct pad_data *(*orig_getdata)(struct pad_data *, int);

static struct pad_data *hook_getdata(struct pad_data *d, int index)
{
    static uint32_t last;                  /* what we added to the previous read */
    struct pad_data *r = orig_getdata(d, index);
    if (g_pad_calls++ == 0)
        g_pad_index = index;
    if ((uint32_t)index != g_pad_index)
        return r;
    uint32_t mine = g_pad_bits;
    if (mine | last) {
        d->skip = 0;
        d->down |= mine & ~last & ~d->now;
        d->up |= last & ~mine & ~d->now;
        d->prev |= last;
        d->now |= mine;
        last = mine;
    }
    return r;
}

static void *pad_thread(void *arg)
{
    (void)arg;
    while (!replaced()) {
        char ln[512] = "", *save = NULL;
        FILE *f;
        for (int i = 0; i < 50 && !(f = fopen(PAD_PATH, "r")); ++i)
            usleep(200000);
        if (!f)
            continue;
        if (!fgets(ln, sizeof ln, f))
            ln[0] = 0;
        fclose(f);
        unlink(PAD_PATH);
        uint32_t calls = g_pad_calls;
        int done = 0;
        for (char *w = strtok_r(ln, " \r\n", &save); w; w = strtok_r(NULL, " \r\n", &save)) {
            if (strncmp(w, "wait", 4) == 0) {
                int ms = atoi(w + 4);
                usleep((ms > 0 && ms < 5000 ? ms : 0) * 1000);
                continue;
            }
            uint32_t bits = 0;
            for (unsigned i = 0; i < sizeof g_pad_keys / sizeof *g_pad_keys; ++i)
                if (strcmp(w, g_pad_keys[i].name) == 0)
                    bits = g_pad_keys[i].bits;
            if (!bits) {
                mark("pad: unknown word '%s'", w);
                break;
            }
            g_pad_bits = bits;
            usleep(PAD_HOLD_MS * 1000);
            g_pad_bits = 0;
            usleep(PAD_GAP_MS * 1000);
            ++done;
        }
        mark("pad: %d presses, pad %u read %u times meanwhile", done, (unsigned)g_pad_index,
             (unsigned)(g_pad_calls - calls));
    }
    return NULL;
}
