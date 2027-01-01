#include "target_names.h"
#include "internal.h"
#include <glib.h>
#ifdef __linux__
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <sys/vfs.h>
#elif defined(__APPLE__)
#include <sys/mount.h>
#endif

/* A portable review can also be requested for a native Linux staging disk.
 * Never probe by creating test files inside the selected destination. */
enum cc_target_policy cc_restricted_names(int fd)
{
#ifdef __linux__
    struct statfs fs;
    if (!fstatfs(fd, &fs)) {
        switch ((unsigned long)fs.f_type & 0xffffffffUL) {
        case 0x4d44:     /* FAT */
        case 0x2011bab0: /* exFAT */
        case 0x5346544e: /* NTFS */
        case 0xff534d42: /* CIFS */
        case 0xfe534d42: /* SMB2 */
            return CC_PORTABLE_NAMES;
        }
    }
#ifdef FS_CASEFOLD_FL
    int flags = 0;
    if (!ioctl(fd, FS_IOC_GETFLAGS, &flags) && (flags & FS_CASEFOLD_FL)) {
        return CC_FOLDED_NAMES;
    }
#endif
#elif defined(_PC_CASE_SENSITIVE)
    long sensitive = fpathconf(fd, _PC_CASE_SENSITIVE);
    if (!sensitive)
        return CC_FOLDED_NAMES;
#ifdef __APPLE__
    struct statfs fs;
    if (!fstatfs(fd, &fs) && (!strcmp(fs.f_fstypename, "apfs") || !strcmp(fs.f_fstypename, "hfs")))
        return sensitive > 0 ? CC_NORMALIZED_NAMES : CC_FOLDED_NAMES;
#endif
#else
    (void)fd;
#endif
    return CC_EXACT_NAMES;
}

/* Index every prefix, including implicit parents. Sorting only the leaves
 * would miss Photos/a and photos/b. Offsets survive scratch remapping. */
struct component {
    union {
        size_t offset;
        const char *text;
    } key, raw;
    size_t key_len, raw_len, item;
};
struct problem {
    const char *why, *peer;
    size_t end;
};

static bool device(const char *s, size_t len)
{
    size_t stem = 0;
    while (stem < len && s[stem] != '.') {
        ++stem;
    }
    while (stem && s[stem - 1] == ' ') {
        --stem;
    }
    static const char *const names[] = {"con", "aux", "prn", "nul", "conin$", "conout$"};
    for (size_t i = 0; i < G_N_ELEMENTS(names); ++i) {
        if (stem == strlen(names[i]) && !g_ascii_strncasecmp(s, names[i], stem)) {
            return true;
        }
    }
    if (stem < 4 || (g_ascii_strncasecmp(s, "com", 3) && g_ascii_strncasecmp(s, "lpt", 3))) {
        return false;
    }
    return (stem == 4 && s[3] >= '0' && s[3] <= '9') ||
           (stem == 5 && (unsigned char)s[3] == 0xc2 &&
            ((unsigned char)s[4] == 0xb9 || (unsigned char)s[4] == 0xb2 ||
             (unsigned char)s[4] == 0xb3));
}

static const char *restriction(const char *part, size_t len, bool first, enum cc_target_policy policy)
{
    if (policy == CC_EXACT_NAMES)
        return NULL;
    if (!g_utf8_validate(part, len, NULL)) {
        return "Name contains non-UTF-8 bytes";
    }
    if (policy == CC_NORMALIZED_NAMES)
        return NULL;
    if (first && len == strlen(CC_CONTROL) && !g_ascii_strncasecmp(part, CC_CONTROL, len)) {
        return "Reserved archive control name";
    }
    if (policy != CC_PORTABLE_NAMES) {
        return NULL;
    }
    if (device(part, len)) {
        return "Reserved Windows device name";
    }
    if (len && (part[len - 1] == '.' || part[len - 1] == ' ')) {
        return "Trailing dot or space";
    }
    size_t units = 0;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = part[i];
        if (c < 32 || strchr("<>:\"\\|?*", c)) {
            return "Unsupported Windows filename character";
        }
        units += c >= 0xf0 ? 2 : (c & 0xc0) != 0x80;
    }
    return units > 255 ? "Component exceeds 255 UTF-16 units" : NULL;
}

static bool reserve(struct cc_scratch *s, size_t count, size_t width)
{
    size_t capacity = s->bytes / width;
    if (count <= capacity) {
        return true;
    }
    size_t next = capacity && capacity <= SIZE_MAX / 2 ? capacity * 2 : 256;
    return cc_scratch_grow(s, MAX(count, next), width) != NULL;
}

/* Keep only changes of policy. New directories inherit their nearest
 * existing parent's rules. Matching an existing parent by raw bytes is
 * sufficient because a spelling change is itself a conflict at that level. */
void cc_name_boundary(struct cc_target_names *a, const char *path, enum cc_target_policy policy)
{
    if (!a->boundaries)
        a->boundaries = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    g_hash_table_insert(a->boundaries, g_strdup(path), GINT_TO_POINTER(policy + 1));
}

