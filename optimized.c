/*
 * optimized.c - LiftLog, final optimized version.
 *
 * Reads a workout log (user_id,YYYY-MM-DD,exercise,weight,reps per line) and
 * reports, for every lifter and exercise: best estimated one-rep max (Epley),
 * personal record (heaviest weight), total volume and set count, plus each
 * lifter's total volume and best training week. For every valid input it
 * prints exactly the same report as baseline.c.
 *
 * How it is fast (each choice is explained again where it is made):
 *
 *   1. Contiguous memory (Units 2-4). The log is memory-mapped, so the OS
 *      hands the program its file-cache pages directly with no copy. Every
 *      set becomes a 12-byte `struct Set` in one array that is allocated
 *      once. Exercise names are interned once into an arena, and each set
 *      stores a 1-byte id instead of a pointer to its own string. The program
 *      makes under 20 heap allocations in total; the baseline makes two per
 *      set (10.4 million for a 5M-set log).
 *
 *   2. Hand-written parser (Unit 5). One forward pass over the file converts
 *      digits directly and finds line ends as it goes, replacing
 *      strtok/atoi/atof/sscanf. It validates every field, so malformed lines
 *      are rejected and counted instead of silently becoming zeros.
 *
 *   3. Fixed-point weights. Weights are stored as integer hundredths. PR and
 *      volume become exact integer max/add operations, and weight_c / 100.0
 *      is exactly the double atof() returns (IEEE division is correctly
 *      rounded), so the report matches the baseline digit for digit.
 *
 *   4. Cache-aware stats strategy (Unit 7). If the per-lifter stats table is
 *      small enough to stay in cache, sets update it directly in file order
 *      ("dense"). Otherwise the sets are radix-sorted by user so each
 *      lifter's few hundred bytes of stats stay in L1 while their sets
 *      stream past ("sort"), which also keeps memory independent of how
 *      large or sparse the user IDs are.
 *
 *   5. Work moved out of the hot loop (Units 5-6). The week number is
 *      computed while parsing, 1 + reps/30 comes from a precomputed table,
 *      and the per-set update is one static inline function.
 *
 * Usage:   optimized LOG.csv > report.txt
 * The report goes to stdout. Timing, allocation counts, the strategy used and
 * the number of skipped (malformed) lines go to stderr.
 * Exit status: 0 success, 1 usage or I/O error, 2 input exceeds a limit.
 *
 * Environment (for experiments and tests only):
 *   LIFTLOG_STRATEGY=dense|sort   force a stats strategy instead of choosing
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* clock_gettime, mmap */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include "liftlog_common.h"   /* on Windows this also includes <windows.h> */
#ifndef _WIN32
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

/* ------------------------------------------------------------------------ */
/* Limits (documented in the README). Inputs beyond them are rejected with  */
/* a clear message instead of misbehaving.                                  */
/* ------------------------------------------------------------------------ */
#define MAX_EXERCISES     256        /* exercise ids fit in one byte         */
#define MAX_NAME_LEN      63         /* bytes per exercise name              */
#define NAME_ARENA_BYTES  (MAX_EXERCISES * (MAX_NAME_LEN + 1))
#define HASH_SLOTS        512        /* power of two, > 2 * MAX_EXERCISES     */
#define MAX_USER_ID       INT_MAX    /* the baseline keeps user ids in an int */
#define MAX_WEIGHT_C      100000000u /* 1,000,000.00 in hundredths           */
#define MAX_REPS          65535      /* reps are stored in 16 bits           */

/* Largest stats table (bytes) for the "dense" strategy. Chosen from the
 * working-set experiment in experiments/locality.sh (2M sets, i7-11800H with
 * a 24 MB shared L3): at a 9.5 MB table dense took 31 ns/set vs 38 for sort;
 * at 18.9 MB dense jumped to 81 ns/set vs 46 for sort, because the table
 * plus the streaming input no longer fit in L3 and random updates go to
 * DRAM. 16 MB sits between the two measured points. */
#define DENSE_TABLE_BUDGET ((size_t)16 << 20)

