/* SPDX-License-Identifier: MIT */
/*
 * Runs the code added by wine-ntdll-vkd3d-sibling-affinity.patch against made-up
 * computers. tests/test-vkd3d-sibling-affinity.py extracts that code from the patch
 * into sibling-affinity.inc and builds this file with a native Linux compiler.
 *
 * Each case writes a sysfs tree, then names a thread in a child process, because the
 * code reads sysfs only once per process. Only the affinity calls and the sysfs path
 * are replaced.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

typedef int BOOL;
#define TRUE 1
#define FALSE 0
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define WARN_(channel) discard
#define SYSFS "/sys/devices/system/cpu"
#define TID 4242

struct cpu_topology_override
{
    unsigned int cpu_count;
    unsigned char host_cpu_id[64];
};

static void discard( const char *format, ... )
{
    (void)format;
}

static char root[PATH_MAX];
static struct cpu_topology_override topology;
static cpu_set_t affinity;
static int set_calls, set_error, opens;

static struct cpu_topology_override *get_cpu_topology_override(void)
{
    return topology.cpu_count ? &topology : NULL;
}

static int test_open( const char *path, int flags )
{
    char real[2 * PATH_MAX];

    opens++;
    if (strncmp( path, SYSFS "/", sizeof(SYSFS) )) abort();
    snprintf( real, sizeof(real), "%s%s", root, path + sizeof(SYSFS) - 1 );
    return open( real, flags );
}

static int test_getaffinity( pid_t tid, size_t size, cpu_set_t *set )
{
    if (tid != TID || size != sizeof(*set)) abort();
    *set = affinity;
    return 0;
}

static int test_setaffinity( pid_t tid, size_t size, const cpu_set_t *set )
{
    if (tid != TID || size != sizeof(*set)) abort();
    set_calls++;
    if (set_error)
    {
        errno = set_error;
        return -1;
    }
    affinity = *set;
    return 0;
}

#define open test_open
#define sched_getaffinity test_getaffinity
#define sched_setaffinity test_setaffinity
#include "sibling-affinity.inc"
#undef open
#undef sched_getaffinity
#undef sched_setaffinity

struct cluster { int count, capacity, max_freq, package; };

#define MEDIUM(pkg)  { 6, 754, 4380000, pkg }
#define SUPER(pkg)   { 6, 1024, 4608000, pkg }
#define M5_MAX       { MEDIUM(0), MEDIUM(0), SUPER(0) }
#define M5_PRO       { { 5, 754, 4380000, 0 }, { 5, 754, 4380000, 0 }, { 4, 1024, 4608000, 0 } }
/* one package per die */
#define M5_ULTRA     { MEDIUM(0), MEDIUM(0), SUPER(0), MEDIUM(1), MEDIUM(1), SUPER(1) }
/* the device tree lists the clusters without sockets, so Linux reports package 0 everywhere */
#define M5_ULTRA_DT  { MEDIUM(0), MEDIUM(0), SUPER(0), MEDIUM(0), MEDIUM(0), SUPER(0) }
#define M1           { { 4, 426, 2064000, 0 }, { 4, 1024, 3204000, 0 } }
#define M4           { { 6, 426, 2892000, 0 }, { 4, 1024, 4464000, 0 } }
#define M4_PRO_14    { { 4, 426, 2592000, 0 }, { 5, 1024, 4512000, 0 }, { 5, 1024, 4512000, 0 } }
#define M4_MAX       { { 4, 426, 2592000, 0 }, { 6, 1024, 4512000, 0 }, { 6, 1024, 4512000, 0 } }

/* files left out of the tree */
#define NO_SYSFS     0x01
#define NO_CAPACITY  0x02
#define NO_CLUSTER   0x04
#define NO_PACKAGE   0x08
#define NO_CPUFREQ   0x10
#define BAD_CLUSTER  0x20

#define QUEUE "vkd3d_queue"

/* unnamed fields of a test keep their defaults */
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

