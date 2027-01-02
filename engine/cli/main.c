#include "ccurate/base.h"
#include "ccurate/input.h"
#include <errno.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *const help[] = {
    "CCurate  /  nextgen\n",
    "ccurate help [COMMAND]\n"
    "  Use ccurate COMMAND --help for individual commands.\n"
    "  Exit 0 completed, 1 failed, 2 incomplete or requires attention. See diagnostics on stderr.\n",
    "ccurate [gui [PROJECT]]\n",
    "ccurate init PROJECT NAME [--catalog CATALOG | --source MOUNTED_ROOT]\n"
    "  --source checks the project location. Start scanning separately.\n",
    "ccurate scan PROJECT CATALOG ROOT LABEL NOTE [EXCLUSION ...]\n"
    "  Start fresh. Replaces an earlier checkpoint for this catalog.\n",
    "ccurate scan-resume PROJECT CATALOG ROOT LABEL NOTE [EXCLUSION ...]\n"
    "  Recheck the same source and scope, reusing stable completed file reads.\n",
    "ccurate attach PROJECT CATALOG\n",
    "ccurate status|layout-load PROJECT\n",
    "ccurate approve PROJECT [--local-owner]\n",
    "ccurate validate PROJECT [--issues]\n",
    "ccurate layout-save PROJECT STATE\n",
    "ccurate notes PROJECT\n",
    "ccurate set-notes PROJECT TEXT [EXPECTED_PREVIOUS_TEXT]\n",
    "ccurate goal|labels PROJECT\n",
    "ccurate coverage PROJECT [--source UUID [--folder PATH]] [--archive ROOT]\n",
    "  [--list CATEGORY OFFSET]   Show up to 100 items from a named total.\n",
    "  --archive reads matching outputs and checks their content and metadata.\n",
    "ccurate set-goal PROJECT all|subset|decide\n",
    "ccurate decisions PROJECT UUID RELATIVE_PATH\n",
    "ccurate review PROJECT UUID RELATIVE_PATH on|off|toggle\n",
    "ccurate review PROJECT --batch on|off UUID PATH [UUID PATH ...]\n",
    "ccurate review PROJECT --matches on|off SCOPE\n",
    "ccurate reject PROJECT UUID RELATIVE_PATH on|off\n",
    "ccurate tag|collection PROJECT UUID RELATIVE_PATH path|content NAME on|off\n",
    "ccurate members PROJECT tag|collection NAME OFFSET LIMIT\n",
    "ccurate describe PROJECT UUID LABEL NOTE\n",
    "ccurate move-catalog PROJECT UUID NEW_CATALOG_FILE\n",
    "ccurate check-binding PROJECT UUID ROOT\n",
    "ccurate bind PROJECT UUID ROOT [REVIEW_TOKEN]\n",
    "ccurate locate PROJECT UUID CATALOG\n",
    "ccurate refresh-confirmed PROJECT UUID (allow verified mass removal)\n",
    "ccurate unbind|impact-detach|detach|exclusions PROJECT UUID\n",
    "ccurate exclusion-impact PROJECT UUID RELATIVE_PATH [--projects PROJECT ...]\n",
    "ccurate include PROJECT UUID RELATIVE_PATH\n",
    "ccurate unverified PROJECT UUID ROW_OFFSET [--details]\n",
    "ccurate retry PROJECT UUID RELATIVE_PATH [RELATIVE_PATH ...]\n"
    "  ccurate retry --stdin0 PROJECT UUID reads NUL-terminated relative paths from stdin.\n",
    "ccurate check-folder PROJECT UUID [FOLDER]\n",
    "ccurate refresh|incremental PROJECT UUID [FOLDER]\n"
    "  Omit FOLDER for the whole root. Refresh hashes the selected files again.\n",
    "ccurate exclude|live-path PROJECT UUID RELATIVE_PATH\n",
    "ccurate scope PROJECT --statistics METRIC OFFSET SUBJECT [SCOPE ...]\n"
    "  chart UUID|- DIRECTORY DIMENSION all|eligible BUCKET SCOPE [ARGS] measures usage paths.\n"
    "  contribution UUID [REFERENCE_UUID ...] compares a source with the given union.\n"
    "  For contribution use second, new-names and new-paths in addition to shared and exclusive.\n"
    "  matches [--except COUNT UUID:PATH ...] SCOPE replays a marked result.\n",
    "ccurate scope PROJECT --statistics verify UUID PATH\n",
    "ccurate scope PROJECT --statistics ledger UUID PATH TARGET [OFFSET] [--bound]\n",
    "ccurate scope PROJECT --statistics audit-file UUID PATH TARGET [--bound]\n",
    "ccurate scope PROJECT --statistics archive TARGET OFFSET\n",
    "ccurate scope PROJECT --analysis similarity|quality --stdin0\n"
    "  Review NUL-terminated option and selection fields from stdin.\n",
    "ccurate scope PROJECT --analysis similarity|quality [--kind image|video|pdf] [--checks LIST | --samples 1|3|5|9] UUID PATH "
    "[UUID PATH ...]\n",
    "ccurate quality|similarity PROJECT [--review TOKEN [--resume CHECKPOINT]] "
    "[--kind image|video|pdf] [--checks LIST | --samples 1|3|5|9] UUID PATH [UUID PATH ...]\n"
    "  Replace UUID PATH with --matches ARG_COUNT SCOPE to use an applied selection.\n"
    "  quality checks: dates,fields,embedded,type (comma-separated subset, default all)\n"
    "  After --review TOKEN [--resume CHECKPOINT], use --stdin0 to read the reviewed fields.\n",
    "ccurate hex PROJECT UUID RELATIVE_PATH BYTE_OFFSET\n",
    "ccurate locations PROJECT UUID RELATIVE_PATH [OFFSET LIMIT [--details|--embedded|--inspect] [ORDER]]\n"
    "  locations ORDER    natural, name, source, mtime. Prefix - on the last three for descending.\n",
    "ccurate list PROJECT UUID DIRECTORY [OFFSET LIMIT]\n",
    "ccurate directory PROJECT UUID DIRECTORY ORDER FILTER OFFSET LIMIT [--eligible|--unsecured "
    "[TARGET]]\n",
    "ccurate scope PROJECT --mark SCOPE\n"
    "  SCOPE as for impact-results --from. A whole marker supersedes any preceding paths.\n",
    "ccurate folder-nodes PROJECT UUID DIRECTORY CHILD_OFFSET [CATALOG_TOKEN]\n"
    "  ORDER    name, size, paths, sources, plan, status, mode, mtime or btime. Prefix - for "
    "descending.\n"
    "  FILTER   Literal name fragment. Pass an empty string for all entries.\n",
    "ccurate usage PROJECT UUID DIRECTORY [LIMIT]\n",
    "ccurate usage PROJECT --tree DEPTH ORDER all|eligible AFTER SCOPE UUID|- DIRECTORY [ARGS]\n"
    "  DEPTH 1..5, ORDER bytes|files|name|distinct|repeats|unverified.\n"
    "  Prefix reverse- to reverse the whole order. AFTER - or last page cursor.\n"
    "  SCOPE source [NAME_FILTER], project, plan, sources UUID..., selection UUID PATH..., search "
    "QUERY.\n"
    "  Also compared pair A B, compared single A, compared groups DIMENSION VALUE UUID...,\n"
    "  or matches [--except COUNT UUID:PATH ...] SCOPE as for scope --mark.\n"
    "  Use matches statistic METRIC SUBJECT [ARGS] for Statistics file contributors.\n",
    "ccurate usage-groups PROJECT UUID DIRECTORY "
    "extension|year|created|size|copies|status|format|source|folder "
    "[OFFSET LIMIT [--report QUERY [--children NAME]] [BUCKET]]\n"
    "  Replace UUID DIRECTORY with --all '' for all sources. --eligible-report excludes "
    "rejections.\n"
    "  --report adds repeated bytes, potential growth and unverified bytes. Pass '' for all rows.\n",
    "ccurate usage-groups PROJECT --scope UUID|- DIRECTORY DIMENSION OFFSET LIMIT "
    "all|eligible BUCKET SCOPE [ARGS]\n"
    "  As for usage --tree. Use an empty bucket for all matches.\n",
    "ccurate search PROJECT QUERY [ORDER] OFFSET LIMIT\n"
    "  QUERY    Literal path fragment, or '? ext:raw,cr2 year:2008..2015 size:10MiB.. sources:1 "
    "plan:out'\n"
    "  Also     source:UUID name:TEXT path:TEXT date:YYYY-MM-DD created:unknown paths:2.. "
    "format:jpeg,png\n"
    "           kind:file|dir|link|special "
    "status:verified|unverified|empty|rejected|reviewed|unreviewed\n",
    "ccurate compare PROJECT [--sets OFFSET LIMIT] [UUID ...]\n",
    "ccurate capacity PROJECT [UUID ...]\n",
    "ccurate report PROJECT csv|jsonl|html [UUID ...]\n"
    "  Use preview instead of a format for counts, coverage and up to five example paths.\n",
    "ccurate report PROJECT csv|jsonl|html --groups DIMENSION VALUE [UUID ...]\n",
    "ccurate report PROJECT csv|jsonl|html --mixed UUID PATH [UUID PATH ...]\n",
    "ccurate report PROJECT csv|jsonl|html --paths UUID PATH [PATH ...]\n",
    "ccurate report PROJECT csv|jsonl|html --search QUERY\n",
    "ccurate report PROJECT csv|jsonl|html --matches directory UUID DIRECTORY CHILD_FILTER "
    "all|eligible|unsecured [TARGET TOKEN]\n",
    "ccurate report PROJECT csv|jsonl|html --matches groups DIMENSION VALUE [UUID ...]\n",
    "ccurate report PROJECT csv|jsonl|html --matches pair UUID UUID | single UUID | content\n",
    "ccurate report PROJECT csv|jsonl|html|preview --usage UUID|--all DIRECTORY DIMENSION MEASURE "
    "all|eligible QUERY CHILD_FILTER [BUCKET]\n"
    "  DIMENSION as in usage-groups. MEASURE logical|files|distinct|repeated|growth|unverified.\n"
    "  Use empty strings to omit directory, query and child-name restrictions.\n",
    "ccurate report PROJECT csv|jsonl|html|preview --usage-scope UUID|- DIRECTORY DIMENSION "
    "MEASURE all|eligible BUCKET SCOPE [ARGS]\n"
    "  SCOPE as for usage --tree. Use an empty bucket for all matches.\n",
    "ccurate archive-manage PROJECT TARGET review-relocate FROM TO [--links]\n",
    "ccurate archive-manage PROJECT TARGET relocate FROM TO TOKEN\n",
    "ccurate archive-manage PROJECT TARGET review-interrupted-move [--links]\n",
    "ccurate archive-manage PROJECT TARGET finish-move TOKEN\n",
    "ccurate archive-manage PROJECT TARGET review-move FROM TO [--links]\n",
    "ccurate archive-manage PROJECT TARGET accept-move FROM TO TOKEN\n",
    "ccurate archive-manage PROJECT TARGET review-remove PATH [--links]\n",
    "ccurate archive-manage PROJECT TARGET remove PATH TOKEN\n",
    "ccurate archive-manage PROJECT TARGET review-recover PATH [--links]\n",
    "ccurate archive-manage PROJECT TARGET recover PATH [TOKEN]\n",
    "ccurate archive-folder PROJECT TARGET RELATIVE_PATH [TOKEN]\n",
    "ccurate exposure PROJECT [--verify TARGET] [--details OFFSET LIMIT] UUID [UUID ...] "
    "[--scope UUID|- FOLDER all|eligible [--bucket DIMENSION LABEL] SCOPE ...]\n",
    "ccurate donors PROJECT\n",
    "ccurate source-order PROJECT SLOTS [TARGET|- [OFFSET LIMIT [UUID]]]\n",
    "ccurate folder-rank PROJECT UUID FOLDER OFFSET LIMIT\n",
    "ccurate originals PROJECT DEST RULES OFFSET LIMIT\n",
    "ccurate review-originals PROJECT RULES OFFSET LIMIT\n"
    "    RULES ordered comma-separated metadata, name, path or source UUIDs\n",
    "ccurate prefer-many PROJECT DEST UUID PATH [DEST UUID PATH ...]\n",
    "ccurate replacement PROJECT DEST [BOUND_TARGET]\n",
    "ccurate replace-current PROJECT DEST TOKEN [BOUND_TARGET]\n",
    "ccurate prefer PROJECT DEST UUID PATH\n",
    "ccurate folder-diff PROJECT UUID_A FOLDER_A UUID_B FOLDER_B OFFSET LIMIT\n",
    "ccurate groups PROJECT sources|paths|min-sources|min-paths COUNT OFFSET LIMIT [--order ORDER] "
    "[UUID ...]\n",
    "ccurate groups PROJECT only|contains|extra UUID[,UUID...] OFFSET LIMIT [--order ORDER] "
    "[UUID ...]\n",
    "ccurate groups PROJECT except UUID_A,UUID_B OFFSET LIMIT [--order ORDER] [UUID ...]\n",
    "ccurate groups PROJECT unplanned 1 OFFSET LIMIT [--order ORDER] [UUID ...]\n",
    "ccurate content PROJECT [ORDER] OFFSET LIMIT\n",
    "ccurate pair PROJECT UUID UUID [ORDER] OFFSET LIMIT\n",
    "ccurate single PROJECT UUID [ORDER] OFFSET LIMIT\n"
    "  ORDER    natural, name, source, size, paths, sources, plan, status, mtime. Prefix - for "
    "descending.\n",
    "ccurate add|impact PROJECT UUID SOURCE_PATH OUTPUT_PATH [SOURCE_PATH OUTPUT_PATH ...]\n",
    "ccurate add-results|impact-results PROJECT QUERY FOLDER\n",
    "ccurate add-results|impact-results PROJECT --from FOLDER SCOPE\n"
    "  SCOPE    [--except COUNT UUID:PATH ...] followed by one of\n"
    "  directory UUID PATH FILTER all|eligible|unsecured, search QUERY, groups DIMENSION VALUE "
    "[UUID ...], pair UUID UUID, single UUID or content.\n",
    "ccurate add-mixed|impact-mixed PROJECT UUID PATH DEST [UUID PATH DEST ...]\n",
    "ccurate add-eligible|impact-eligible PROJECT UUID PATH DEST [UUID PATH DEST ...]\n",
    "ccurate preview-mixed|preview-eligible PROJECT OFFSET LIMIT UUID PATH DEST [UUID PATH DEST "
    "...]\n",
    "ccurate mkdir PROJECT OUTPUT_PATH    (virtual folder only)\n",
    "ccurate move|impact-move PROJECT OUTPUT_PATH NEW_PATH\n",
    "ccurate undo|redo PROJECT\n",
    "ccurate remove|impact-remove PROJECT OUTPUT_PATH\n",
    "ccurate plan-tree PROJECT DIRECTORY OFFSET LIMIT [FOCUS]\n",
    "ccurate plan|plan-details PROJECT [OFFSET LIMIT]\n",
    "ccurate preflight [--portable-names] PROJECT TARGET [--issues]\n",
    "ccurate execute [--portable-names] PROJECT TARGET [--review TOKEN | --interactive]\n"
    "  Use the preflight token or interactive confirmation for the first write.\n"
    "  SIGINT pauses a copy. SIGTERM cancels the run. Verified outputs remain.\n"
    "  Resume an already bound project with execute PROJECT TARGET.\n",
    "ccurate compare-archive PROJECT TARGET_OR_LEDGER [OFFSET LIMIT]\n",
    "ccurate compare-archive PROJECT TARGET [OFFSET LIMIT] --verify\n",
    "ccurate job-progress PROJECT [OFFSET LIMIT] [--states] [--if-present]\n",
    "ccurate job-status PROJECT TARGET [OFFSET LIMIT]\n",
    "ccurate verify-migration PROJECT TARGET [--issues]\n",
    "ccurate verify PROJECT_OR_CATALOG\n",
    "ccurate archive-file TARGET ARCHIVE_UUID RELATIVE_PATH\n",
    "ccurate archive-names TARGET [UUID FOLDER OFFSET LIMIT [--verify ARCHIVE_UUID]]\n",
    "ccurate archive-index TARGET NEW_FILE\n",
    "ccurate archive-import TARGET DETACHED_INDEX\n",
    "ccurate archive-activate TARGET\n",
    "ccurate archive-verify TARGET\n",
    "ccurate archive-inspect TARGET [OFFSET LIMIT]\n",
    "ccurate audit TARGET [SUBTREE]\n",
    "ccurate audit-plan STATE TARGET DAYS [SUBTREE]\n",
    "ccurate audit-status STATE [OFFSET LIMIT "
    "[all|upcoming|due|failed|skipped|verified|attention]]\n",
    "ccurate audit-run STATE TARGET [due|all|path RELATIVE_PATH]\n"
    "  Keep audit state outside all source and destination trees. Run checks explicitly.\n",
    "ccurate export TARGET [jsonl|csv|html]\n",
    "ccurate restore-check [--all-originals] [--available-only] [--local-owner] TARGET UUID NEW_ROOT [SUBTREE]\n",
    "ccurate restore-preview [--all-originals] [--available-only] [--local-owner] TARGET UUID NEW_ROOT [SUBTREE]\n",
    "ccurate restore [--all-originals] [--available-only] [--local-owner] TARGET UUID NEW_ROOT [SUBTREE] [--review TOKEN]\n",
    NULL,
};