/* ------------------------------------------------------------------------ */
/* Resource counting. Every heap allocation (and the file mapping) goes     */
/* through these wrappers; equal totals at exit prove nothing leaked.      */
/* ------------------------------------------------------------------------ */
static long malloc_calls = 0;
static long free_calls = 0;

static void *counted_malloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fprintf(stderr, "error: out of memory (%zu bytes)\n", n); exit(1); }
    malloc_calls++;
    return p;
}

static void *counted_calloc(size_t count, size_t n)
{
    void *p = calloc(count ? count : 1, n ? n : 1);
    if (!p) { fprintf(stderr, "error: out of memory (%zu x %zu bytes)\n", count, n); exit(1); }
    malloc_calls++;
    return p;
}

/* Growing or shrinking a block releases the old one and acquires a new one,
 * so it counts as one of each. */
static void *counted_realloc(void *old, size_t n)
{
    void *p = realloc(old, n ? n : 1);
    if (!p) { fprintf(stderr, "error: out of memory (%zu bytes)\n", n); exit(1); }
    malloc_calls++;
    if (old) free_calls++;
    return p;
}

static void counted_free(void *p)
{
    if (p) { free(p); free_calls++; }
}

/* ------------------------------------------------------------------------ */
/* Data structures                                                          */
/* ------------------------------------------------------------------------ */

/* One set. Fields are ordered largest to smallest, so there is no padding:
 * 12 bytes, no pointers, 5.3 sets per 64-byte cache line. (The baseline's
 * SetNode is 40-48 bytes plus a separately allocated name string.) */
struct Set {
    uint32_t user_id;
    uint32_t weight_c;     /* weight in hundredths: 185.5 -> 18550        */
    uint16_t reps;
    uint8_t  exercise_id;  /* index into the interned names               */
    uint8_t  week;         /* 0..MAX_WEEKS-1, computed once while parsing */
};
_Static_assert(sizeof(struct Set) == 12, "struct Set must stay 12 bytes");

/* Running totals for one (lifter, exercise) pair: 24 bytes. One lifter with
 * 20 exercises needs 480 bytes of these, well inside a 48 KB L1 cache. */
struct Acc {
    double   best_e1rm;
    uint64_t volume_c;     /* exact sum of weight_c * reps                */
    uint32_t pr_c;         /* heaviest weight_c                           */
    uint32_t sets;
};

/* One output line for an exercise. */
struct ExRecord {
    double   best_e1rm;
    uint64_t volume_c;
    uint32_t pr_c;
    uint32_t sets;
    uint32_t exercise_id;
    uint32_t unused;
};

/* One output header line for a lifter, plus which records belong to them. */
struct UserRecord {
    uint64_t total_c;
    uint64_t best_week_c;
    uint32_t user_id;
    uint32_t best_week;
    size_t   first_record;
    size_t   num_records;
};

/* Growable output arrays (doubling growth, so only a few reallocations). */
struct Results {
    struct UserRecord *users;
    size_t num_users, cap_users;
    struct ExRecord *records;
    size_t num_records, cap_records;
};

/* ------------------------------------------------------------------------ */
/* Exercise-name interning: each distinct name is stored once in an arena;  */
/* a small open-addressing hash table maps a name to its 1-byte id.         */
/* ------------------------------------------------------------------------ */
struct Interner {
    char       *arena;
    size_t      arena_used;
    const char *names[MAX_EXERCISES];
    uint8_t     lens[MAX_EXERCISES];
    int         count;
    int16_t     slots[HASH_SLOTS];     /* -1 = empty, else exercise id */
};

#define FNV_OFFSET 2166136261u
#define FNV_PRIME  16777619u

/* Returns the id for name[0..len) whose FNV-1a hash is `hash`, adding the
 * name the first time it is seen. The parser computes the hash while it
 * scans the name, so each byte is read only once. */