static const struct test
{
    const char *what;
    struct cluster clusters[6];
    const char *topology;       /* CPUs in WINE_CPU_TOPOLOGY, NULL when it is not set */
    const char *expected;       /* new affinity, NULL when the thread must stay */
    const char *name;           /* thread name, QUEUE by default */
    const char *current;        /* affinity before, the topology by default */
    const char *env;            /* AURORA_VKD3D_SIBLING_AFFINITY */
    const char *offline;
    int missing;
    int error;                  /* errno of sched_setaffinity() */
} tests[] =
{
    { "M5 Max, ten medium cores", M5_MAX, "0-9", "10-11" },
    { "M5 Max, fence thread", M5_MAX, "0-9", "10-11", "vkd3d_fence" },
    { "M5 Max, DXVK submission thread", M5_MAX, "0-9", "10-11", "dxvk-submit" },
    { "M5 Max, DXVK queue thread", M5_MAX, "0-9", "10-11", "dxvk-queue" },
    { "M5 Pro, default ten medium cores", M5_PRO, "0-9", NULL },
    { "M5 Pro, custom eight medium cores", M5_PRO, "0-7", "8-9" },
    { "M5 Max, one medium cluster", M5_MAX, "0-5", NULL },
    { "M5 Max, second medium cluster", M5_MAX, "6-11", NULL },
    { "M5 Max, all medium cores", M5_MAX, "0-11", NULL },
    { "M5 Max, all super cores", M5_MAX, "12-17", NULL },
    { "M5 Max, a CPU left out in each cluster", M5_MAX, "0-4,6-10", "5,11" },

    { "M5 Ultra, ten medium cores", M5_ULTRA, "0-9", "10-11" },
    { "M5 Ultra, die 0 medium cores", M5_ULTRA, "0-11", NULL },
    { "M5 Ultra, die 0 super cores", M5_ULTRA, "12-17", NULL },
    { "M5 Ultra, die 1", M5_ULTRA, "18-27", "28-29" },
    { "M5 Ultra, both dies", M5_ULTRA, "0-3,18-21", NULL },
    { "M5 Ultra, flat, ten medium cores", M5_ULTRA_DT, "0-9", "10-11" },
    { "M5 Ultra, flat, one medium cluster", M5_ULTRA_DT, "0-5", NULL },
    { "M5 Ultra, flat, die 0 medium cores", M5_ULTRA_DT, "0-11", NULL },
    { "M5 Ultra, flat, die 0 super cores", M5_ULTRA_DT, "12-17", NULL },
    { "M5 Ultra, flat, die 1 super cores", M5_ULTRA_DT, "30-35", NULL },
    { "M5 Ultra, flat, no clusters", M5_ULTRA_DT, "0-9", NULL, .missing = NO_CLUSTER },

    { "M1, all performance cores", M1, "4-7", NULL },
    { "M4, all performance cores", M4, "6-9", NULL },
    { "M4 Pro 14-core, eight performance cores", M4_PRO_14, "4-11", "12-13" },
    { "M4 Max, all performance cores", M4_MAX, "4-15", NULL },
    { "M4 Max, one performance cluster", M4_MAX, "4-9", NULL },
    { "M1, all efficiency cores", M1, "0-3", NULL },
    { "M1, equal capacities and no cpufreq", { { 4, 1024, 0, 0 }, { 4, 1024, 0, 0 } },
      "4-7", NULL, .missing = NO_CPUFREQ },

    { "two tiers", M5_MAX, "0-17", NULL },
    { "medium and super cores", M5_MAX, "8-13", NULL },
    { "WINE_CPU_TOPOLOGY not set", M5_MAX, NULL, NULL, .current = "0-9" },
    { "not limited at all", M5_MAX, NULL, NULL, .current = "0-17" },
    { "placed by something else", M5_MAX, "0-9", NULL, .current = "12-17" },
    { "narrowed by the game", M5_MAX, "0-9", NULL, .current = "3" },
    { "turned off", M5_MAX, "0-9", NULL, .env = "0" },
    { "turned on", M5_MAX, "0-9", "10-11", .env = "1" },
    { "empty variable", M5_MAX, "0-9", "10-11", .env = "" },

    { "GameThread", M5_MAX, "0-9", NULL, "GameThread" },
    { "redDispatcher1", M5_MAX, "0-9", NULL, "redDispatcher1" },
    { "vkd3d_shared", M5_MAX, "0-9", NULL, "vkd3d_shared" },
    { "prefix of a name", M5_MAX, "0-9", NULL, "vkd3d_" },
    { "longer than a name", M5_MAX, "0-9", NULL, "vkd3d_queue2" },
    { "empty name", M5_MAX, "0-9", NULL, "" },

    { "no sysfs", M5_MAX, "0-9", NULL, .missing = NO_SYSFS },
    { "no capacities", M5_MAX, "0-9", NULL, .missing = NO_CAPACITY },
    { "no clusters", M5_MAX, "0-9", NULL, .missing = NO_CLUSTER },
    { "unreadable clusters", M5_MAX, "0-9", NULL, .missing = BAD_CLUSTER },
    { "no packages", M5_MAX, "0-9", "10-11", .missing = NO_PACKAGE },
    { "no cpufreq", M5_MAX, "0-9", "10-11", .missing = NO_CPUFREQ },
    { "M1, no cpufreq", M1, "4-7", NULL, .missing = NO_CPUFREQ },
    { "CPU 10 offline", M5_MAX, "0-9", "11", .offline = "10" },
    { "CPUs 10 and 11 offline", M5_MAX, "0-9", NULL, .offline = "10-11" },
    { "no CPUs in common with the cpuset", M5_MAX, "0-9", NULL, .error = EINVAL },
    { "refused by seccomp", M5_MAX, "0-9", NULL, .error = EPERM },
    /* Linux reports 1024 for every CPU when the device tree lacks some capacities. */
    { "equal capacities, different clocks", { { 4, 1024, 2064000, 0 }, { 6, 1024, 3204000, 0 } },
      "3-7", NULL },
    { "different capacities, no cpufreq", M5_MAX, "8-13", NULL, .missing = NO_CPUFREQ },
    { "128 CPUs", { { 60, 1024, 3000000, 0 }, { 68, 1024, 3000000, 0 } }, "0-49", "50-59" },
};