/* Keep the short and full forms in one place. Alternatives share a synopsis
 * and indented lines describe that synopsis, including examples and gates. */
static bool alternative(const char *line, const char *name)
{
    size_t n = strlen(name);
    if (!strncmp(line, "[gui ", 5)) {
        return !strcmp(name, "gui");
    }
    while (*line) {
        size_t length = strcspn(line, "| \n");
        if (length == n && !memcmp(line, name, n)) {
            return true;
        }
        if (line[length] != '|') {
            break;
        }
        line += length + 1;
    }
    return false;
}

static int command_help(const char *name, struct cc_error *err)
{
    bool found = false;
    for (size_t i = 0; help[i]; i++) {
        const char *line = help[i];
        if (!name || (!strncmp(line, "ccurate ", 8) && alternative(line + 8, name))) {
            fputs(line, stdout);
            found = true;
        }
    }
    if (!name)
        return 0;
    if (!found) {
        return cc_fail(err, "Unknown command. Run ccurate help to list the available commands.");
    }
    if (!strcmp(name, "preflight") || !strcmp(name, "execute") ||
        !strcmp(name, "job-progress") || !strcmp(name, "job-status")) {
        fputs("\nPreflight reads the destination. Execute can write an approved plan.\n"
              "Use job-progress offline for the last local checkpoint. Use job-status with\n"
              "the bound target for current evidence. Exit 2 requires attention.\n", stdout);
    } else if (!strcmp(name, "quality") || !strcmp(name, "similarity")) {
        fputs("\nUse scope PROJECT --analysis to review the intended input first.\n"
              "A scan interrupts the analysis. Review the same scope before resuming.\n", stdout);
    } else if (!strcmp(name, "remove") || !strcmp(name, "move") || !strcmp(name, "add")) {
        fputs("\nChanges the virtual output. Review impact before editing an approved plan.\n",
              stdout);
    } else if (!strcmp(name, "restore-preview")) {
        fputs("\nList retained names, omissions, archive paths, size, mode, owner, modification time and "
              "check result. A complete preview ends with a summary. No paths are written.\n",
              stdout);
    } else if (!strcmp(name, "restore-check") || !strcmp(name, "restore")) {
        fputs("\nRetained names by default. Review --all-originals to include rejected names.\n",
              stdout);
    }
    return 0;
}