static int intern(struct Interner *in, const char *name, size_t len, uint32_t hash)
{
    uint32_t i = hash & (HASH_SLOTS - 1);
    while (in->slots[i] >= 0) {
        int id = in->slots[i];
        if (in->lens[id] == len && memcmp(in->names[id], name, len) == 0)
            return id;
        i = (i + 1) & (HASH_SLOTS - 1);
    }
    if (in->count >= MAX_EXERCISES) {
        fprintf(stderr, "error: more than %d distinct exercise names\n", MAX_EXERCISES);
        exit(2);
    }
    char *dst = in->arena + in->arena_used;   /* fits: len <= MAX_NAME_LEN */
    memcpy(dst, name, len);
    dst[len] = '\0';
    in->arena_used += len + 1;
    in->names[in->count] = dst;
    in->lens[in->count] = (uint8_t)len;
    in->slots[i] = (int16_t)in->count;
    return in->count++;
}

/* ------------------------------------------------------------------------ */
/* Loading: memory-map the file. The parser reads the OS file-cache pages   */
/* directly, so there is no 1:1 copy into a heap buffer and no extra memory */
/* the size of the file.                                                    */
/* ------------------------------------------------------------------------ */
struct MappedFile {
    const char *data;
    size_t size;
#ifdef _WIN32
    HANDLE file, mapping;
#else
    int fd;
#endif
};

static void map_file(const char *path, struct MappedFile *mf)
{
    memset(mf, 0, sizeof *mf);
#ifdef _WIN32
    mf->file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (mf->file == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "error: cannot open %s (Windows error %lu)\n", path, GetLastError());
        exit(1);
    }
    LARGE_INTEGER size;
    if (!GetFileSizeEx(mf->file, &size)) {
        fprintf(stderr, "error: cannot read size of %s\n", path);
        exit(1);
    }
    mf->size = (size_t)size.QuadPart;
    if (mf->size == 0) return;                    /* empty file: nothing to map */
    mf->mapping = CreateFileMappingA(mf->file, NULL, PAGE_READONLY, 0, 0, NULL);
    if (!mf->mapping) { fprintf(stderr, "error: cannot map %s\n", path); exit(1); }
    mf->data = MapViewOfFile(mf->mapping, FILE_MAP_READ, 0, 0, 0);
    if (!mf->data) { fprintf(stderr, "error: cannot map %s\n", path); exit(1); }
#else
    mf->fd = open(path, O_RDONLY);
    if (mf->fd < 0) { perror(path); exit(1); }
    struct stat st;
    if (fstat(mf->fd, &st) != 0) { perror(path); exit(1); }
    if (!S_ISREG(st.st_mode)) { fprintf(stderr, "error: %s is not a regular file\n", path); exit(1); }
    mf->size = (size_t)st.st_size;
    if (mf->size == 0) return;
    void *p = mmap(NULL, mf->size, PROT_READ, MAP_PRIVATE, mf->fd, 0);
    if (p == MAP_FAILED) { perror(path); exit(1); }
    posix_madvise(p, mf->size, POSIX_MADV_SEQUENTIAL);   /* hint: read-ahead */
    mf->data = p;
#endif
    malloc_calls++;                               /* the mapping is a resource */
}

static void unmap_file(struct MappedFile *mf)
{
#ifdef _WIN32
    if (mf->data) { UnmapViewOfFile(mf->data); free_calls++; }
    if (mf->mapping) CloseHandle(mf->mapping);
    CloseHandle(mf->file);
#else
    if (mf->data) { munmap((void *)mf->data, mf->size); free_calls++; }
    close(mf->fd);
#endif
    mf->data = NULL;
}

static inline int is_digit(char c) { return c >= '0' && c <= '9'; }

/* Parses an unsigned decimal integer that must not exceed `limit`.
 * Returns the position after the digits, or NULL if invalid. */
static inline const char *parse_uint(const char *p, const char *end,
                                     uint64_t limit, uint64_t *out)
{
    if (p >= end || !is_digit(*p)) return NULL;
    uint64_t v = 0;
    do {
        v = v * 10 + (uint64_t)(*p - '0');
        if (v > limit) return NULL;
        p++;
    } while (p < end && is_digit(*p));
    *out = v;
    return p;
}

static inline int days_in_month(int y, int m)
{
    static const int dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return dim[m - 1] + (m == 2 && leap);
}