static cpu_set_t cpus( const char *list )
{
    cpu_set_t set;

    CPU_ZERO( &set );
    if (list && !parse_cpu_list( list, &set )) abort();
    return set;
}

static void write_file( const char *name, const char *text )
{
    char path[2 * PATH_MAX], *p;
    FILE *file;

    snprintf( path, sizeof(path), "%s/%s", root, name );
    for (p = path + strlen( root ) + 1; (p = strchr( p, '/' )); p++)
    {
        *p = 0;
        if (mkdir( path, 0755 ) && errno != EEXIST) abort();
        *p = '/';
    }
    if (!(file = fopen( path, "w" ))) abort();
    fprintf( file, "%s\n", text );
    if (fclose( file )) abort();
}

static void write_value( int cpu, const char *name, int value )
{
    char file[64], text[16];

    snprintf( file, sizeof(file), "cpu%d/%s", cpu, name );
    snprintf( text, sizeof(text), "%d", value );
    write_file( file, text );
}

static void write_sysfs( const struct test *test )
{
    cpu_set_t offline = cpus( test->offline );
    char online[1024] = "", text[32], file[64];
    int cpu, first = 0, length = 0;
    unsigned int i;

    for (i = 0; i < ARRAY_SIZE(test->clusters) && test->clusters[i].count; i++)
    {
        const struct cluster *cluster = &test->clusters[i];

        for (cpu = first; cpu < first + cluster->count; cpu++)
        {
            if (CPU_ISSET( cpu, &offline )) continue;
            length += snprintf( online + length, sizeof(online) - length, "%s%d", length ? "," : "", cpu );
            if (!(test->missing & NO_CAPACITY)) write_value( cpu, "cpu_capacity", cluster->capacity );
            if (!(test->missing & NO_CPUFREQ)) write_value( cpu, "cpufreq/cpuinfo_max_freq", cluster->max_freq );
            if (!(test->missing & NO_PACKAGE)) write_value( cpu, "topology/physical_package_id", cluster->package );
            if (test->missing & NO_CLUSTER) continue;
            snprintf( text, sizeof(text), "%d-%d", first, first + cluster->count - 1 );
            snprintf( file, sizeof(file), "cpu%d/topology/cluster_cpus_list", cpu );
            write_file( file, test->missing & BAD_CLUSTER ? "0-x" : text );
        }
        first += cluster->count;
    }
    if (!(test->missing & NO_SYSFS)) write_file( "online", online );
}

