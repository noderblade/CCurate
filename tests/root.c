#include "ccurate/root.h"
#include "ccurate/catalog.h"
#include <assert.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *file, const char *content)
{
    FILE *f = fopen(file, "wb");
    assert(f && fputs(content, f) >= 0 && !fclose(f));
}

static struct cc_key lookup(const char *path)
{
    struct cc_error problem = {0};
    struct cc_catalog *catalog;
    struct cc_entry e;
    assert(!cc_catalog_open("index", &catalog, &problem));
    assert(!cc_lookup(catalog, path, &e, &problem) && e.verified);
    struct cc_key key = e.key;
    cc_entry_clear(&e);
    cc_catalog_close(catalog);
    return key;
}

static void interrupt_folder(void *data, const char *line)
{
    bool *swapped = data;
    if (!strstr(line, "folder scan"))
        return;
    if (!swapped)
        cc_cancelled = 1;
    else if (!*swapped) {
        /* Swap an intermediate path. The root and opened directory
         * themselves keep their original timestamps and identities. */
        assert(!rename("disk/base/live", "disk/base/away"));
        assert(!symlink("away", "disk/base/live"));
        *swapped = true;
    }
}

static void folder_guards(void)
{
    const char *folder = "base/live/chosen";
    assert(!mkdir("disk/base", 0700) && !mkdir("disk/base/live", 0700));
    assert(!mkdir("disk/base/live/chosen", 0700));
    put("disk/base/live/chosen/a", "a");
    put("disk/base/live/chosen/b", "b");
    put("disk/outside", "x");
    struct cc_error err = {0};
    struct cc_catalog *old;
    struct cc_root_hint empty = {0}, observed;
    assert(!cc_scan("index", "disk", "Test", "", NULL, 0, true, &err));
    assert(!cc_catalog_open("index", &old, &err));
    const char *root = cc_catalog_info(old)->root;
    struct cc_key first = lookup("base/live/chosen/a");
    put("disk/base/live/chosen/a", "x");
    put("disk/base/live/chosen/b", "a");
    /* A digest found elsewhere or at another name cannot confirm an
     * unknown binding. Both matching names have different bytes. */
    assert(cc_scan_folder("index", old, root, folder, false, &empty, &observed, &err) < 0);
    assert(strstr(err.message, "Cannot verify the original source"));
    put("disk/base/live/chosen/b", "b");
    struct cc_job job = {.progress = interrupt_folder};
    cc_active_job = &job;
    assert(cc_scan_folder("index", old, root, folder, false, &empty, &observed, &err) < 0);
    assert(cc_cancelled);
    cc_cancelled = 0;
    bool swapped = false;
    job.context = &swapped;
    assert(cc_scan_folder("index", old, root, folder, true, &empty, &observed, &err) < 0);
    assert(swapped && strstr(err.message, "Selected folder changed"));
    cc_active_job = NULL;
    assert(!unlink("disk/base/live") && !rename("disk/base/away", "disk/base/live"));
    struct cc_key current = lookup("base/live/chosen/a");
    assert(!cc_key_cmp(&current, &first));
    assert(!cc_scan_folder("index", old, root, folder, false, &empty, &observed, &err));
    cc_catalog_close(old);
    current = lookup("base/live/chosen/a");
    assert(cc_key_cmp(&current, &first));
    assert(!unlink("disk/base/live/chosen/a") && !unlink("disk/base/live/chosen/b"));
    assert(!rmdir("disk/base/live/chosen") && !rmdir("disk/base/live"));
    assert(!rmdir("disk/base") && !unlink("disk/outside") && !unlink("index"));
    puts("Scoped digest evidence, cancellation and parent swap passed");
}

int main(void)
{
    struct cc_root_hint empty = {0}, a = {.volume = "aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa"};
    struct cc_root_hint b = {.volume = "bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb"};
    assert(cc_root_compare(&a, &b) == CC_ROOT_CONFLICT);
    assert(cc_root_compare(&a, &a) == CC_ROOT_UNKNOWN);
    a.birth_ns = 333333;
    assert(cc_root_compare(&a, &a) == CC_ROOT_MATCH);
    b.birth_ns = a.birth_ns;
    assert(cc_root_compare(&a, &b) == CC_ROOT_CONFLICT);
    b = a;
    b.birth_ns++;
    assert(cc_root_compare(&a, &b) == CC_ROOT_CONFLICT);
    assert(cc_root_compare(&a, &empty) == CC_ROOT_UNKNOWN);

    char temp[] = "/tmp/cc-root-XXXXXX";
    assert(mkdtemp(temp) && !chdir(temp) && !mkdir("disk", 0700));
    folder_guards();
    struct cc_error err = {0};
    struct cc_root_hint observed;
    const char *paths[] = {"first"};
    put("disk/first", "1");
    put("disk/second", "2");
    assert(!cc_scan("index", "disk", "Test", "", NULL, 0, true, &err));
    struct cc_key first = lookup("first"), second = lookup("second");
    int fd = open("disk", O_RDONLY | O_DIRECTORY);
    assert(fd >= 0);
    put("disk/first", "3");
    put("disk/second", "4");
    assert(!cc_correct_guarded("index", "disk", paths, 1, &empty, fd, &err));
    struct cc_key current = lookup("first");
    assert(!cc_key_cmp(&current, &first));
    assert(cc_scan_guarded("index", "disk", NULL, NULL, NULL, 0, false, false, &empty, &observed,
                           &err) < 0);
    put("disk/second", "2");
    /* An explicit edit from another project must win over corrections
     * derived from an older catalog, even when the source UUID matches. */
    struct cc_catalog *prior;
    char published[37] = "unchanged";
    assert(!cc_catalog_open("index", &prior, &err));
    assert(!cc_catalog_describe("index", "Another project", NULL, &err));
    assert(cc_correct_open("index", prior, "disk", paths, 1, &empty, fd, published, &err) < 0);
    assert(!*published && strstr(err.message, "replaced"));
    cc_catalog_close(prior);
    current = lookup("first");
    assert(!cc_key_cmp(&current, &first));
    assert(!cc_correct_guarded("index", "disk", paths, 1, &empty, fd, &err));
    current = lookup("first");
    assert(cc_key_cmp(&current, &first));
    first = current;
    current = lookup("second");
    assert(!cc_key_cmp(&current, &second));

    /* A second directory shares a valid content anchor, but a different pinned handle. */
    assert(!rename("disk", "prior") && !mkdir("disk", 0700));
    put("disk/first", "5");
    put("disk/second", "2");
    assert(!cc_correct_guarded("index", "disk", paths, 1, &empty, fd, &err));
    current = lookup("first");
    assert(!cc_key_cmp(&current, &first));
    assert(!close(fd));
    assert(!unlink("disk/first") && !unlink("disk/second") && !rmdir("disk"));
    assert(!unlink("prior/first") && !unlink("prior/second") && !rmdir("prior"));
    assert(!unlink("index") && !chdir("/") && !rmdir(temp));
    puts("Conflicting UUID, unknown binding, independent anchor and mid-job swap passed");
    return 0;
}