/* Parses exactly YYYY-MM-DD and checks that the date exists. */
static inline const char *parse_date(const char *p, const char *end, long *days)
{
    if (end - p < 10) return NULL;
    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) { if (p[i] != '-') return NULL; }
        else if (!is_digit(p[i])) return NULL;
    }
    int y = (p[0] - '0') * 1000 + (p[1] - '0') * 100 + (p[2] - '0') * 10 + (p[3] - '0');
    int m = (p[5] - '0') * 10 + (p[6] - '0');
    int d = (p[8] - '0') * 10 + (p[9] - '0');
    if (m < 1 || m > 12 || d < 1 || d > days_in_month(y, m)) return NULL;
    *days = days_from_civil(y, m, d);
    return p + 10;
}

/* Parses a weight such as 185, 185.5 or 185.25 into hundredths.
 * More than two decimal places is rejected rather than silently rounded. */
static inline const char *parse_weight(const char *p, const char *end, uint32_t *out)
{
    uint64_t whole;
    p = parse_uint(p, end, MAX_WEIGHT_C / 100, &whole);
    if (!p) return NULL;
    uint64_t c = whole * 100;
    if (p < end && *p == '.') {
        p++;
        if (p < end && is_digit(*p)) { c += (uint64_t)(*p - '0') * 10; p++; }
        if (p < end && is_digit(*p)) { c += (uint64_t)(*p - '0'); p++; }
        if (p < end && is_digit(*p)) return NULL;
    }
    if (c > MAX_WEIGHT_C) return NULL;
    *out = (uint32_t)c;
    return p;
}

/* Week index exactly as the baseline computes it: (day - start) / 7,
 * clamped to [0, MAX_WEEKS-1]. Done once per set here, not in the hot loop. */
static inline uint8_t week_of(long days, long start)
{
    long w = (days - start) / 7;
    if (w < 0) w = 0;
    if (w >= MAX_WEEKS) w = MAX_WEEKS - 1;
    return (uint8_t)w;
}

/* Parses one line starting at p into *s, reading forward until the line
 * ends ('\n', "\r\n" or end of file). The field parsers stop at the first
 * unexpected byte, so they never run past a newline. Returns a pointer just
 * past the line terminator, or NULL if the line is invalid. */
static const char *parse_line(const char *p, const char *end, long start,
                              struct Interner *in, struct Set *s)
{
    uint64_t v;
    long days;
    uint32_t weight_c;

    if (!(p = parse_uint(p, end, MAX_USER_ID, &v)) || p >= end || *p++ != ',') return NULL;
    s->user_id = (uint32_t)v;

    if (!(p = parse_date(p, end, &days)) || p >= end || *p++ != ',') return NULL;
    s->week = week_of(days, start);

    /* Exercise name: hash while scanning for the comma (one read per byte). */
    const char *name = p;
    uint32_t h = FNV_OFFSET;
    while (p < end && *p != ',' && *p != '\n') { h ^= (unsigned char)*p; h *= FNV_PRIME; p++; }
    size_t len = (size_t)(p - name);
    if (p >= end || *p != ',' || len == 0 || len > MAX_NAME_LEN) return NULL;
    s->exercise_id = (uint8_t)intern(in, name, len, h);
    p++;

    if (!(p = parse_weight(p, end, &weight_c)) || p >= end || *p++ != ',') return NULL;
    s->weight_c = weight_c;

    if (!(p = parse_uint(p, end, MAX_REPS, &v))) return NULL;
    s->reps = (uint16_t)v;

    /* The line must end right after reps. */
    if (p < end && *p == '\r') p++;
    if (p == end) return p;
    if (*p == '\n') return p + 1;
    return NULL;
}

/* Shortest possible valid line: "0,2024-01-01,a,0,0" (18 bytes) plus its
 * newline. Used to bound the number of sets without a counting pass. */
#define MIN_LINE_BYTES 19

/* Parses every line into one array of struct Set.
 * Blank lines are ignored; invalid lines are counted in *skipped. */
