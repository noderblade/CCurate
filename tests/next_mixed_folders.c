/* Optional Files benchmark. Run through tests/mixed_folders.py in a private
 * directory. Replace only directory enumeration when building the fixture. */
#include "engine/catalog/private.h"
#include "engine/session/directory.h"
#include "engine/session/internal.h"

#include <openssl/evp.h>
#include <stdlib.h>
#include <time.h>

static unsigned siblings;

int cc_enumerate(struct cc_builder *b, struct cc_catalog *old, bool force, struct cc_error *err)
{
    (void)old;
    (void)force;
    for (unsigned i = 0; i < siblings; ++i) {
        char name[32], content[32];
        snprintf(name, sizeof(name), "item-%09u", i);
        struct cc_entry e = {.uid = 1000, .gid = 1000, .mode = 0100644};
        e.ctime_ns = e.mtime_ns = e.atime_ns = 1750000000000000000ll + 81937ll * i;
        if (!(i % 50)) {
            e.kind = CC_DIR;
            e.mode = 040755;
        } else {
            e.kind = CC_FILE;
            e.verified = i % 200 != 1;
            int n = snprintf(content, sizeof(content), "same-%05u", i % 16384);
            e.key.size = i % 500 == 2 ? 0 : (uint64_t)n;
            if (e.verified && e.key.size &&
                EVP_Digest(content, (size_t)n, e.key.sha512, NULL, EVP_sha512(), NULL) != 1)
                return cc_fail(err, "Cannot hash synthetic content");
        }
        if (cc_builder_push(b, &e, CC_ROW_NONE, name, err))
            return -1;
    }
    /* Every other folder has one child. Emit children in parent order. */
    for (unsigned i = 0; i < siblings; i += 100) {
        struct cc_entry child = {.kind = CC_FILE, .verified = true, .mode = 0100644};
        if (cc_builder_push(b, &child, i, "child", err))
            return -1;
    }
    return 0;
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + 1e-9 * t.tv_nsec;
}

/* Linux VmHWM describes this executable, excluding the fixture builder. */
static long peak_kib(void)
{
    long peak = 0;
#ifdef __linux__
    FILE *status = fopen("/proc/self/status", "r");
    if (status) {
        char line[256];
        while (fgets(line, sizeof(line), status))
            if (sscanf(line, "VmHWM:%ld", &peak) == 1)
                break;
        fclose(status);
    }
#endif
    return peak;
}

static int pages(struct cc_catalog *catalog, struct cc_error *err)
{
    struct cc_source source = {
        .catalog = catalog, .info = cc_catalog_info(catalog), .uuid = catalog->info.uuid};
    struct cc_project p = {.sources = &source, .count = 1};
    struct cc_directory_cache cache = {0};
    struct cc_job job = {.directory = &cache, .output = stdout};
    const unsigned offsets[] = {0, siblings / 50 - 50, siblings / 2, siblings - 100};
    int rc = cc_plan_check(&p, err);
    cc_active_job = &job;
    for (unsigned rev = 0; !rc && rev < 2; ++rev) {
        for (unsigned i = 0; !rc && i < 4; ++i) {
            double begin = now();
            rc = cc_directory(&p, 0, "", rev ? "-name" : "name", "", offsets[i], 100, err);
            fprintf(stderr, "%.6f ", (now() - begin) * 1000);
        }
    }
    fprintf(stderr, "%ld\n", peak_kib());
    if (!rc && (cache.builds != 1 || cache.hits != 7 || fflush(stdout)))
        rc = cc_fail(err, "Unexpected cache miss or incomplete directory output");
    cc_active_job = NULL;
    cc_directory_clear(&cache);
    cc_scratch_clear(&p.key_table);
    return rc;
}

int main(int argc, char **argv)
{
    uint64_t count;
    if (argc != 3 || (strcmp(argv[1], "build") && strcmp(argv[1], "pages")) ||
        cc_decimal(argv[2], &count) || count < 5000 || count > 1000000 || count % 1000) {
        fprintf(stderr, "Expected build|pages and 5000..1000000 siblings in multiples of 1000\n");
        return EXIT_FAILURE;
    }
    siblings = (unsigned)count;
    bool build = !strcmp(argv[1], "build");
    struct cc_error err = {0};
    struct cc_catalog *catalog = NULL;
    if (build && (mkdir("fixture", 0700) || mkdir("fixture/input", 0700))) {
        perror("Expected a fresh temporary directory");
        return EXIT_FAILURE;
    }
    int rc =
        build ? cc_scan("fixture/catalog.cci", "fixture/input", "mixed", NULL, NULL, 0, true, &err)
              : 0;
    if (!rc)
        rc = cc_catalog_browse("fixture/catalog.cci", &catalog, &err);
    if (!rc && (catalog->disk.root_count != siblings || catalog->info.dirs != siblings / 50 ||
                catalog->info.rows != siblings + siblings / 100 ||
                catalog->info.unverified != siblings / 200))
        rc = cc_fail(&err, "Incorrect mixed folder fixture");
    if (!rc)
        rc = build ? cc_catalog_verify(catalog, &err) : pages(catalog, &err);
    cc_catalog_close(catalog);
    if (rc)
        fprintf(stderr, "Mixed folders failed. %s\n", err.message);
    return rc ? EXIT_FAILURE : EXIT_SUCCESS;
}
