#include "move_note.h"
#ifndef _WIN32
#include "ccurate/embedded.h"
#include "ccurate/project.h"
#if defined(__linux__) || defined(__APPLE__)
#include <sys/xattr.h>
#endif

/* A nonempty item can be reconciled by verifying its recorded content.
 * For empty trees keep a separate, durable witness across the rename.
 * Never persist device or inode numbers. Create both attributes exclusively. */
#define NOTE "user.ccurate.relocation"
#define TAG "user.ccurate.moving."
enum { MAGIC = 0, ARCHIVE = 8, NONCE = 44, LEDGER = 80, PATHS = 112, SUM = 32, LIMIT = 65536 };

static ssize_t get(int fd, const char *name, void *data, size_t size)
{
#ifdef __linux__
    return fgetxattr(fd, name, data, size);
#elif defined(__APPLE__)
    return fgetxattr(fd, name, data, size, 0, 0);
#else
    (void)fd; (void)name; (void)data; (void)size;
    errno = ENOTSUP;
    return -1;
#endif
}

static int create(int fd, const char *name, const void *data, size_t size)
{
#ifdef __linux__
    return fsetxattr(fd, name, data, size, XATTR_CREATE);
#elif defined(__APPLE__)
    return fsetxattr(fd, name, data, size, 0, XATTR_CREATE);
#else
    (void)fd; (void)name; (void)data; (void)size;
    return -1;
#endif
}

static int drop(int fd, const char *name)
{
#ifdef __linux__
    return fremovexattr(fd, name);
#elif defined(__APPLE__)
    return fremovexattr(fd, name, 0);
#else
    (void)fd; (void)name;
    return -1;
#endif
}

static bool absent(void)
{
#ifdef __APPLE__
    return errno == ENOATTR;
#else
    return errno == ENODATA;
#endif
}

bool cc_move_outstanding(int control)
{
    if (control < 0)
        return false;
    ssize_t n = get(control, NOTE, NULL, 0);
    return n >= 0 || (!absent() && errno != ENOTSUP && errno != ENOSYS);
}

static void marker(struct cc_move_note *note)
{
    memcpy(note->marker, TAG, sizeof(TAG) - 1);
    memcpy(note->marker + sizeof(TAG) - 1, note->data + NONCE, 36);
    note->marker[sizeof(TAG) - 1 + 36] = 0;
}

/* Magic, archive UUID, random marker UUID, starting ledger digest, two
 * terminated path byte strings, SHA-256 of all preceding fields. */
int cc_move_begin(const struct cc_book *book, int item, const char *from, const char *to,
                  struct cc_move_note *note, struct cc_error *err)
{
    char uuid[37];
    size_t a = strlen(from) + 1, b = strlen(to) + 1;
    if (a > LIMIT || b > LIMIT || PATHS + a + b + SUM > LIMIT || cc_uuid(uuid, err))
        return cc_fail(err, "Cannot prepare the interrupted move record");
    size_t len = PATHS + a + b;
    char *buf = malloc(len + SUM);
    if (!buf)
        return cc_fail(err, "Cannot allocate the move record");
    *note = (struct cc_move_note){.data = buf, .size = len + SUM, .from = from, .to = to};
    memcpy(buf + MAGIC, "CCMOVE01", 8);
    memcpy(buf + ARCHIVE, book->uuid, 36);
    memcpy(buf + NONCE, uuid, 36);
    memcpy(buf + LEDGER, book->digest, 32);
    memcpy(buf + PATHS, from, a);
    memcpy(buf + PATHS + a, to, b);
    marker(note);
    if (cc_sha256(buf, len, (uint8_t *)buf + len) ||
        create(book->control, NOTE, buf, note->size))
        return cc_fail(err, "Cannot record an empty move. Check free space and writable "
                            "extended attributes on the archive control directory");
    if (cc_sync(book->control) || create(item, note->marker, buf + len, SUM)) {
        bool clear = !drop(book->control, NOTE) && !cc_sync(book->control);
        return cc_fail(err, clear ? "Cannot mark this empty item. Check writable user attributes"
                                  : "Review interrupted move before continuing");
    }
    if (cc_sync(item))
        return cc_fail(err, "Cannot synchronize the marker. Review interrupted move");
    return 0;
}