static struct Set *parse_log(const char *buf, size_t size, long start, struct Interner *in,
                             size_t *count, size_t *skipped, uint32_t *max_user,
                             uint16_t *max_reps)
{
    /* Allocate once for the most sets the file could possibly hold instead
     * of making a separate pass to count newlines. Pages that are never
     * written are never touched, and the array is trimmed to size below. */
    size_t cap = size / MIN_LINE_BYTES + 1;
    struct Set *sets = counted_malloc(cap * sizeof *sets);

    const char *p = buf, *end = buf + size;
    size_t n = 0, bad = 0;
    uint32_t mu = 0;
    uint16_t mr = 0;
    while (p < end) {
        /* Blank lines (LF or CRLF) are ignored, as in the baseline. */
        if (*p == '\n') { p++; continue; }
        if (*p == '\r' && (p + 1 == end || p[1] == '\n')) { p += (p + 1 == end) ? 1 : 2; continue; }

        struct Set *s = &sets[n];
        const char *next = parse_line(p, end, start, in, s);
        if (next) {
            if (s->user_id > mu) mu = s->user_id;
            if (s->reps > mr) mr = s->reps;
            n++;
            p = next;
        } else {
            bad++;                            /* rare: skip to the next line */
            const char *nl = memchr(p, '\n', (size_t)(end - p));
            p = nl ? nl + 1 : end;
        }
    }
    *count = n;
    *skipped = bad;
    *max_user = mu;
    *max_reps = mr;
    return counted_realloc(sets, (n ? n : 1) * sizeof *sets);   /* trim */
}

/* ------------------------------------------------------------------------ */
/* Stats                                                                    */
/* ------------------------------------------------------------------------ */

/* epley_factor[r] = 1 + r/30, computed exactly as the baseline computes it,
 * so weight * epley_factor[reps] is bit-identical to the baseline's e1rm
 * while removing a division from the hot loop. */
static double *init_epley(uint16_t max_reps)
{
    double *f = counted_malloc(((size_t)max_reps + 1) * sizeof *f);
    for (int r = 0; r <= max_reps; r++)
        f[r] = 1.0 + r / 30.0;
    return f;
}

/* The per-set work, shared by both strategies. Integer max/add for PR and
 * volume; one divide and one multiply for e1rm. */
static inline void update(struct Acc *a, uint64_t *weekly, const struct Set *s,
                          const double *factor)
{
    uint64_t vol = (uint64_t)s->weight_c * s->reps;               /* exact */
    double e1rm = (s->weight_c / 100.0) * factor[s->reps];
    if (e1rm > a->best_e1rm) a->best_e1rm = e1rm;
    if (s->weight_c > a->pr_c) a->pr_c = s->weight_c;
    a->volume_c += vol;
    a->sets++;
    weekly[s->week] += vol;
}

static struct ExRecord *new_record(struct Results *res)
{
    if (res->num_records == res->cap_records) {
        res->cap_records = res->cap_records ? res->cap_records * 2 : 16384;
        res->records = counted_realloc(res->records, res->cap_records * sizeof *res->records);
    }
    return &res->records[res->num_records++];
}

/* Appends one lifter's report lines: header totals plus one record per
 * exercise they trained, in exercise-name order (to match the baseline). */
static void emit_user(struct Results *res, uint32_t user, const struct Acc *acc,
                      const uint64_t *weekly, int num_ex, const int *name_order)
{
    struct UserRecord u;
    u.user_id = user;
    u.total_c = 0;
    u.best_week = 0;
    u.best_week_c = weekly[0];
    for (int w = 0; w < MAX_WEEKS; w++) {
        u.total_c += weekly[w];
        if (weekly[w] > u.best_week_c) { u.best_week_c = weekly[w]; u.best_week = (uint32_t)w; }
    }
    u.first_record = res->num_records;
    for (int k = 0; k < num_ex; k++) {
        const struct Acc *a = &acc[name_order[k]];
        if (!a->sets) continue;
        struct ExRecord *r = new_record(res);
        r->best_e1rm = a->best_e1rm;
        r->volume_c = a->volume_c;
        r->pr_c = a->pr_c;
        r->sets = a->sets;
        r->exercise_id = (uint32_t)name_order[k];
        r->unused = 0;
    }
    u.num_records = res->num_records - u.first_record;

    if (res->num_users == res->cap_users) {
        res->cap_users = res->cap_users ? res->cap_users * 2 : 1024;
        res->users = counted_realloc(res->users, res->cap_users * sizeof *res->users);
    }
    res->users[res->num_users++] = u;
}

/* Strategy "dense": one table row per user id, updated in file order.
 * Fast while the table fits in cache (each update is one indexed write). */
