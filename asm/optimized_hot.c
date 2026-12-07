/* Paste into https://godbolt.org  (x86-64 gcc 13.2, flags: -O2)
 * The performance-critical code of the final optimized.c, self-contained:
 * the per-set update() and the two hot loops that call it
 * (stats_dense: direct table updates; stats_sorted: per-lifter L1 accumulator).
 * Copied from optimized.c without changes except that table allocation and
 * report emission are left out. */
#include <stdint.h>
#include <stddef.h>

#define MAX_WEEKS 64

struct Set {                 /* 12 bytes, no padding, no pointers */
    uint32_t user_id;
    uint32_t weight_c;       /* weight in hundredths of a pound */
    uint16_t reps;
    uint8_t  exercise_id;
    uint8_t  week;
};

struct Acc {                 /* 24 bytes per (lifter, exercise) */
    double   best_e1rm;
    uint64_t volume_c;
    uint32_t pr_c;
    uint32_t sets;
};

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

/* Strategy "dense": hot loop of stats_dense(). */
void dense_loop(const struct Set *sets, size_t n, int num_ex, const double *factor,
                struct Acc *acc, uint64_t *weekly, uint32_t *seen)
{
    for (size_t i = 0; i < n; i++) {
        const struct Set *s = &sets[i];
        update(&acc[(size_t)s->user_id * num_ex + s->exercise_id],
               &weekly[(size_t)s->user_id * MAX_WEEKS], s, factor);
        seen[s->user_id] = 1;
    }
}

/* Strategy "sort": inner loop of stats_sorted() for one lifter's run of
 * sets (the array is already radix-sorted by user_id). Returns the index
 * of the first set of the next lifter. */
size_t sorted_run(const struct Set *s, size_t i, size_t n, const double *factor,
                  struct Acc *acc, uint64_t *weekly)
{
    uint32_t user = s[i].user_id;
    do {
        update(&acc[s[i].exercise_id], weekly, &s[i], factor);
        i++;
    } while (i < n && s[i].user_id == user);
    return i;
}
