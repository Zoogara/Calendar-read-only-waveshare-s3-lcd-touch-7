/* See ha_warn_calc.h: the parsing of the BOM warnings and, above all, how cancellations are read. */
#include "ha_warn_calc.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define RS '\x1e'   /* between bulletins */
#define US '\x1f'   /* between fields */

/* Case-insensitive search for needle in the first hlen bytes of hay. */
static bool contains_ci_n(const char *hay, size_t hlen, const char *needle)
{
    size_t nlen = strlen(needle);
    if (nlen == 0) {
        return true;
    }
    for (size_t i = 0; i + nlen <= hlen; i++) {
        size_t k = 0;
        while (k < nlen && tolower((unsigned char)hay[i + k]) == tolower((unsigned char)needle[k])) {
            k++;
        }
        if (k == nlen) {
            return true;
        }
    }
    return false;
}

static bool contains_ci(const char *hay, const char *needle)
{
    return contains_ci_n(hay, strlen(hay), needle);
}

/* Copies up to len bytes of src into dst (size sz), cut on a UTF-8 character boundary. */
static void copy_field(char *dst, size_t sz, const char *src, size_t len)
{
    if (len >= sz) {
        len = sz - 1;
        while (len > 0 && ((unsigned char)src[len] & 0xC0) == 0x80) {
            len--;
        }
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
    while (len > 0 && isspace((unsigned char)dst[len - 1])) {
        dst[--len] = '\0';
    }
}

/* ----- reading the area statements ----- */

typedef void (*line_cb)(void *ctx, const char *line, size_t len, bool cancelled);

/* Calls cb for each non-blank line of the details, saying whether it cancels. A line that mentions "cancel" is a
 * cancellation. A line that only introduces what follows ("Cancel heatwave warning for:", ending in a colon) sets
 * the meaning of the area lines after it, until a line that carries its own colon. */
static void walk_lines(const char *details, line_cb cb, void *ctx)
{
    int mode = 0;   /* 0 = none, 1 = under an "in force" heading, 2 = under a cancelling heading */
    const char *p = details;
    while (p != NULL && *p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t len = nl != NULL ? (size_t)(nl - p) : strlen(p);
        const char *s = p;
        while (len > 0 && isspace((unsigned char)*s)) {
            s++;
            len--;
        }
        while (len > 0 && isspace((unsigned char)s[len - 1])) {
            len--;
        }
        if (len > 0) {
            bool header = s[len - 1] == ':';
            bool has_colon = memchr(s, ':', len) != NULL;
            bool cancel_word = contains_ci_n(s, len, "cancel");
            bool cancelled;
            if (header) {
                cancelled = cancel_word;
                mode = cancel_word ? 2 : 1;
            } else if (mode != 0 && !has_colon) {
                cancelled = (mode == 2);
            } else {
                cancelled = cancel_word;
                mode = 0;
            }
            cb(ctx, s, len, cancelled);
        }
        p = nl != NULL ? nl + 1 : NULL;
    }
}

struct split_ctx {
    char *in_force, *cancelled;
    size_t in_sz, can_sz;
    size_t in_len, can_len;
    int n_force;
};

static void append_line(char *dst, size_t sz, size_t *len, const char *line, size_t n)
{
    if (dst == NULL || sz == 0) {
        return;
    }
    if (*len > 0 && *len + 1 < sz) {
        dst[(*len)++] = '\n';
    }
    for (size_t i = 0; i < n && *len + 1 < sz; i++) {
        dst[(*len)++] = line[i];
    }
    dst[*len] = '\0';
}

static void split_cb(void *c, const char *line, size_t len, bool cancelled)
{
    struct split_ctx *x = c;
    if (cancelled) {
        append_line(x->cancelled, x->can_sz, &x->can_len, line, len);
    } else {
        append_line(x->in_force, x->in_sz, &x->in_len, line, len);
        x->n_force++;
    }
}

int ha_warn_split(const char *details, char *in_force, size_t in_force_sz, char *cancelled, size_t cancelled_sz)
{
    struct split_ctx x = { in_force, cancelled, in_force_sz, cancelled_sz, 0, 0, 0 };
    if (in_force != NULL && in_force_sz > 0) {
        in_force[0] = '\0';
    }
    if (cancelled != NULL && cancelled_sz > 0) {
        cancelled[0] = '\0';
    }
    walk_lines(details, split_cb, &x);
    return x.n_force;
}

/* Does the line name any of the comma- or semicolon-separated districts in my_area? */
static bool names_my_area(const char *line, size_t len, const char *my_area)
{
    if (my_area == NULL) {
        return false;
    }
    const char *p = my_area;
    while (*p != '\0') {
        while (*p == ',' || *p == ';' || isspace((unsigned char)*p)) {
            p++;
        }
        const char *e = p;
        while (*e != '\0' && *e != ',' && *e != ';') {
            e++;
        }
        const char *te = e;
        while (te > p && isspace((unsigned char)te[-1])) {
            te--;
        }
        if (te > p) {
            char term[48];
            size_t tl = (size_t)(te - p);
            if (tl >= sizeof(term)) {
                tl = sizeof(term) - 1;
            }
            memcpy(term, p, tl);
            term[tl] = '\0';
            if (contains_ci_n(line, len, term)) {
                return true;
            }
        }
        p = e;
    }
    return false;
}

struct class_ctx {
    const char *my_area;
    int n_force, n_cancel;
    bool force_hit, cancel_hit;
};

static void class_cb(void *c, const char *line, size_t len, bool cancelled)
{
    struct class_ctx *x = c;
    bool hit = names_my_area(line, len, x->my_area);
    if (cancelled) {
        x->n_cancel++;
        x->cancel_hit |= hit;
    } else {
        x->n_force++;
        x->force_hit |= hit;
    }
}

static bool blank(const char *s)
{
    while (*s != '\0') {
        if (!isspace((unsigned char)*s)) {
            return false;
        }
        s++;
    }
    return true;
}

/* Every severity code is "CAN" (and there is at least one). */
static bool all_cancel_codes(const char *sev)
{
    if (blank(sev)) {
        return false;
    }
    const char *p = sev;
    while (*p != '\0') {
        const char *e = strchr(p, ',');
        size_t n = e != NULL ? (size_t)(e - p) : strlen(p);
        if (n != 3 || !contains_ci_n(p, 3, "can")) {
            return false;
        }
        p = e != NULL ? e + 1 : p + n;
    }
    return true;
}

static void classify(ha_warning_t *w, const char *my_area)
{
    w->cancelled = w->partial = w->uncertain = w->mine = w->cancelled_mine = false;
    if (blank(w->details)) {
        /* No area detail to go on. The list-level phase can't say whether the whole bulletin is cancelled, so the
         * bulletin stays active - marked uncertain if it looks like a cancellation. */
        w->uncertain = contains_ci(w->phase, "cancel") || all_cancel_codes(w->sev);
        return;
    }
    struct class_ctx x = { my_area, 0, 0, false, false };
    walk_lines(w->details, class_cb, &x);
    if (x.n_force == 0) {
        w->cancelled = true;                     /* only cancellations: nothing is still in force */
        return;
    }
    w->partial = x.n_cancel > 0;
    w->mine = x.force_hit;
    if (x.cancel_hit && !x.force_hit) {
        w->cancelled = true;                     /* cancelled for my district, though it continues elsewhere */
        w->cancelled_mine = true;
    }
}

/* ----- parsing ----- */

enum { F_ID, F_TYPE, F_TITLE, F_SUB, F_ISSUE, F_EXPIRES, F_PHASE, F_SEV, F_ENRICH, F_SUMMARY, F_DETAILS, F_ADVICE,
       F_NEXT, F_VALID, F_COUNT };

static time_t parse_epoch(const char *s, size_t len)
{
    char b[24];
    if (len == 0 || len >= sizeof(b)) {
        return 0;
    }
    memcpy(b, s, len);
    b[len] = '\0';
    long long v = strtoll(b, NULL, 10);
    return v > 0 ? (time_t)v : 0;
}

static void read_record(const char *rec, size_t rlen, ha_warning_t *w)
{
    const char *f[F_COUNT];
    size_t fl[F_COUNT];
    int n = 0;
    const char *p = rec, *end = rec + rlen;
    while (n < F_COUNT) {
        const char *sep = memchr(p, US, (size_t)(end - p));
        f[n] = p;
        fl[n] = sep != NULL ? (size_t)(sep - p) : (size_t)(end - p);
        n++;
        if (sep == NULL) {
            break;
        }
        p = sep + 1;
    }
    for (int i = n; i < F_COUNT; i++) {
        f[i] = "";
        fl[i] = 0;
    }
    memset(w, 0, sizeof(*w));
    copy_field(w->id, sizeof(w->id), f[F_ID], fl[F_ID]);
    copy_field(w->type, sizeof(w->type), f[F_TYPE], fl[F_TYPE]);
    copy_field(w->title, sizeof(w->title), f[F_TITLE], fl[F_TITLE]);
    copy_field(w->sub, sizeof(w->sub), f[F_SUB], fl[F_SUB]);
    w->issue = parse_epoch(f[F_ISSUE], fl[F_ISSUE]);
    w->expires = parse_epoch(f[F_EXPIRES], fl[F_EXPIRES]);
    copy_field(w->phase, sizeof(w->phase), f[F_PHASE], fl[F_PHASE]);
    copy_field(w->sev, sizeof(w->sev), f[F_SEV], fl[F_SEV]);
    copy_field(w->enrich, sizeof(w->enrich), f[F_ENRICH], fl[F_ENRICH]);
    copy_field(w->summary, sizeof(w->summary), f[F_SUMMARY], fl[F_SUMMARY]);
    copy_field(w->details, sizeof(w->details), f[F_DETAILS], fl[F_DETAILS]);
    copy_field(w->advice, sizeof(w->advice), f[F_ADVICE], fl[F_ADVICE]);
    copy_field(w->next, sizeof(w->next), f[F_NEXT], fl[F_NEXT]);
    copy_field(w->valid, sizeof(w->valid), f[F_VALID], fl[F_VALID]);
}

int ha_warn_parse(const char *text, const char *my_area, ha_warnings_t *out)
{
    if (text == NULL || text[0] == '?') {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    const char *p = text;
    while (*p != '\0' && out->count < HA_WARN_MAX) {
        const char *end = strchr(p, RS);
        size_t rlen = end != NULL ? (size_t)(end - p) : strlen(p);
        ha_warning_t *w = &out->w[out->count];
        bool blank_rec = true;
        for (size_t i = 0; i < rlen; i++) {
            if (!isspace((unsigned char)p[i]) && p[i] != US) {
                blank_rec = false;
                break;
            }
        }
        if (!blank_rec) {
            read_record(p, rlen, w);
            int dup = -1;
            for (int j = 0; j < out->count && w->id[0] != '\0'; j++) {
                if (strcmp(out->w[j].id, w->id) == 0) {
                    dup = j;
                    break;
                }
            }
            if (dup >= 0) {
                if (w->issue >= out->w[dup].issue) {
                    out->w[dup] = *w;           /* the same bulletin reissued: the later one wins */
                }
                memset(w, 0, sizeof(*w));
            } else {
                out->count++;
            }
        }
        p = end != NULL ? end + 1 : p + rlen;
    }
    for (int i = 0; i < out->count; i++) {
        classify(&out->w[i], my_area);
    }
    return out->count;
}

bool ha_warn_is_current(const ha_warning_t *w, time_t now)
{
    return w->expires == 0 || w->expires > now;
}

bool ha_warn_is_active(const ha_warning_t *w, time_t now)
{
    return ha_warn_is_current(w, now) && !w->cancelled;
}

int ha_warn_count_active(const ha_warnings_t *ws, time_t now, bool *urgent)
{
    int n = 0;
    if (urgent != NULL) {
        *urgent = false;
    }
    for (int i = 0; i < ws->count; i++) {
        if (!ha_warn_is_active(&ws->w[i], now)) {
            continue;
        }
        n++;
        if (urgent != NULL && (strcmp(ws->w[i].type, "tropical_cyclone_warning") == 0 ||
                               strcmp(ws->w[i].type, "tsunami_warning") == 0)) {
            *urgent = true;
        }
    }
    return n;
}