static void stats_dense(const struct Set *sets, size_t n, uint32_t max_user, int num_ex,
                        const int *name_order, const double *factor, struct Results *res)
{
    size_t rows = (size_t)max_user + 1;
    struct Acc *acc = counted_calloc(rows * (size_t)num_ex, sizeof *acc);
    uint64_t *weekly = counted_calloc(rows * MAX_WEEKS, sizeof *weekly);
    uint32_t *seen = counted_calloc(rows, sizeof *seen);

    for (size_t i = 0; i < n; i++) {                       /* hot loop */
        const struct Set *s = &sets[i];
        update(&acc[(size_t)s->user_id * num_ex + s->exercise_id],
               &weekly[(size_t)s->user_id * MAX_WEEKS], s, factor);
        seen[s->user_id] = 1;
    }
    for (size_t u = 0; u < rows; u++)
        if (seen[u])
            emit_user(res, (uint32_t)u, &acc[u * num_ex], &weekly[u * MAX_WEEKS],
                      num_ex, name_order);

    counted_free(seen);
    counted_free(weekly);
    counted_free(acc);
}

/* LSD radix sort on user_id with 16-bit digits: stable, O(n), no
 * comparisons. Ids below 65,536 need a single counting-sort pass. */
static void sort_by_user(struct Set **data, size_t n, uint32_t max_user)
{
    if (n < 2) return;
    size_t *count = counted_malloc(65536 * sizeof *count);
    struct Set *src = *data;
    struct Set *dst = counted_malloc(n * sizeof *dst);
    int passes = (max_user > 0xFFFF) ? 2 : 1;

    for (int pass = 0; pass < passes; pass++) {
        unsigned shift = 16u * (unsigned)pass;
        size_t buckets = (pass == passes - 1) ? (size_t)(max_user >> shift) + 1 : 65536;
        memset(count, 0, buckets * sizeof *count);
        for (size_t i = 0; i < n; i++)
            count[(src[i].user_id >> shift) & 0xFFFF]++;
        size_t sum = 0;
        for (size_t b = 0; b < buckets; b++) { size_t c = count[b]; count[b] = sum; sum += c; }
        for (size_t i = 0; i < n; i++)
            dst[count[(src[i].user_id >> shift) & 0xFFFF]++] = src[i];
        struct Set *t = src; src = dst; dst = t;
    }
    counted_free(dst);                /* whichever buffer is not the result */
    counted_free(count);
    *data = src;
}

/* Strategy "sort": group sets by user, then fold each lifter's sets into a
 * small accumulator (under 7 KB even with 256 exercises; about 1 KB with 20)
 * that stays in L1 cache. Memory is independent of the size of user ids. */
static void stats_sorted(struct Set **sets, size_t n, uint32_t max_user, int num_ex,
                         const int *name_order, const double *factor, struct Results *res)
{
    sort_by_user(sets, n, max_user);
    const struct Set *s = *sets;
    struct Acc acc[MAX_EXERCISES];
    uint64_t weekly[MAX_WEEKS];

    size_t i = 0;
    while (i < n) {
        uint32_t user = s[i].user_id;
        memset(acc, 0, (size_t)num_ex * sizeof acc[0]);
        memset(weekly, 0, sizeof weekly);
        do {                                               /* hot loop */
            update(&acc[s[i].exercise_id], weekly, &s[i], factor);
            i++;
        } while (i < n && s[i].user_id == user);
        emit_user(res, user, acc, weekly, num_ex, name_order);
    }
}

/* Picks "dense" when its table fits the cache budget, else "sort". */
static int choose_dense(uint32_t max_user, int num_ex)
{
    const char *force = getenv("LIFTLOG_STRATEGY");
    if (force && strcmp(force, "dense") == 0) return 1;
    if (force && strcmp(force, "sort") == 0) return 0;
    double bytes = ((double)max_user + 1) *
                   ((double)num_ex * sizeof(struct Acc) + MAX_WEEKS * sizeof(uint64_t));
    return bytes <= (double)DENSE_TABLE_BUDGET;
}

