#include "ccurate/base.h"
#include "ccurate/embedded.h"

#include <errno.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>

/* flock and POSIX byte-range locks are independent on Linux. An OFD
 * lock conflicts with both POSIX and OFD writers, without closing an
 * unrelated reader releasing the protection. Fall back to a conflict
 * probe where the filesystem cannot keep an OFD read lock. */
bool cc_read_guard(int fd)
{
    if (flock(fd, LOCK_SH | LOCK_NB) && errno != ENOTSUP && errno != ENOSYS)
        return false;
    struct flock range = {.l_type = F_RDLCK, .l_whence = SEEK_SET};
#ifdef F_OFD_SETLK
    if (!fcntl(fd, F_OFD_SETLK, &range))
        return true;
    if (errno == EACCES)
        errno = EAGAIN;
    if (errno != EINVAL && errno != ENOTSUP && errno != ENOSYS)
        return false;
#endif
    if (fcntl(fd, F_GETLK, &range))
        return errno == ENOTSUP || errno == ENOSYS || errno == EINVAL;
    if (range.l_type == F_UNLCK)
        return true;
    errno = EAGAIN;
    return false;
}
#endif

_Thread_local atomic_int cc_interrupted;
_Thread_local atomic_int *cc_stop_token;
_Thread_local struct cc_job *cc_active_job;

FILE *cc_output(void)
{
    return cc_active_job && cc_active_job->output ? cc_active_job->output : stdout;
}

/* CLI previews are bounded unless --issues requests the complete stream.
 * The desktop reads details from its private spool instead of duplicating
 * them in the in-memory command response. */
bool cc_issue_preview(size_t number)
{
    FILE *issues = cc_active_job ? cc_active_job->issues : NULL;
    return issues ? issues == cc_output() : number <= 100;
}

/* Independent of the bounded preview. Keep all path bytes reversible,
 * including tabs, newlines and names that are not UTF-8. */
void cc_issue(const char *scope, const char *path, const char *reason)
{
    cc_plan_issue(scope, path, reason, NULL, NULL, NULL, NULL);
}

void cc_plan_issue(const char *scope, const char *path, const char *reason, const char *source,
                   const char *original, const char *kind, const char *proposal)
{
    FILE *out = cc_active_job ? cc_active_job->issues : NULL;
    if (!out)
        return;
    fprintf(out, "issue\t%s", scope);
    const char *fields[] = {path, reason, source ? source : "", original ? original : "",
                            kind, proposal ? proposal : ""};
    /* Keep the public TSV contract. Only the private spool includes actions. */
    unsigned count = kind && out != cc_output() ? 6 : 2;
    for (unsigned i = 0; i < count; ++i) {
        fputc('\t', out);
        for (const unsigned char *p = (const unsigned char *)fields[i]; *p; ++p) {
            if (*p < 32 || *p >= 127 || *p == '%')
                fprintf(out, "%%%02X", *p);
            else
                fputc(*p, out);
        }
    }
    fputc('\n', out);
}

void cc_progress(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    if (cc_active_job && cc_active_job->progress) {
        char line[1024];
        vsnprintf(line, sizeof(line), fmt, args);
        cc_active_job->progress(cc_active_job->context, line);
    } else {
        vfprintf(stderr, fmt, args);
    }
    va_end(args);
}

int cc_fail(struct cc_error *err, const char *fmt, ...)
{
    if (err) {
        va_list args;
        va_start(args, fmt);
        vsnprintf(err->message, sizeof(err->message), fmt, args);
        va_end(args);
    }
    return -1;
}

void cc_entry_clear(struct cc_entry *entry)
{
    if (entry) {
        free(entry->metadata);
        free(entry->path);
        memset(entry, 0, sizeof(*entry));
    }
}

int cc_uuid(char out[37], struct cc_error *err)
{
    unsigned char b[16];
    if (RAND_bytes(b, sizeof(b)) != 1) {
        return cc_fail(err, "Cannot generate a source identifier");
    }
    b[6] = 0x40 | (b[6] & 15);
    b[8] = 0x80 | (b[8] & 63);
    char hex[33];
    cc_hex(b, sizeof(b), hex);
    snprintf(out, 37, "%.8s-%.4s-%.4s-%.4s-%.12s", hex, hex + 8, hex + 12, hex + 16, hex + 20);
    return 0;
}

