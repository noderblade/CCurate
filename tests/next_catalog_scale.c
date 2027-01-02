/*
 * Synthetic storage benchmark. Replace only directory enumeration with a
 * reproducible input stream. No fixture files or live I/O are timed.
 * make cli
 * cc -O2 -std=c11 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -Iinclude \
 *    tests/next_catalog_scale.c out/libccurate.a -lcrypto -lzstd -lm -o /tmp/catalog-scale
 * /tmp/catalog-scale 17000000 10
 * The optional second argument runs the production merge over independent
 * handles of one file. It measures full overlap. Set CC_BENCH_USAGE=1 for
 * exact usage totals, chart payloads and an isolated last-row selection.
 * Set CC_BENCH_WALK=1 too for a byte-for-byte comparison with a filtered
 * traversal over the same publications (the fixture has no rejections).
 */
#include "../engine/catalog/private.h"
#include "../engine/session/directory.h"
#include "../engine/session/internal.h"
#include "../engine/session/search.h"
#include "ccurate/project.h"
#include <openssl/evp.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static unsigned rows, volume;
static bool force_ties, repeated;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static int fill(unsigned i, struct cc_entry *e, char name[64])
{
    int n = snprintf(name, 64, "DSC_%09u.ARW", i);
    e->kind = CC_FILE;
    e->verified = true;
    e->mode = 0100644;
    e->uid = e->gid = 1000;
    e->ctime_ns = e->atime_ns = e->mtime_ns = 1750000000000000000ll + 81937ll * i;
    e->key.size = i == 0 ? 1ull << 34 : (uint64_t)n;
    if (EVP_Digest(name, (size_t)n, e->key.sha512, NULL, EVP_sha512(), NULL) != 1) {
        return -1;
    }
    if (force_ties) {
        memset(e->key.sha512, 0xa5, 8);
    }
    return 0;
}

int cc_enumerate(struct cc_builder *b, struct cc_catalog *old, bool force, struct cc_error *err)
{
    (void)old;
    (void)force;
    for (unsigned i = 0; i < rows; ++i) {
        char name[64];
        struct cc_entry e = {0};
        /* Volumes share the first half, then contribute disjoint content. */
        unsigned serial = i < rows / 2 ? i : i + volume * rows;
        /* The closeout workload stores five distinct names per payload.
         * All payloads have the same size, including the first group. */
        if (fill(repeated ? serial / 5 : serial, &e, name))
            return -1;
        if (repeated) {
            e.key.size = (uint64_t)snprintf(name, sizeof(name), "DSC_%09u.ARW", serial);
            e.uid = geteuid();
            e.gid = getegid();
        }
        if (cc_builder_push(b, &e, CC_ROW_NONE, name, err)) {
            return -1;
        }
    }
    return 0;
}

/* Deliberately artificial routing prefixes exercise tied boundaries over
 * several pages and the previous-page branch on a partial final page. */
static int test_tied_fences(struct cc_error *err)
{
    unsigned requested = rows;
    struct cc_catalog *catalog = NULL;
    int rc = -1;
    rows = 1025;
    force_ties = true;
    if (cc_scan("ties", "input", "ties", NULL, NULL, 0, true, err) ||
        cc_catalog_browse("ties", &catalog, err)) {
        goto done;
    }
    for (unsigned i = 0; i < rows; ++i) {
        char name[64];
        struct cc_entry e = {0};
        struct cc_group g;
        uint64_t row;
        if (fill(i, &e, name) || cc_find(catalog, &e.key, &g, err) ||
            cc_occurrence(catalog, &g, 0, &row, err) || row != i) {
            goto done;
        }
        e.key.sha512[63] ^= 1;
        if (cc_find(catalog, &e.key, &g, err) != 1) {
            goto done;
        }
    }
    if (!catalog->fences || catalog->names) {
        cc_fail(err, "Digest lookups loaded unrelated name routes");
        goto done;
    }
    cc_catalog_close(catalog);
    catalog = NULL;
    if (cc_catalog_browse("ties", &catalog, err))
        goto done;
    for (unsigned i = 0; i < rows; ++i) {
        char name[64];
        struct cc_entry e = {0}, actual = {0};
        if (fill(i, &e, name) || cc_lookup(catalog, name, &actual, err))
            goto done;
        bool match = !strcmp(actual.path, name) &&
                     !memcmp(actual.key.sha512, e.key.sha512, sizeof(e.key.sha512));
        cc_entry_clear(&actual);
        if (!match) {
            cc_fail(err, "Name lookup did not preserve the full digest");
            goto done;
        }
    }
    if (!catalog->names || catalog->fences) {
        cc_fail(err, "Name lookups loaded unrelated digest routes");
        goto done;
    }
    rc = 0;
done:
    cc_catalog_close(catalog);
    unlink("ties");
    force_ties = false;
    rows = requested;
    return rc;
}

