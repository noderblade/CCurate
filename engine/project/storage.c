#include "approval.h"
#include <errno.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_FIELD (16u * 1024u * 1024u)
static const unsigned char magic[8] = {'C', 'C', 'P', 'R', 'O', 'J', 2, 0};

char *cc_canonical(const char *path)
{
    if (!path || !*path)
        return NULL;
    char *result = realpath(path, NULL);
    if (result || errno != ENOENT)
        return result;
    const char *leaf = strrchr(path, '/');
    char *parent = leaf ? strndup(path, leaf - path + 1) : strdup(".");
    char *dir = parent ? realpath(parent, NULL) : NULL;
    free(parent);
    const char *base = leaf ? leaf + 1 : path;
    if (dir && cc_valid_path(base))
        result = cc_join(dir, base);
    free(dir);
    return result;
}
bool cc_under(const char *root, const char *path)
{
    if (!root || !*root || !path)
        return false;
    size_t n = strlen(root);
    return !strncmp(root, path, n) && (root[n - 1] == '/' || !path[n] || path[n] == '/');
}

/* The lock survives replacement of the actual file. Never unlink a live lock. */
int cc_guard(const char *key, bool exclusive, struct cc_error *err)
{
    char dir[96], name[65];
    uint8_t digest[32];
    struct stat st;
    snprintf(dir, sizeof(dir), "/tmp/ccurate-%lu", (unsigned long)geteuid());
    if (cc_sha256(key, strlen(key), digest) || (mkdir(dir, 0700) && errno != EEXIST))
        return cc_fail(err, "Cannot create lock directory");
    int root = open(dir, O_DIRECTORY | O_NOFOLLOW | O_RDONLY | O_CLOEXEC);
    if (root < 0 || fstat(root, &st) || st.st_uid != geteuid() || (st.st_mode & 077)) {
        if (root >= 0)
            close(root);
        return cc_fail(err, "Unsafe lock directory");
    }
    cc_hex(digest, sizeof(digest), name);
    int fd = openat(root, name, O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
    close(root);
    if (fd < 0 || flock(fd, (exclusive ? LOCK_EX : LOCK_SH) | LOCK_NB)) {
        if (fd >= 0)
            close(fd);
        return cc_fail(err, "Resource busy or lock unavailable: %s", key);
    }
    return fd;
}

void cc_project_close(struct cc_project *p)
{
    cc_forget(p);
    free(p->name);
    free(p->layout);
    free(p->notes);
    for (size_t i = 0; i < p->count; i++) {
        struct cc_source *s = &p->sources[i];
        if (s->catalog)
            cc_catalog_close(s->catalog);
        free(s->uuid);
        free(s->token);
        free(s->file);
        free(s->binding);
        free(s->label);
    }
    free(p->sources);
    for (size_t i = 0; i < p->n_stamps; i++) {
        free(p->stamps[i].label);
        free(p->stamps[i].root);
        free(p->stamps[i].token);
    }
    free(p->stamps);
    for (size_t i = 0; i < p->n; i++) {
        cc_drop_facts(&p->items[i]);
        free(p->items[i].path);
        free(p->items[i].dest);
    }
    free(p->items);
    free(p->index);
    *p = (struct cc_project){0};
}

struct stream {
    FILE *f;
    EVP_MD_CTX *ctx;
    uint64_t left;
    bool writing;
};

static int block(struct stream *s, void *data, size_t n)
{
    if (n > s->left)
        return -1;
    s->left -= n;
    if (s->writing) {
        if (fwrite(data, 1, n, s->f) != n)
            return -1;
    } else if (fread(data, 1, n, s->f) != n)
        return -1;
    return EVP_DigestUpdate(s->ctx, data, n) == 1 ? 0 : -1;
}

static int number(struct stream *s, uint64_t *v, unsigned n)
{
    uint8_t bytes[8];
    if (s->writing)
        for (unsigned i = 0; i < n; ++i)
            bytes[i] = (uint8_t)(*v >> (8 * i));
    if (block(s, bytes, n))
        return -1;
    if (!s->writing) {
        *v = 0;
        for (unsigned i = 0; i < n; ++i)
            *v |= (uint64_t)bytes[i] << (8 * i);
    }
    return 0;
}

static int field(struct stream *s, char **v)
{
    uint64_t n = s->writing ? strlen(*v) : 0;
    if (n > MAX_FIELD || number(s, &n, 4) || n > MAX_FIELD || n > s->left)
        return -1;
    if (!s->writing) {
        *v = malloc(n + 1);
        if (!*v)
            return -1;
        (*v)[n] = 0;
    }
    return block(s, *v, n) || memchr(*v, 0, n) ? -1 : 0;
}

static int scalar(struct stream *s, uint32_t *value)
{
    uint64_t v = *value;
    if (number(s, &v, 4))
        return -1;
    *value = v;
    return 0;
}

static int timestamp(struct stream *s, int64_t *value)
{
    uint64_t v = (uint64_t)*value;
    if (number(s, &v, 8))
        return -1;
    *value = (int64_t)v;
    return 0;
}

static int hints(struct stream *s, struct cc_source *a)
{
    uint64_t n = s->writing ? strnlen(a->volume, sizeof(a->volume)) : 0;
    if (number(s, &n, 1) || n >= sizeof(a->volume) || block(s, a->volume, n) ||
        memchr(a->volume, 0, n) || timestamp(s, &a->root_birth_ns))
        return -1;
    a->volume[n] = 0;
    return 0;
}

static int mark_stamps(struct cc_project *p, const struct cc_selection *a)
{
    for (uint32_t j = 0; j < a->n_facts; j++) {
        if (!a->facts || a->facts[j].stamp >= p->n_stamps)
            return -1;
        p->stamps[a->facts[j].stamp].stored = 1;
    }
    return 0;
}

/* Compact the approval registry on each rewrite. A deleted decision must
 * leave no unreachable source descriptions in the portable file. */
static int registry(struct stream *s, struct cc_project *p)
{
    uint64_t count = 0;
    if (s->writing) {
        for (size_t i = 0; i < p->n_stamps; i++)
            p->stamps[i].stored = 0;
        for (size_t i = 0; i < p->n; i++)
            if (mark_stamps(p, p->items + i))
                return -1;
        if (p->edit.op == CC_EDIT_RESTORE)
            for (size_t i = 0; i < p->edit.n; i++)
                if (mark_stamps(p, p->edit.saved + i))
                    return -1;
        for (size_t i = 0; i < p->n_stamps; i++)
            if (p->stamps[i].stored)
                p->stamps[i].stored = ++count;
    }
    if (number(s, &count, 4) || count > s->left / 51 || count > SIZE_MAX / sizeof(*p->stamps))
        return -1;
    if (!s->writing && count) {
        p->stamps = calloc(count, sizeof(*p->stamps));
        if (!p->stamps)
            return -1;
        p->n_stamps = count;
    }
    for (size_t i = 0; i < p->n_stamps; i++) {
        struct cc_stamp *stamp = p->stamps + i;
        if (s->writing && !stamp->stored)
            continue;
        uint64_t id = stamp->source;
        if (number(s, &id, 2) || id >= p->count || field(s, &stamp->token) ||
            strlen(stamp->token) != 36 || field(s, &stamp->label) || field(s, &stamp->root) ||
            !*stamp->root)
            return -1;
        stamp->source = id;
    }
    return 0;
}

/* Each approval reuses the planned key, kind and first path. Every
 * additional occurrence stores one small reference and its own alias. */
static int approval(struct stream *s, struct cc_project *p, struct cc_selection *a, bool required)
{
    uint32_t count = a->n_facts;
    if (scalar(s, &count) || (!count && required) || count > s->left / 53 ||
        (count > 1 && (a->kind != CC_FILE || !a->key.size)))
        return -1;
    if (!s->writing && count) {
        a->facts = calloc(count, sizeof(*a->facts));
        if (!a->facts)
            return -1;
        a->n_facts = count;
    }
    for (uint32_t i = 0; i < count; i++) {
        struct cc_fact *f = &a->facts[i];
        uint32_t id = s->writing ? p->stamps[f->stamp].stored : 0;
        if (scalar(s, &id) || !id || id > p->n_stamps)
            return -1;
        if (!s->writing)
            f->stamp = id - 1;
        const struct cc_stamp *stamp = &p->stamps[f->stamp];
        uint64_t flags = f->meta_flags;
        if ((!i && stamp->source != a->source) ||
            (i && (field(s, &f->alias) || !cc_valid_path(f->alias) ||
                   (stamp->source == a->source && !strcmp(a->path, f->alias)))) ||
            number(s, &flags, 1) || flags > (CC_META_PARTIAL | CC_META_LOCAL_OWNER) ||
            (!i && (flags & CC_META_PARTIAL)) || scalar(s, &f->mode) ||
            (a->kind == CC_FILE ? !S_ISREG(f->mode) : !S_ISDIR(f->mode)) || scalar(s, &f->uid) ||
            scalar(s, &f->gid) || timestamp(s, &f->mtime_ns) || timestamp(s, &f->atime_ns) ||
            timestamp(s, &f->ctime_ns) || timestamp(s, &f->btime_ns) ||
            scalar(s, &f->metadata_size) || f->metadata_size > MAX_FIELD ||
            f->metadata_size > s->left)
            return -1;
        f->meta_flags = flags;
        if (f->metadata_size) {
            if (!s->writing)
                f->metadata = malloc(f->metadata_size);
            struct cc_entry entry = {.metadata = f->metadata, .metadata_size = f->metadata_size};
            if (!f->metadata || block(s, f->metadata, f->metadata_size) ||
                !cc_metadata_valid(&entry))
                return -1;
        }
    }
    return 0;
}

static int selection(struct stream *s, struct cc_selection *a, struct cc_project *p, bool required)
{
    uint64_t id = a->source, k = a->kind;
    if (number(s, &id, 4) || id >= p->count || number(s, &k, 1) || (k != CC_FILE && k != CC_DIR) ||
        field(s, &a->path) || !cc_valid_path(a->path) || field(s, &a->dest) ||
        !cc_valid_path(a->dest) || number(s, &a->key.size, 8) || block(s, a->key.sha512, 64))
        return -1;
    a->source = id;
    a->kind = k;
    return approval(s, p, a, required);
}

static int payload(struct stream *s, struct cc_project *p)
{
    uint64_t count = p->count, n = p->n, approved = p->approved;
    unsigned char head[8];
    memcpy(head, magic, 8);
    if (block(s, head, 8) || memcmp(head, magic, 8) || field(s, &p->name) || !*p->name ||
        field(s, &p->layout) || field(s, &p->notes) || block(s, p->archive, 37) || p->archive[36] ||
        block(s, p->revision, 37) || p->revision[36] || !p->revision[0] ||
        number(s, &approved, 1) || approved > 1 || number(s, &count, 4) || count > 65535 ||
        number(s, &n, 8) || n > SIZE_MAX / sizeof(*p->items) || n > s->left / 88 ||
        count > s->left / 92 || (approved && !n))
        return -1;
    if (!s->writing) {
        p->sources = calloc(count, sizeof(*p->sources));
        p->items = calloc(n, sizeof(*p->items));
        if ((count && !p->sources) || (n && !p->items))
            return -1;
        p->n = p->capacity = n;
        p->count = count;
        p->approved = approved;
    }
    for (size_t i = 0; i < count; i++) {
        struct cc_source *a = &p->sources[i];
        if (field(s, &a->uuid) || field(s, &a->token) || field(s, &a->file) ||
            field(s, &a->binding) || field(s, &a->label) || hints(s, a) || strlen(a->uuid) != 36 ||
            strlen(a->token) != 36 || *a->file != '/' || (*a->binding && *a->binding != '/'))
            return -1;
        for (size_t j = 0; j < i; ++j)
            if (!strcmp(a->uuid, p->sources[j].uuid))
                return -1;
    }
    if (registry(s, p))
        return -1;
    for (size_t i = 0; i < n; i++)
        if (selection(s, p->items + i, p, approved))
            return -1;
    struct cc_delta *d = &p->edit;
    uint64_t op = d->op, redo = d->redo, entries = d->n;
    if (number(s, &op, 1) || op > CC_EDIT_RENAME || number(s, &redo, 1) || redo > 1 ||
        number(s, &entries, 8) || entries > s->left / 8 ||
        entries > SIZE_MAX / sizeof(*d->saved) - n || (!op != !entries))
        return -1;
    if (!entries)
        return 0;
    if (!s->writing) {
        d->op = op;
        d->redo = redo;
        d->n = entries;
        d->positions = calloc(entries, sizeof(*d->positions));
        if (op != CC_EDIT_DROP)
            d->saved = calloc(entries, sizeof(*d->saved));
        if (!d->positions || (op != CC_EDIT_DROP && !d->saved))
            return -1;
    }
    for (size_t i = 0; i < entries; i++) {
        uint64_t index = d->positions[i];
        if (number(s, &index, 8) || index >= n + (op == CC_EDIT_RESTORE ? entries : 0) ||
            (i && index <= d->positions[i - 1]))
            return -1;
        d->positions[i] = index;
        if (op == CC_EDIT_RESTORE && selection(s, d->saved + i, p, false))
            return -1;
        if (op == CC_EDIT_RENAME &&
            (field(s, &d->saved[i].dest) || !cc_valid_path(d->saved[i].dest)))
            return -1;
    }
    return 0;
}

static int codec(FILE *file, bool write_mode, uint64_t length, struct cc_project *p)
{
    unsigned char checksum[32], expected[32];
    unsigned int n = 0;
    struct stream s = {file, EVP_MD_CTX_new(), length, write_mode};
    int rc = -1;
    if (s.ctx && EVP_DigestInit_ex(s.ctx, EVP_sha256(), NULL) == 1 && !payload(&s, p) &&
        EVP_DigestFinal_ex(s.ctx, checksum, &n) == 1 && n == 32) {
        if (write_mode)
            rc = fwrite(checksum, 1, n, file) == n ? 0 : -1;
        else if (!s.left && fread(expected, 1, n, file) == n && !memcmp(expected, checksum, n) &&
                 fgetc(file) == EOF && !ferror(file))
            rc = 0;
    }
    if (!rc && !write_mode)
        memcpy(p->prior, checksum, 32);
    EVP_MD_CTX_free(s.ctx);
    return rc;
}

int cc_project_read(const char *file, struct cc_project *p, struct cc_error *err)
{
    struct stat st;
    int fd = open(file, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "rb");
    if (!f) {
        if (fd >= 0)
            close(fd);
        return cc_fail(err, "Cannot open project: %s", file);
    }
    int bad = fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 32 ||
              codec(f, false, st.st_size - 32, p);
    fclose(f);
    if (bad)
        return cc_fail(err, "Invalid project structure or checksum: %s", file);
    return cc_plan_check(p, err);
}

/* A cooperating writer holds the path lock. Also reject an unexpected
 * replacement by a second, non-cooperating process during a long scan. */
static bool original_file(const char *file, const uint8_t prior[32])
{
    int fd = open(file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return false;
    struct stat st;
    uint8_t digest[32];
    bool same = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size >= 32 &&
                pread(fd, digest, 32, st.st_size - 32) == 32 && !memcmp(digest, prior, 32);
    close(fd);
    return same;
}

int cc_project_store(const char *file, struct cc_project *p, bool create, struct cc_error *err)
{
    char *tmp = NULL, *dir = strdup(file);
    if (!dir || !strrchr(dir, '/') || asprintf(&tmp, "%s.new.XXXXXX", file) < 0) {
        free(dir);
        return cc_fail(err, "Invalid project location");
    }
    strrchr(dir, '/')[1] = 0;
    int parent = open(dir, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
    free(dir);
    int fd = parent < 0 ? -1 : mkstemp(tmp);
    FILE *f = fd < 0 ? NULL : fdopen(fd, "wb");
    int rc = -1;
    if (f) {
        int bad = codec(f, true, UINT64_MAX, p) || fflush(f) || fsync(fd) || cc_cancelled;
        if (fclose(f))
            bad = 1;
        if (!bad && !create && !original_file(file, p->prior)) {
            cc_fail(err, "Project replaced during operation. Reopen to review changes");
            bad = 1;
        }
        if (!bad && (create ? link(tmp, file) : rename(tmp, file)) == 0) {
            if (create)
                unlink(tmp);
            rc = fsync(parent) ? cc_fail(err, "Project published but durability uncertain") : 0;
        }
    } else if (fd >= 0)
        close(fd);
    if (rc && !err->message[0])
        cc_fail(err, "Project write failed: %s", strerror(errno));
    if (fd >= 0)
        unlink(tmp);
    if (parent >= 0)
        close(parent);
    free(tmp);
    return rc;
}