/* returns the number of the failed check */
static int run( const struct test *test )
{
    const char *name = test->name ? test->name : QUEUE;
    cpu_set_t set, before;
    int cpu, count;

    set = cpus( test->topology );
    for (cpu = 0; cpu < CPU_SETSIZE; cpu++)
        if (CPU_ISSET( cpu, &set )) topology.host_cpu_id[topology.cpu_count++] = cpu;
    affinity = before = cpus( test->current ? test->current : test->topology );
    set_error = test->error;
    unsetenv( "AURORA_VKD3D_SIBLING_AFFINITY" );
    if (test->env) setenv( "AURORA_VKD3D_SIBLING_AFFINITY", test->env, 1 );

    set_queue_thread_affinity( TID, name, strlen( name ));

    set = test->expected ? cpus( test->expected ) : before;
    if (!CPU_EQUAL( &affinity, &set )) return 1;
    if (set_calls != (test->expected || test->error)) return 2;
    /* other threads and an unset topology cost nothing */
    if ((!is_graphics_queue_thread( name, strlen( name )) || !test->topology) && opens) return 3;

    /* a second name keeps the new place, a second thread doesn't read sysfs again */
    count = opens;
    set_queue_thread_affinity( TID, name, strlen( name ));
    if (!CPU_EQUAL( &affinity, &set )) return 4;
    affinity = before;
    set_queue_thread_affinity( TID, "vkd3d_fence", strlen( "vkd3d_fence" ));
    if (count && opens != count) return 5;
    return 0;
}

static int check_cpu_lists(void)
{
    static const char * const bad[] = { "", "\n", "-", "1-", "-1", "3-1", "1,", ",1", "1 2", "1024",
                                        "0-1024", "99999999999999999999", "0-5x" };
    cpu_set_t set;
    unsigned int i;

    for (i = 0; i < ARRAY_SIZE(bad); i++)
        if (parse_cpu_list( bad[i], &set )) return printf( "accepted list \"%s\"\n", bad[i] );
    if (!parse_cpu_list( "0-2,5,1023\n", &set ) || CPU_COUNT( &set ) != 5 || !CPU_ISSET( 1023, &set ))
        return printf( "rejected a valid list\n" );
    return 0;
}

int main( int argc, char **argv )
{
    unsigned int i, failures = 0;

    if (argc != 2)
    {
        fprintf( stderr, "usage: %s EMPTY_DIRECTORY\n", argv[0] );
        return 2;
    }
    if (check_cpu_lists()) failures++;
    for (i = 0; i < ARRAY_SIZE(tests); i++)
    {
        int status;
        pid_t pid;

        snprintf( root, sizeof(root), "%s/%u", argv[1], i );
        if (mkdir( root, 0755 )) abort();
        write_sysfs( &tests[i] );
        fflush( stdout );
        if (!(pid = fork())) exit( run( &tests[i] ));
        if (pid == -1 || waitpid( pid, &status, 0 ) != pid) abort();
        if (!status) continue;
        printf( "FAIL %s (status %#x)\n", tests[i].what, status );
        failures++;
    }
    printf( "%u cases, %u failures\n", (unsigned int)ARRAY_SIZE(tests), failures );
    return failures != 0;
}