static const char *executable;

static char *sibling(const char *name)
{
    char *file = NULL;
#ifdef __APPLE__
    uint32_t size = 0;
    _NSGetExecutablePath(NULL, &size);
    char *buf = malloc(size);
    if (buf && !_NSGetExecutablePath(buf, &size))
        file = realpath(buf, NULL);
    free(buf);
#else
    file = realpath("/proc/self/exe", NULL);
#endif
    if (!file)
        file = realpath(executable, NULL);
    if (!file)
        return NULL;
    char *slash = strrchr(file, '/');
    if (slash)
        slash[1] = 0;
    char *path = cc_join(file, name);
    free(file);
    return path;
}
static void cancel(int sig)
{
    if (!cc_cancelled)
        cc_cancelled = sig == SIGTERM ? CC_STOP_CANCEL : CC_STOP_PAUSE;
}
static int dispatch(int argc, char **argv, struct cc_error *err)
{
    if (argc >= 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "help"))) {
        return command_help(argc > 2 ? argv[2] : NULL, err);
    }
    if (argc == 3 && !strcmp(argv[2], "--help")) {
        return command_help(argv[1], err);
    }
    if (argc == 1 || !strcmp(argv[1], "gui")) {
        char *path = sibling("ccurate-gui");
        if (path)
            execl(path, path, argc > 2 ? argv[2] : NULL, (char *)NULL);
        free(path);
        return cc_fail(err, "Cannot launch ccurate-gui");
    }
    if (argc >= 5 && (!strcmp(argv[1], "quality") || !strcmp(argv[1], "similarity"))) {
        char *tool = sibling("ccurate-media");
        if (tool)
            execv(tool, argv);
        free(tool);
        return cc_fail(err, "Cannot launch media helper");
    }
    struct cc_job job = {.output = stdout, .review_token = ""};
    bool retry_input = argc == 5 && !strcmp(argv[1], "retry") && !strcmp(argv[2], "--stdin0");
    bool scope_input = argc == 6 && !strcmp(argv[1], "scope") &&
                       !strcmp(argv[3], "--analysis") && !strcmp(argv[5], "--stdin0");
    if (retry_input || scope_input) {
        struct cc_input input = {0};
        int prefix = argc - 1;
        int n = cc_input_read(&input, stdin, prefix, err);
        int rc = -1;
        if (n > 0) {
            for (int i = 0; i < prefix; ++i)
                input.fields[i] = argv[i + (retry_input && i >= 2)];
            rc = cc_run(&job, prefix + n, input.fields, err);
        }
        cc_input_clear(&input);
        return rc;
    }
    if (argc >= 5 && (!strcmp(argv[1], "preflight") || !strcmp(argv[1], "execute")) &&
        !strcmp(argv[2], "--portable-names")) {
        job.portable_names = true;
        memmove(argv + 2, argv + 3, (size_t)(argc - 2) * sizeof(*argv));
        --argc;
    }
    const char *interval = getenv("CC_SCAN_PROGRESS_MS");
    if (interval && *interval && strspn(interval, "0123456789") == strlen(interval)) {
        unsigned long ms = strtoul(interval, NULL, 10);
        if (ms >= CC_SCAN_MIN_MS && ms <= CC_SCAN_MAX_MS)
            job.scan_progress_ms = (unsigned)ms;
    }
    if (((argc == 4 && !strcmp(argv[1], "validate")) ||
         (argc == 5 && (!strcmp(argv[1], "verify-migration") || !strcmp(argv[1], "preflight")))) &&
        !strcmp(argv[argc - 1], "--issues")) {
        job.issues = stdout;
        --argc;
    }
    if (!strcmp(argv[1], "restore-preview") || !strcmp(argv[1], "restore-check") ||
        !strcmp(argv[1], "restore")) {
        while (argc > 5 && (!strcmp(argv[2], "--available-only") ||
                             !strcmp(argv[2], "--all-originals") ||
                             !strcmp(argv[2], "--local-owner"))) {
            if (!strcmp(argv[2], "--available-only"))
                job.available_only = true;
            else if (!strcmp(argv[2], "--all-originals"))
                job.all_originals = true;
            else
                job.local_owner = true;
            memmove(argv + 2, argv + 3, (size_t)(argc - 2) * sizeof(*argv));
            --argc;
        }
    }
    if (!strcmp(argv[1], "restore-preview")) {
        if (argc != 5 && argc != 6)
            return cc_fail(err, "Expected TARGET UUID NEW_ROOT [SUBTREE]");
        argv[1] = "restore-check";
        job.links = stdout;
    }
    if (!strcmp(argv[1], "restore") && (argc == 7 || argc == 8) &&
        !strcmp(argv[argc - 2], "--review")) {
        if (strlen(argv[argc - 1]) != 64)
            return cc_fail(err, "Pass the review token from restore-check");
        job.review_token = argv[argc - 1];
        argc -= 2;
    } else if (!strcmp(argv[1], "execute") && argc == 6 && !strcmp(argv[4], "--review")) {
        if (strlen(argv[5]) != 64)
            return cc_fail(err, "Pass the review token from preflight");
        job.review_token = argv[5];
        argc = 4;
    } else if (!strcmp(argv[1], "execute") && argc == 5 && !strcmp(argv[4], "--interactive")) {
        struct cc_review review = {.fd = -1};
        struct cc_job pinned = {.output = stdout, .target = &review,
                                .portable_names = job.portable_names};
        char *check[] = {argv[0], "preflight", argv[2], argv[3], NULL};
        int rc = cc_run(&pinned, 4, check, err);
        if (!rc) {
            char line[16];
            fprintf(stderr, "Destination checked and pinned: %s\nType COPY to execute: ", argv[3]);
            fflush(stderr);
            if (!fgets(line, sizeof(line), stdin) || strcmp(line, "COPY\n") || cc_cancelled)
                rc = cc_fail(err, "Copy cancelled");
            else
                rc = cc_run(&pinned, 4, argv, err);
        }
        if (review.fd >= 0)
            close(review.fd);
        return rc;
    }
    return cc_run(&job, argc, argv, err);
}
int main(int argc, char **argv)
{
    executable = argv[0];
    signal(SIGINT, cancel);
    signal(SIGTERM, cancel);
    int rc;
    struct cc_error err = {0};
    rc = dispatch(argc, argv, &err);
    if (rc)
        fprintf(stderr, "%s\n",
                *err.message ? err.message
                : rc == 2    ? "Mount the missing source and resume"
                             : "Operation failed");
    if (fflush(stdout) || ferror(stdout))
        return 1;
    return rc < 0 ? 1 : rc;
}