int cc_sha256(const void *data, size_t length, uint8_t out[32])
{
    unsigned int n;
    return EVP_Digest(data, length, out, &n, EVP_sha256(), NULL) == 1 && n == 32 ? 0 : -1;
}

int cc_hash_fd(int fd, struct cc_key *out, struct cc_error *err)
{
    return cc_hash_observed(fd, out, NULL, err);
}

int cc_hash_observed(int fd, struct cc_key *out, uint8_t *hint, struct cc_error *err)
{
    return cc_hash_stream(fd, out, hint, NULL, NULL, err);
}

int cc_hash_stream(int fd, struct cc_key *out, uint8_t *hint,
                   void (*progress)(void *context, uint64_t bytes), void *context,
                   struct cc_error *err)
{
    return cc_hash_capture(fd, out, hint, progress, context, NULL, err);
}

int cc_hash_capture(int fd, struct cc_key *out, uint8_t *hint,
                    void (*progress)(void *, uint64_t), void *context,
                    void (*observe)(void *, const uint8_t *, size_t), struct cc_error *err)
{
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    struct cc_key key = {0};
    unsigned char buf[65536];
    unsigned char prefix[32];
    size_t kept = 0;
    unsigned int n;
    int rc = -1;
    if (!ctx || EVP_DigestInit_ex(ctx, EVP_sha512(), NULL) != 1) {
        goto crypto_error;
    }
    while (!cc_cancelled) {
        ssize_t got = read(fd, buf, sizeof(buf));
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got < 0) {
            cc_fail(err, "Read failed: %s", strerror(errno));
            goto done;
        }
        if (!got) {
            if (EVP_DigestFinal_ex(ctx, key.sha512, &n) != 1 || n != 64) {
                goto crypto_error;
            }
            *out = key;
            if (hint)
                *hint = kept ? cc_format_hint(prefix, kept) : 0;
            rc = 0;
            goto done;
        }
        if (key.size > UINT64_MAX - (uint64_t)got || EVP_DigestUpdate(ctx, buf, (size_t)got) != 1) {
            goto crypto_error;
        }
        if (observe)
            observe(context, buf, (size_t)got);
        if (hint && kept < sizeof(prefix)) {
            size_t take = sizeof(prefix) - kept;
            if (take > (size_t)got)
                take = (size_t)got;
            memcpy(prefix + kept, buf, take);
            kept += take;
        }
        uint64_t previous = key.size;
        key.size += (uint64_t)got;
        if (progress && (previous >> 20) != (key.size >> 20)) {
            progress(context, key.size);
        }
    }
    cc_fail(err, "Cancelled");
    goto done;
crypto_error:
    cc_fail(err, "SHA-512 calculation failed");
done:
    EVP_MD_CTX_free(ctx);
    return rc;
}

int cc_key_cmp(const struct cc_key *a, const struct cc_key *b)
{
    int rc = memcmp(a->sha512, b->sha512, sizeof(a->sha512));
    return rc ? rc : (a->size > b->size) - (a->size < b->size);
}

char *cc_join(const char *root, const char *rel)
{
    if (!root || !rel) {
        return NULL;
    }
    size_t a = strlen(root), b = strlen(rel);
    if (a > SIZE_MAX - b - 2) {
        return NULL;
    }
    char *result = malloc(a + b + 2);
    if (result) {
        memcpy(result, root, a);
        if (a && root[a - 1] != '/' && b) {
            result[a++] = '/';
        }
        memcpy(result + a, rel, b + 1);
    }
    return result;
}

/* Only attribute names use these rules. A colon in a real file name is legal. */
bool cc_alternate_stream(const void *name, size_t n)
{
    static const char *const prefixes[] = {"user.DosStream.", "user.DosStreamExt."};
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(*prefixes); ++i) {
        size_t length = strlen(prefixes[i]);
        if (n >= length && !memcmp(name, prefixes[i], length))
            return true;
    }
    return false;
}