static int compare_latency(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static int probes(struct cc_catalog *catalog, struct cc_error *err)
{
    unsigned n = 100000;
    double *latency = calloc(n, sizeof(*latency));
    struct cc_key *keys = calloc(n, sizeof(*keys));
    int rc = -1;
    if (!latency || !keys) {
        goto done;
    }
    for (unsigned i = 0; i < n; ++i) {
        char name[64];
        struct cc_entry e = {0};
        if (fill((unsigned)(((uint64_t)i * 358043) % rows), &e, name)) {
            goto done;
        }
        keys[i] = e.key;
    }
    for (int miss = 0; miss <= 1; ++miss) {
        double sum = 0;
        for (unsigned i = 0; i < n; ++i) {
            struct cc_group g;
            if (miss) {
                /* Exercise an equal prefix down to the final digest byte. */
                keys[i].sha512[63] ^= 1;
            }
            double start = now();
            int found = cc_find(catalog, keys + i, &g, err);
            latency[i] = (now() - start) * 1e6;
            if (found != miss || (!miss && (g.count != 1 || cc_key_cmp(keys + i, &g.key)))) {
                goto done;
            }
            sum += latency[i];
        }
        qsort(latency, n, sizeof(*latency), compare_latency);
        printf("warm digest %s n=%u mean=%.2fus p50=%.2fus p95=%.2fus p99=%.2fus\n",
               miss ? "miss" : "hit", n, sum / n, latency[n / 2 - 1], latency[95 * n / 100 - 1],
               latency[99 * n / 100 - 1]);
    }
    rc = 0;
done:
    free(keys);
    free(latency);
    return rc;
}

/* One latency sample includes all requested catalogs and row materialization.
 * Misses share every byte except the last with a real digest or basename. */
static int lookup_queries(struct cc_source *sources, unsigned count, bool independent,
                          struct cc_error *err)
{
    for (unsigned by_path = 0; by_path <= 1; ++by_path) {
        double latency[2][4000];
        unsigned probes_per_kind = getenv("CC_WORKSPACE_PROFILE") ? 5000 : 1000;
        unsigned n[2] = {0, 0};
        uint32_t seed = 0x5ca1e;
        for (unsigned i = 0; i < probes_per_kind; ++i) {
            seed = seed * 1664525u + 1013904223u;
            unsigned id = independent ? seed % rows : (unsigned)(((uint64_t)i * 358043) % rows);
            unsigned origin = independent && id >= rows / 2 ? (i / 5) % count : 0;
            int miss = i % 5 == 4;
            char name[64];
            struct cc_entry wanted = {0};
            if (fill(id + origin * rows, &wanted, name)) {
                return -1;
            }
            if (miss) {
                name[strlen(name) - 1] ^= 1;
                wanted.key.sha512[63] ^= 1;
            }
            double start = now();
            for (unsigned j = 0; j < count; ++j) {
                struct cc_catalog *catalog = sources[j].catalog;
                struct cc_entry e = {0};
                int found;
                if (by_path) {
                    found = cc_lookup(catalog, name, &e, err);
                } else {
                    struct cc_group g;
                    uint64_t row;
                    found = cc_find(catalog, &wanted.key, &g, err);
                    if (!found && (g.count != 1 || cc_occurrence(catalog, &g, 0, &row, err) ||
                                   cc_row(catalog, row, &e, err))) {
                        return -1;
                    }
                }
                bool absent = miss || (independent && id >= rows / 2 && origin != j);
                bool valid = found == (int)absent &&
                             (absent || (e.row == id && !strcmp(name, e.path) &&
                                         !cc_key_cmp(&wanted.key, &e.key)));
                cc_entry_clear(&e);
                if (!valid) {
                    return cc_fail(err, "Unexpected query result at row %u", id);
                }
            }
            latency[miss][n[miss]++] = (now() - start) * 1e3;
        }
        for (unsigned miss = 0; miss <= 1; ++miss) {
            double *v = latency[miss];
            unsigned m = n[miss];
            qsort(v, m, sizeof(*v), compare_latency);
            printf("%u %s %s %s n=%u p50=%.3fms p95=%.3fms p99=%.3fms\n", count,
                   independent ? "independent" : "replica", by_path ? "path" : "digest",
                   miss ? "miss" : "hit", m, v[m / 2 - 1],
                   v[95 * m / 100 - 1], v[99 * m / 100 - 1]);
        }
    }
    return 0;
}

/* The stream is one flat directory. Size has many ties, time is unique. */
static int directory_queries(struct cc_catalog *catalog, struct cc_error *err)
{
    char uuid[37] = "00000000-0000-0000-0000-000000000001";
    struct cc_source source = {
        .catalog = catalog, .info = cc_catalog_info(catalog), .uuid = uuid};
    struct cc_project project = {.sources = &source, .count = 1};
    struct cc_directory_cache cache = {0};
    struct cc_job job = {.directory = &cache, .output = tmpfile()};
    if (!job.output)
        return cc_fail(err, "Cannot buffer directory benchmark");
    int rc = cc_plan_check(&project, err);
    cc_active_job = &job;
    const char *orders[] = {"-size", "-mtime"};
    for (unsigned i = 0; !rc && i < 2; ++i) {
        double start = now();
        rc = cc_directory(&project, 0, "", orders[i], "", 0, 100, err);
        double first = now();
        if (!rc)
            rc = cc_directory(&project, 0, "", orders[i], "", rows / 2, 100, err);
        double last = now();
        if (!rc && (cache.builds != i + 1 || cache.hits != i + 1))
            rc = cc_fail(err, "Unexpected directory cache miss");
        if (!rc)
            printf("directory %s first=%.3fs cached middle page=%.3fms (limit 100)\n",
                   orders[i], first - start, (last - first) * 1e3);
    }
    cc_active_job = NULL;
    cc_directory_clear(&cache);
    fclose(job.output);
    cc_scratch_clear(&project.key_table);
    return rc;
}

/* Complete order, then a different page from the same immutable snapshot.
 * Use the real session entry point and actually materialize both pages. */
static int result_queries(struct cc_catalog *catalog, struct cc_error *err)
{
    char uuid[37] = "00000000-0000-0000-0000-000000000001";
    struct cc_source source = {.catalog = catalog, .info = cc_catalog_info(catalog), .uuid = uuid};
    struct cc_project project = {.sources = &source, .count = 1, .snapshot = "benchmark"};
    struct cc_directory_cache cache = {0};
    struct cc_job job = {.directory = &cache, .output = tmpfile()};
    if (!job.output)
        return cc_fail(err, "Cannot buffer result benchmark");
    int rc = cc_plan_check(&project, err);
    cc_active_job = &job;
    char middle[32];
    snprintf(middle, sizeof(middle), "%u", rows / 2);
    char *orders[] = {"-size", "-mtime", "natural", "-mtime", "name"};
    for (unsigned i = 0; !rc && i < sizeof(orders) / sizeof(*orders); ++i) {
        char *args[] = {"? ext:arw", orders[i], "0", "100"};
        int skip = i >= 2;
        const char *op = skip ? "content" : "search";
        double start = now();
        rc = cc_ordered(&project, op, 4 - skip, args + skip, err);
        double first = now();
        args[2] = middle;
        if (!rc)
            rc = cc_ordered(&project, op, 4 - skip, args + skip, err);
        double last = now();
        if (!rc && (cache.builds != i + 1 || cache.hits != i + 1))
            rc = cc_fail(err, "Unexpected result cache miss");
        if (!rc)
            printf("%s %s first=%.3fs cached middle page=%.3fms (limit 100)\n", op, orders[i],
                   first - start, (last - first) * 1e3);
    }
    cc_active_job = NULL;
    cc_directory_clear(&cache);
    fclose(job.output);
    cc_scratch_clear(&project.key_table);
    return rc;
}

static void note_progress(void *context, const char *message)
{
    size_t *reports = context;
    *reports += *message != 0;
}

/* Measure real chart accounting and serialization for one flat source and,
 * if requested, for its exact union over all open replica handles. */
static int usage_queries(struct cc_project *p, struct cc_error *err)
{
    unsigned start_mode = getenv("CC_BENCH_ROOT") ? 2 : 0;
    for (unsigned mode = start_mode; mode < 4; ++mode) {
        bool combined = mode != 0, selection = mode == 2;
        if (mode == 1 && p->count == 1) {
            continue;
        }
        size_t reports = 0;
        struct cc_job job = {.progress = note_progress, .context = &reports};
        char *data = NULL;
        size_t length = 0;
        job.output = open_memstream(&data, &length);
        if (!job.output) {
            return cc_fail(err, "Cannot buffer usage benchmark");
        }
        char *args[27] = {mode == 3 ? "1" : "5", "bytes", "all", "-",
                          selection ? "selection" : combined ? "project" : "source",
                          combined ? "-" : p->sources[0].uuid, ""};
        int n_args = 7;
        char name[64];
        int n = snprintf(name, sizeof(name), "DSC_%09u.ARW", rows - 1);
        if (selection) {
            for (size_t i = 0; i < p->count; ++i) {
                args[n_args++] = p->sources[i].uuid;
                args[n_args++] = name;
            }
        }
        cc_active_job = &job;
        double start = now();
        int rc = cc_usage_tree(p, n_args, args, err);
        if (fclose(job.output)) {
            rc = cc_fail(err, "Cannot flush usage benchmark");
        }
        double elapsed = now() - start;
        cc_active_job = NULL;
        uint64_t bytes, files, distinct, repeats;
        uint64_t unit = p->sources[0].info->logical_bytes, copies = combined ? p->count : 1;
        if (selection && rows > 1) {
            unit = (uint64_t)n;
        }
        if (!rc && (sscanf(data, "balance\t%" SCNu64 "\t%" SCNu64 "\t%" SCNu64 "\t%" SCNu64,
                           &bytes, &files, &distinct, &repeats) != 4 ||
                    bytes != copies * unit || files != copies * (selection ? 1 : rows) ||
                    distinct != unit || repeats != (copies - 1) * unit || (!selection && !reports))) {
            rc = cc_fail(err, "Usage totals differ from the synthetic inventory");
        }
        if (!rc) {
            printf("usage %s depth=%s catalogs=%" PRIu64 " rows=%" PRIu64 " result=%zuB %.6fs\n",
                   args[4], args[0], copies, files, length, elapsed);
        }
        if (!rc && !selection && getenv("CC_BENCH_WALK")) {
            char *walk = NULL;
            size_t bytes_read = 0;
            job.output = open_memstream(&walk, &bytes_read);
            if (!job.output) {
                free(data);
                return cc_fail(err, "Cannot buffer reference traversal");
            }
            cc_active_job = &job;
            args[2] = "eligible";
            start = now();
            rc = cc_usage_tree(p, n_args, args, err);
            if (fclose(job.output) || (!rc && (bytes_read != length || memcmp(data, walk, length)))) {
                rc = cc_fail(err, "Usage tree differs from full traversal");
            }
            cc_active_job = NULL;
            if (!rc) {
                printf("usage walk %s depth=%s identical %.6fs\n", args[4], args[0], now() - start);
            }
            free(walk);
        }
        free(data);
        if (rc) {
            return -1;
        }
    }
    return 0;
}

static int full_overlap(unsigned count, struct cc_error *err)
{
    struct cc_source sources[10] = {0};
    struct cc_project project = {.sources = sources, .count = count};
    char ids[10][37];
    if (cc_plan_check(&project, err)) {
        return -1;
    }
    double start = now();
    int rc = -1;
    for (unsigned i = 0; i < count; ++i) {
        if (cc_catalog_open("index", &sources[i].catalog, err)) {
            goto done;
        }
        sources[i].info = cc_catalog_info(sources[i].catalog);
        snprintf(ids[i], sizeof(ids[i]), "replica-%02u", i);
        sources[i].uuid = ids[i];
    }
    printf("opened %u replica handles in %.4fs\n", count, now() - start);
    fflush(stdout);
    struct cc_compare_cache cache = {0};
    struct cc_job job = {.comparisons = &cache};
    size_t lengths[2] = {0};
    char *result[2] = {0};
    cc_active_job = &job;
    for (unsigned i = 0; i < 2; ++i) {
        job.output = open_memstream(&result[i], &lengths[i]);
        if (!job.output) {
            rc = cc_fail(err, "Cannot buffer comparison");
            break;
        }
        start = now();
        rc = cc_compare(&project, 0, NULL, err);
        if (fclose(job.output))
            rc = cc_fail(err, "Cannot flush comparison");
        double elapsed = now() - start;
        if (rc)
            break;
        if (i == 0) {
            fputs(result[i], stdout);
            printf("full-overlap merge of %llu input groups on one file in %.2fs\n",
                   (unsigned long long)rows * count, elapsed);
        } else if (cache.hits != 1 || cache.merges != 1 || lengths[0] != lengths[1] ||
                   memcmp(result[0], result[1], lengths[0])) {
            rc = cc_fail(err, "Aggregate cache differs from full merge");
        } else {
            printf("repeat aggregate on open handles %.3fms (identical output)\n", elapsed * 1e3);
        }
    }
    cc_active_job = NULL;
    cc_compare_clear(&cache);
    free(result[0]);
    free(result[1]);
    if (!rc && getenv("CC_BENCH_USAGE")) {
        rc = usage_queries(&project, err);
    }
    if (!rc) {
        rc = lookup_queries(sources, count, false, err);
    }
done:
    cc_scratch_clear(&project.key_table);
    for (unsigned i = 0; i < count; ++i) {
        cc_catalog_close(sources[i].catalog);
    }
    return rc;
}

/* Reuse the ten publications already built by the workspace test. No
 * project state is read or written. Inputs are in generator volume order. */
static int independent_queries(char **paths)
{
    struct cc_source sources[10] = {0};
    struct cc_error err = {0};
    double started = now();
    int rc = -1;
    for (unsigned i = 0; i < 10; ++i) {
        if (cc_catalog_open(paths[i], &sources[i].catalog, &err))
            goto done;
        const struct cc_info *info = cc_catalog_info(sources[i].catalog);
        if (!i)
            rows = (unsigned)info->rows;
        if (rows < 2 || rows > 99999999 || info->rows != rows || info->groups != rows) {
            cc_fail(&err, "Expected ten equally sized synthetic catalogs");
            goto done;
        }
        for (unsigned j = 0; j < i; ++j) {
            if (!strcmp(info->uuid, cc_catalog_info(sources[j].catalog)->uuid)) {
                cc_fail(&err, "Repeated volume identity");
                goto done;
            }
        }
    }
    printf("Opened ten complete routing tables in %.3f s\n", now() - started);
    rc = lookup_queries(sources, 10, true, &err);
done:
    for (unsigned i = 0; i < 10; ++i)
        cc_catalog_close(sources[i].catalog);
    if (rc)
        fprintf(stderr, "%s\n", err.message);
    return rc ? EXIT_FAILURE : EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
    if (argc == 12 && !strcmp(argv[1], "--probe-volumes"))
        return independent_queries(argv + 2);
    repeated = argc == 4 && !strcmp(argv[1], "--repeated-volume");
    if (repeated || (argc == 4 && !strcmp(argv[1], "--volume"))) {
        uint64_t count, number;
        if (cc_decimal(argv[2], &count) || count < 2 || count > 99999999 ||
            cc_decimal(argv[3], &number) || number >= 10) {
            return EXIT_FAILURE;
        }
        rows = (unsigned)count;
        volume = (unsigned)number;
        char path[32], title[32];
        snprintf(path, sizeof(path), "%u.cci", volume);
        snprintf(title, sizeof(title), "Volume %u", volume);
        struct cc_error problem = {0};
        if (!access(path, F_OK) || cc_scan(path, "input", title, NULL, NULL, 0, true, &problem)) {
            return EXIT_FAILURE;
        }
        return EXIT_SUCCESS;
    }
    rows = argc >= 2 ? (unsigned)strtoul(argv[1], NULL, 10) : 17000000;
    unsigned count = argc == 3 ? (unsigned)strtoul(argv[2], NULL, 10) : 0;
    if (!rows || rows > 999999999 || count > 10 || argc > 3) {
        return EXIT_FAILURE;
    }
    char temp[] = "/tmp/cc-scale-XXXXXX";
    if (!mkdtemp(temp) || chdir(temp) || mkdir("input", 0700)) {
        return EXIT_FAILURE;
    }
    struct cc_error err = {0};
    struct cc_catalog *c = NULL;
    int rc = EXIT_FAILURE;
    if (test_tied_fences(&err)) {
        goto done;
    }
    double start = now();
    if (cc_scan("index", "input", "scale", NULL, NULL, 0, true, &err)) {
        goto done;
    }
    struct stat st;
    if (stat("index", &st)) {
        goto done;
    }
    printf("synthetic rows=%u bytes=%lld bytes/row=%.2f build=%.2fs\n", rows, (long long)st.st_size,
           (double)st.st_size / rows, now() - start);
    fflush(stdout);
    start = now();
    if (cc_catalog_open("index", &c, &err) || cc_catalog_info(c)->groups != rows) {
        goto done;
    }
    printf("open=%.4fs\n", now() - start);
    start = now();
    if (cc_catalog_verify(c, &err)) {
        goto done;
    }
    printf("verify=%.2fs\n", now() - start);
    struct cc_source source = {.catalog = c, .info = cc_catalog_info(c), .uuid = "primary"};
    struct cc_project one = {.sources = &source, .count = 1};
    if ((!count && getenv("CC_BENCH_USAGE") && usage_queries(&one, &err)) ||
        probes(c, &err) || (getenv("CC_BENCH_DIRECTORY") && directory_queries(c, &err)) ||
        (getenv("CC_BENCH_RESULTS") && result_queries(c, &err)) ||
        (count && full_overlap(count, &err))) {
        goto done;
    }
    rc = 0;
done:
    if (rc) {
        fprintf(stderr, "scale test failed: %s\n", err.message);
    }
    cc_catalog_close(c);
    unlink("index");
    rmdir("input");
    if (chdir("/"))
        return EXIT_FAILURE;
    rmdir(temp);
    return rc;
}
