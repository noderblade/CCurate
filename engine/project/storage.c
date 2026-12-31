#include "ccurate/project.h"
#include <errno.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_FIELD (16u * 1024u * 1024u)
static const unsigned char magic[8] = {'C', 'C', 'P', 'R', 'O', 'J', 1, 0};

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
    for (size_t i = 0; i < p->n; i++) {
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

static int selection(struct stream *s, struct cc_selection *a, size_t count)
{
    uint64_t id = a->source, k = a->kind;
    if (number(s, &id, 4) || id >= count || number(s, &k, 1) || (k != CC_FILE && k != CC_DIR) ||
        field(s, &a->path) || !cc_valid_path(a->path) || field(s, &a->dest) ||
        !cc_valid_path(a->dest) || number(s, &a->key.size, 8) || block(s, a->key.sha512, 64))
        return -1;
    a->source = id;
    a->kind = k;
    return 0;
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
            field(s, &a->binding) || field(s, &a->label) || strlen(a->uuid) != 36 ||
            strlen(a->token) != 36 || *a->file != '/' || (*a->binding && *a->binding != '/'))
            return -1;
        for (size_t j = 0; j < i; ++j)
            if (!strcmp(a->uuid, p->sources[j].uuid))
                return -1;
    }
    for (size_t i = 0; i < n; i++)
        if (selection(s, p->items + i, count))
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
        if (op == CC_EDIT_RESTORE && selection(s, d->saved + i, count))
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