static enum cc_target_policy below(const struct cc_target_names *a, char *path, size_t end,
                                   enum cc_target_policy policy)
{
    if (!path)
        return policy;
    path[end] = 0;
    gpointer value = g_hash_table_lookup(a->boundaries, path);
    path[end] = '/';
    return value ? (enum cc_target_policy)(GPOINTER_TO_INT(value) - 1) : policy;
}

/* Canonically equivalent combining sequences must first have the same
 * order. A fold can turn a combining mark into a non-combining character. */
static void append_key(GString *key, const char *part, size_t len, enum cc_target_policy policy)
{
    if (policy == CC_EXACT_NAMES) {
        g_string_append_len(key, part, len);
        return;
    }
    if (policy == CC_NORMALIZED_NAMES) {
        g_autofree char *normalized = g_utf8_normalize(part, len, G_NORMALIZE_NFC);
        g_string_append(key, normalized);
        return;
    }
    size_t i = 0;
    while (i < len && (unsigned char)part[i] < 128)
        ++i;
    if (i == len) {
        for (i = 0; i < len; ++i)
            g_string_append_c(key, g_ascii_tolower(part[i]));
        return;
    }
    g_autofree char *decomposed = g_utf8_normalize(part, len, G_NORMALIZE_NFD);
    g_autofree char *fold = g_utf8_casefold(decomposed, -1);
    g_autofree char *normalized = g_utf8_normalize(fold, -1, G_NORMALIZE_NFC);
    g_string_append(key, normalized);
}

static int index_path(struct cc_target_names *a, const char *raw, size_t item, struct cc_error *err)
{
    const size_t start = a->count, bytes = strlen(raw) + 1;
    g_autofree char *prefix = a->boundaries ? g_strdup(raw) : NULL;
    g_autoptr(GString) key = g_string_sized_new(bytes);
    enum cc_target_policy policy = a->policy;
    for (const char *part = raw;;) {
        size_t len = strcspn(part, "/");
        size_t end = (size_t)(part - raw) + len;
        const char *why = restriction(part, len, part == raw, policy);
        if (why) {
            a->count = start;
            if (item != SIZE_MAX) {
                struct problem *issues = a->paths.data;
                issues[item] = (struct problem){why, NULL, end};
            } else if (part == raw && len == strlen(CC_CONTROL) &&
                       !g_ascii_strncasecmp(raw, CC_CONTROL, len)) {
                cc_issue(CC_TARGET_NAME, raw, why);
                return cc_fail(err, "Existing name conflicts with the archive control directory: %s", raw);
            }
            return 0;
        }
        append_key(key, part, len, policy);
        /* Existing parents each have their own visit. Only plans and
         * ledger paths need additional entries for implicit ancestors. */
        if (policy != CC_EXACT_NAMES && (item != SIZE_MAX || !raw[end])) {
            if (a->count == SIZE_MAX || !reserve(&a->components, a->count + 1, sizeof(struct component)))
                return cc_fail(err, "Insufficient scratch space to check target names");
            struct component *rows = a->components.data;
            rows[a->count++] = (struct component){.raw.offset = a->used, .key.offset = a->used + bytes,
                                                 .raw_len = end, .key_len = key->len, .item = item};
        }
        if (!raw[end])
            break;
        g_string_append_c(key, '/');
        policy = below(a, prefix, end, policy);
        part = raw + end + 1;
    }
    if (a->count == start)
        return 0;
    size_t normalized = key->len + 1;
    if (bytes > SIZE_MAX - a->used || normalized > SIZE_MAX - a->used - bytes ||
        !reserve(&a->strings, a->used + bytes + normalized, 1))
        return cc_fail(err, "Insufficient scratch space to check target names");
    char *data = a->strings.data;
    memcpy(data + a->used, raw, bytes);
    memcpy(data + a->used + bytes, key->str, normalized);
    a->used += bytes + normalized;
    return 0;
}

int cc_existing_name(struct cc_target_names *a, const char *path, struct cc_error *err)
{
    return index_path(a, path, SIZE_MAX, err);
}

static int compare_key(const struct component *a, const struct component *b)
{
    if (a->key_len != b->key_len) {
        return a->key_len < b->key_len ? -1 : 1;
    }
    return memcmp(a->key.text, b->key.text, a->key_len);
}

static int compare_prefix(const void *x, const void *y)
{
    const struct component *a = x, *b = y;
    int order = compare_key(a, b);
    if (order) {
        return order;
    }
    if (a->raw_len != b->raw_len) {
        return a->raw_len < b->raw_len ? -1 : 1;
    }
    return memcmp(a->raw.text, b->raw.text, a->raw_len);
}

