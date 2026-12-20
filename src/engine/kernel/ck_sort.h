#ifndef ENG_KERNEL_CK_SORT_H
#define ENG_KERNEL_CK_SORT_H

#include <stddef.h>

/* XArray::Sort uses the Windows CRT partition and short sort. Equal keys
   change places, which affects both script scheduling and data row iteration.
   Keep indexes local to this call so rows can move without a scratch buffer. */
typedef int (*eng_sort_compare_t)(void *context, size_t a, size_t b);
typedef void (*eng_sort_swap_t)(void *context, size_t a, size_t b);

static inline void eng_sort_range(void *context, size_t lo, size_t hi,
                                  eng_sort_compare_t compare, eng_sort_swap_t swap)
{
    while (hi > lo && hi - lo >= 8) {
        size_t mid = lo + (hi - lo + 1) / 2;
        if (compare(context, lo, mid) > 0) swap(context, lo, mid);
        if (compare(context, lo, hi) > 0) swap(context, lo, hi);
        if (compare(context, mid, hi) > 0) swap(context, mid, hi);
        size_t left = lo, right = hi;
        for (;;) {
            do {
                ++left;
            } while (left <= hi && (left == mid || compare(context, left, mid) <= 0));
            do {
                --right;
            } while (right > mid && compare(context, right, mid) > 0);
            if (right < left) break;
            swap(context, left, right);
            if (mid == right) mid = left;
        }
        while (right > lo && (right == mid || compare(context, right, mid) == 0)) --right;
        /* Only recurse into the smaller partition. */
        if (left > hi || right - lo >= hi - left) {
            if (left < hi) eng_sort_range(context, left, hi, compare, swap);
            hi = right;
        } else {
            if (lo < right) eng_sort_range(context, lo, right, compare, swap);
            lo = left;
        }
    }
    while (hi > lo) {
        size_t last = lo;
        for (size_t i = lo + 1; i <= hi; ++i) {
            if (compare(context, i, last) > 0) last = i;
        }
        if (last != hi) swap(context, last, hi);
        --hi;
    }
}

static inline void eng_ck_sort(void *context, size_t count,
                               eng_sort_compare_t compare, eng_sort_swap_t swap)
{
    if (count > 1) eng_sort_range(context, 0, count - 1, compare, swap);
}

#endif /* ENG_KERNEL_CK_SORT_H */