int cc_move_read(const struct cc_book *book, struct cc_move_note *note, struct cc_error *err)
{
    ssize_t n = get(book->control, NOTE, NULL, 0);
    if (n < 0 && absent())
        return cc_fail(err, "No interrupted empty move in this archive");
    if (n < PATHS + 4 + SUM || n > LIMIT)
        return cc_fail(err, "Missing or unreadable move record. Keep both paths for inspection");
    char *buf = malloc((size_t)n);
    uint8_t digest[SUM];
    size_t len = (size_t)n - SUM;
    if (!buf || get(book->control, NOTE, buf, (size_t)n) != n ||
        memcmp(buf, "CCMOVE01", 8) || memcmp(buf + ARCHIVE, book->uuid, 36) ||
        cc_sha256(buf, len, digest) || memcmp(buf + len, digest, SUM) ||
        memchr(buf + NONCE, 0, 36) || buf[len - 1])
        goto bad;
    char *from = buf + PATHS;
    char *to = from + strlen(from) + 1;
    if (to >= buf + len || to + strlen(to) + 1 != buf + len ||
        !cc_safe_dest(from) || !cc_safe_dest(to) || cc_under(from, to) || cc_under(to, from))
        goto bad;
    bool committed = memcmp(buf + LEDGER, book->digest, 32) != 0;
    const struct cc_event *event = book->last_event;
    if (committed && (!event || event->end != book->end || strcmp(event->from, from) ||
                      strcmp(event->to, to) || memcmp(buf + LEDGER, book->previous_digest, SUM)))
        goto bad;
    *note = (struct cc_move_note){.data = buf, .size = (size_t)n, .from = from, .to = to,
                                  .committed = committed};
    marker(note);
    return 0;
bad:
    free(buf);
    return cc_fail(err, "The move record conflicts with this archive. Keep both paths for inspection");
}

int cc_move_marked(int item, const struct cc_move_note *note)
{
    char digest[SUM];
    ssize_t n = get(item, note->marker, digest, SUM);
    if (n < 0 && absent())
        return 0;
    return n == SUM && !memcmp(digest, note->data + note->size - SUM, SUM) ? 1 : -1;
}

/* Verify all original attributes plus exactly this marker. The transient
 * view is never written to the ledger or returned to the user. */
int cc_move_verify(int root, const char *path, const struct cc_entry *record,
                   const struct cc_move_note *note, struct cc_error *err)
{
    if (!note)
        return cc_verify_path(root, path, record, true, err);
    struct cc_entry copy = *record;
    size_t attrs = cc_attribute_size(record), name = strlen(note->marker);
    if (attrs > SIZE_MAX - 8 - name - SUM)
        return cc_fail(err, "Oversized metadata on the moving item");
    copy.meta_flags &= ~CC_META_EXTENDED;
    copy.metadata_size = attrs + 8 + name + SUM;
    copy.metadata = calloc(1, copy.metadata_size);
    if (!copy.metadata)
        return cc_fail(err, "Cannot allocate moving item metadata");
    if (attrs)
        memcpy(copy.metadata, record->metadata, attrs);
    uint8_t *extra = copy.metadata + attrs;
    extra[0] = (uint8_t)name;
    extra[4] = SUM;
    memcpy(extra + 8, note->marker, name);
    memcpy(extra + 8 + name, note->data + note->size - SUM, SUM);
    int rc = cc_verify_path(root, path, &copy, true, err);
    free(copy.metadata);
    return rc;
}

int cc_move_finish(struct cc_book *book, int item, const struct cc_move_note *note, bool marked,
                   struct cc_error *err)
{
    char *buf = malloc(note->size);
    bool same = buf && get(book->control, NOTE, buf, note->size) == (ssize_t)note->size &&
                !memcmp(buf, note->data, note->size);
    free(buf);
    if (!same || cc_book_check(book, err) ||
        (marked && (cc_move_marked(item, note) != 1 || drop(item, note->marker))) ||
        cc_sync(item) || drop(book->control, NOTE) || cc_sync(book->control))
        return cc_fail(err, "Move cleanup interrupted. Review interrupted move before continuing");
    return 0;
}
#endif