static void collisions(struct cc_target_names *a)
{
    struct component *rows = a->components.data;
    struct problem *issues = a->paths.data;
    const char *pool = a->strings.data;
    for (size_t i = 0; i < a->count; ++i) {
        rows[i].raw.text = pool + rows[i].raw.offset;
        rows[i].key.text = pool + rows[i].key.offset;
    }
    if (a->count > 1) {
        qsort(rows, a->count, sizeof(*rows), compare_prefix);
    }
    for (size_t i = 0; i < a->count && !cc_cancelled;) {
        size_t end = i + 1;
        while (end < a->count && !compare_key(rows + i, rows + end)) {
            ++end;
        }
        const struct component *first = rows + i, *last = rows + end - 1;
        if (compare_prefix(first, last)) {
            for (size_t j = i; j < end; ++j) {
                const struct component *r = rows + j;
                if (r->item == SIZE_MAX || issues[r->item].why) {
                    continue;
                }
                const struct component *peer = compare_prefix(r, first) ? first : last;
                issues[r->item] = (struct problem){"Case or Unicode normalization conflict",
                                                  peer->raw.text, r->raw_len};
            }
        }
        i = end;
    }
}

/* This is editable review input only. Never change the placement or treat
 * the suggestion as proof of availability on the target. */
static char *suggest(const struct cc_target_names *a, const char *path, size_t end)
{
    g_autofree char *prefix = a->boundaries ? g_strdup(path) : NULL;
    enum cc_target_policy policy = a->policy;
    GString *result = g_string_new(NULL);
    for (const char *p = path; *p;) {
        size_t len = strcspn(p, "/");
        if (p != path) {
            g_string_append_c(result, '/');
        }
        if ((size_t)(p - path) + len == end || restriction(p, len, p == path, policy)) {
            g_autofree char *id = g_compute_checksum_for_data(G_CHECKSUM_SHA256,
                                                              (const guchar *)p, len);
            size_t start = result->len, stem = len;
            /* Preserve a short extension for desktop file associations. */
            while (stem > 1 && len - stem < 15 && g_ascii_isalnum(p[stem - 1])) {
                --stem;
            }
            if (stem > 1 && stem < len && p[stem - 1] == '.') {
                --stem;
            } else {
                stem = len;
            }
            for (size_t i = 0; i < stem && i < 80; ++i) {
                unsigned char c = p[i];
                g_string_append_c(result, g_ascii_isalnum(c) || c == '-' ? c : '_');
            }
            if (result->len == start) {
                g_string_append(result, "item");
            }
            g_string_append_printf(result, "-%.10s", id);
            g_string_append_len(result, p + stem, len - stem);
        } else {
            g_string_append_len(result, p, len);
        }
        p += len;
        if (*p) {
            policy = below(a, prefix, (size_t)(p - path), policy);
            ++p;
        }
    }
    return g_string_free(result, FALSE);
}

static void field(const char *value)
{
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p) {
        if (*p < 32 || *p >= 127 || *p == '%') {
            fprintf(cc_output(), "%%%02X", *p);
        } else {
            fputc(*p, cc_output());
        }
    }
}

int cc_check_names(struct cc_target_names *a, const struct cc_placement *items,
                   const struct cc_placement **list, size_t n,
                   size_t total, const size_t *ids, struct cc_error *err)
{
    if (!a->policy && !a->boundaries) {
        return 0;
    }
    if (!cc_scratch_table(&a->paths, total, sizeof(struct problem))) {
        return cc_fail(err, "Cannot allocate target name checks");
    }
    for (size_t i = 0; i < total; ++i) {
        if (cc_cancelled || index_path(a, list[i]->dest, i, err)) {
            return cc_cancelled ? cc_fail(err, "Name review cancelled") : -1;
        }
    }
    collisions(a);
    const struct problem *issues = a->paths.data;
    size_t problems = 0;
    for (size_t i = 0; i < total && !cc_cancelled; ++i) {
        const struct problem *issue = issues + i;
        if (!issue->why) {
            continue;
        }
        const struct cc_placement *p = list[i];
        const struct cc_origin *o = p->count ? p->origins : NULL;
        bool recorded = i >= n || ids[p - items] != SIZE_MAX;
        g_autofree char *reason = issue->peer ? g_strdup_printf("%s with /%s", issue->why,
                                                               issue->peer) : g_strdup(issue->why);
        g_autofree char *proposal = recorded ? NULL : suggest(a, p->dest, issue->end);
        cc_plan_issue(CC_TARGET_NAME, p->dest, reason, o ? o->uuid : NULL,
                      o ? o->entry.path : NULL, recorded ? CC_ISSUE_RECORDED : CC_ISSUE_RENAME, proposal);
        if (!problems++) {
            cc_fail(err, "%s. Review the affected output names before copying", issue->why);
        }
        if (cc_active_job && cc_issue_preview(problems)) {
            fputs("target-name\t", cc_output());
            field(p->dest);
            fputc('\t', cc_output());
            field(o ? o->entry.path : "");
            fputc('\t', cc_output());
            field(proposal ? proposal : "");
            fputc('\t', cc_output());
            field(reason);
            fputc('\n', cc_output());
        }
    }
    if (cc_cancelled) {
        return cc_fail(err, "Name review cancelled");
    }
    if (problems && cc_active_job) {
        fprintf(cc_output(), "conflicts\t%zu\n", problems);
    }
    return problems ? -1 : 0;
}

void cc_target_names_clear(struct cc_target_names *a)
{
    g_clear_pointer(&a->boundaries, g_hash_table_unref);
    cc_scratch_clear(&a->paths);
    cc_scratch_clear(&a->strings);
    cc_scratch_clear(&a->components);
}
