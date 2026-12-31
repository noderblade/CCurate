#include "ccurate/base.h"
#include <errno.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char help[] =
    "CCurate  /  nextgen\n"
    "ccurate [gui [PROJECT]]\n"
    "ccurate init PROJECT NAME\n"
    "ccurate scan PROJECT CATALOG ROOT LABEL NOTE [EXCLUSION ...]\n"
    "ccurate attach PROJECT CATALOG\n"
    "ccurate status|approve|layout-load PROJECT\n"
    "ccurate layout-save PROJECT STATE\n"
    "ccurate describe PROJECT UUID LABEL NOTE\n"
    "ccurate bind|locate PROJECT UUID ROOT_OR_CATALOG\n"
    "ccurate refresh-confirmed PROJECT UUID (allow verified mass removal)\n"
    "ccurate unbind|detach|refresh|incremental|exclusions PROJECT UUID\n"
    "ccurate exclude|locations|quality|similarity PROJECT UUID RELATIVE_PATH\n"
    "ccurate list PROJECT UUID DIRECTORY [OFFSET LIMIT]\n"
    "ccurate directory PROJECT UUID DIRECTORY ORDER FILTER OFFSET LIMIT\n"
    "  ORDER    name, size, paths, sources, plan, status, mode, mtime or btime. Prefix - for "
    "descending.\n"
    "  FILTER   Literal name fragment. Pass an empty string for all entries.\n"
    "ccurate usage PROJECT UUID DIRECTORY [LIMIT]\n"
    "ccurate search PROJECT QUERY OFFSET LIMIT\n"
    "ccurate compare PROJECT [UUID ...]\n"
    "ccurate capacity PROJECT [UUID ...]\n"
    "ccurate exposure PROJECT UUID [UUID ...]\n"
    "ccurate donors PROJECT\n"
    "ccurate content PROJECT OFFSET LIMIT\n"
    "ccurate pair PROJECT UUID UUID OFFSET LIMIT\n"
    "ccurate single PROJECT UUID OFFSET LIMIT\n"
    "ccurate add|impact PROJECT UUID SOURCE_PATH OUTPUT_PATH [SOURCE_PATH OUTPUT_PATH ...]\n"
    "ccurate move PROJECT OUTPUT_PATH NEW_PATH\n"
    "ccurate undo|redo PROJECT\n"
    "ccurate remove PROJECT OUTPUT_PATH\n"
    "ccurate plan|plan-details PROJECT [OFFSET LIMIT]\n"
    "ccurate preflight|execute PROJECT TARGET\n"
    "ccurate verify PROJECT_OR_CATALOG\n"
    "ccurate archive-verify TARGET\n"
    "ccurate audit TARGET [SUBTREE]\n"
    "ccurate export TARGET [jsonl|csv|html]\n"
    "ccurate restore-check|restore TARGET UUID NEW_ROOT [SUBTREE]\n";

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
    (void)sig;
    cc_cancelled = 1;
}
static int dispatch(int argc, char **argv, struct cc_error *err)
{
    if (argc == 1 || !strcmp(argv[1], "gui")) {
        char *path = sibling("ccurate-gui");
        if (path)
            execl(path, path, argc > 2 ? argv[2] : NULL, (char *)NULL);
        free(path);
        return cc_fail(err, "Cannot launch ccurate-gui");
    }
    if (!strcmp(argv[1], "--help") || !strcmp(argv[1], "help")) {
        fputs(help, stdout);
        return 0;
    }
    if (argc == 5 && (!strcmp(argv[1], "quality") || !strcmp(argv[1], "similarity"))) {
        char *tool = sibling("ccurate-media");
        if (tool)
            execl(tool, tool, argv[1], argv[2], argv[3], argv[4], (char *)NULL);
        free(tool);
        return cc_fail(err, "Cannot launch media helper");
    }
    struct cc_job job = {.output = stdout};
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
    if (!rc && (fflush(stdout) || ferror(stdout)))
        return 1;
    return rc < 0 ? 1 : rc;
}
