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