/* ------------------------------------------------------------------------ */
/* Report (same format as the baseline). Fixed-point values convert back    */
/* with /100.0, which yields exactly the doubles the baseline prints.       */
/* ------------------------------------------------------------------------ */
static const struct Interner *sort_ctx;

static int cmp_name(const void *a, const void *b)
{
    return strcmp(sort_ctx->names[*(const int *)a], sort_ctx->names[*(const int *)b]);
}

static void print_report(FILE *out, const struct Results *res, const struct Interner *in)
{
    for (size_t u = 0; u < res->num_users; u++) {
        const struct UserRecord *ur = &res->users[u];
        fprintf(out, "user %u: total_volume=%.1f best_week=%u week_volume=%.1f\n",
                (unsigned)ur->user_id, ur->total_c / 100.0, ur->best_week + 1,
                ur->best_week_c / 100.0);
        for (size_t k = 0; k < ur->num_records; k++) {
            const struct ExRecord *r = &res->records[ur->first_record + k];
            fprintf(out, "  %s: e1rm=%.2f pr=%.1f volume=%.1f sets=%u\n",
                    in->names[r->exercise_id], r->best_e1rm, r->pr_c / 100.0,
                    r->volume_c / 100.0, (unsigned)r->sets);
        }
    }
}

/* ------------------------------------------------------------------------ */
int main(int argc, char **argv)
{
    if (argc != 2 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        fprintf(stderr,
                "usage: %s LOG.csv > report.txt\n"
                "  LOG.csv lines: user_id,YYYY-MM-DD,exercise,weight,reps\n",
                argv[0]);
        return 1;
    }
    static char outbuf[1 << 16];
    setvbuf(stdout, outbuf, _IOFBF, sizeof outbuf);

    long start = days_from_civil(LOG_START_YEAR, 1, 1);
    struct Interner in;
    memset(&in, 0, sizeof in);
    memset(in.slots, 0xff, sizeof in.slots);              /* all slots = -1 */
    struct Results res;
    memset(&res, 0, sizeof res);
    struct MappedFile mf;

    size_t n, skipped;
    uint32_t max_user;
    uint16_t max_reps;

    /* ---- load: map the file, one parse pass ---- */
    double t0 = now_ms();
    in.arena = counted_malloc(NAME_ARENA_BYTES);
    map_file(argv[1], &mf);
    struct Set *sets = parse_log(mf.data, mf.size, start, &in, &n, &skipped,
                                 &max_user, &max_reps);
    unmap_file(&mf);                     /* names were copied into the arena */
    double t1 = now_ms();

    /* Exercise ids in name order, so the output order matches the baseline. */
    int num_ex = in.count;
    int *name_order = counted_malloc((size_t)(num_ex ? num_ex : 1) * sizeof *name_order);
    for (int e = 0; e < num_ex; e++) name_order[e] = e;
    sort_ctx = &in;
    qsort(name_order, (size_t)num_ex, sizeof *name_order, cmp_name);

    /* ---- process ---- */
    double t2 = now_ms();
    double *factor = init_epley(max_reps);
    int dense = n > 0 && choose_dense(max_user, num_ex);
    if (dense)
        stats_dense(sets, n, max_user, num_ex, name_order, factor, &res);
    else
        stats_sorted(&sets, n, max_user, num_ex, name_order, factor, &res);
    double t3 = now_ms();

    print_report(stdout, &res, &in);
    fflush(stdout);

    /* ---- cleanup: every allocation is released ---- */
    double t4 = now_ms();
    counted_free(sets);
    counted_free(factor);
    counted_free(name_order);
    counted_free(res.records);
    counted_free(res.users);
    counted_free(in.arena);
    double t5 = now_ms();

    double load_ms = t1 - t0, process_ms = t3 - t2, cleanup_ms = t5 - t4;
    fprintf(stderr,
            "optimized: sets=%zu load_ms=%.2f process_ms=%.2f cleanup_ms=%.2f "
            "total_ms=%.2f mallocs=%ld frees=%ld skipped=%zu strategy=%s\n",
            n, load_ms, process_ms, cleanup_ms, load_ms + process_ms + cleanup_ms,
            malloc_calls, free_calls, skipped, dense ? "dense" : "sort");
    return 0;
}
