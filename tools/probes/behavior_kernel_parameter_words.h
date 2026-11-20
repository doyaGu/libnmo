#ifndef BEHAVIOR_KERNEL_PARAMETER_WORDS_H
#define BEHAVIOR_KERNEL_PARAMETER_WORDS_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Dense BIR word identities for this fixed graph. Each row ends with a
 * passive snapshot in this order. Never ask an operation output to update. */
enum { K_WORDS = 6, COPY_WORDS = 11 };
enum kernel_fixture { K_DELAY, K_PARAMETERS, K_COPY_FAILURE, K_IDENTITY_DEMAND, K_FALLBACK,
                      K_FALLBACK_MISSING_FIRST, K_FALLBACK_NO_FIRST_SLOT, K_FALLBACK_NO_OUTPUT, K_BOOL_AND, K_BOOL_OR, K_BOOL_XOR };
static inline int k_is_binary_bool(enum kernel_fixture fixture)
{
    return fixture == K_BOOL_AND || fixture == K_BOOL_OR || fixture == K_BOOL_XOR;
}
static inline int k_is_fallback(enum kernel_fixture fixture)
{
    return fixture >= K_FALLBACK && fixture <= K_FALLBACK_NO_OUTPUT;
}
/* The first two pairs address the two fallback operations. Only the absent-slot
 * fixture has a third root pin for directly demanding the shared NOT. */
static inline int k_fallback_slot(enum kernel_fixture fixture, unsigned action)
{
    if (fixture == K_FALLBACK_NO_OUTPUT) return action == 0 ? 1 : action == 2 ? 0 : -1;
    if (action < 4) return action < 2 ? 1 : 0;
    return fixture == K_FALLBACK_NO_FIRST_SLOT && action == 5 ? 2 : -1;
}
static inline enum kernel_fixture k_fixture_option(const char *arg)
{
    if (!strcmp(arg, "--fallback")) return K_FALLBACK;
    if (!strcmp(arg, "--fallback-missing-first")) return K_FALLBACK_MISSING_FIRST;
    if (!strcmp(arg, "--fallback-no-first-slot")) return K_FALLBACK_NO_FIRST_SLOT;
    if (!strcmp(arg, "--fallback-no-output")) return K_FALLBACK_NO_OUTPUT;
    if (!strcmp(arg, "--identity-demand")) return K_IDENTITY_DEMAND;
    if (!strcmp(arg, "--copy-failure")) return K_COPY_FAILURE;
    if (!strcmp(arg, "--parameters")) return K_PARAMETERS;
    if (!strcmp(arg, "--bool-and")) return K_BOOL_AND;
    if (!strcmp(arg, "--bool-xor")) return K_BOOL_XOR;
    if (!strcmp(arg, "--bool-or")) return K_BOOL_OR;
    return K_DELAY;
}
static inline const char *k_graph_name(enum kernel_fixture fixture)
{
    switch (fixture) {
    case K_FALLBACK: return "KernelFallback";
    case K_FALLBACK_MISSING_FIRST: return "KernelFallbackMissingFirst";
    case K_FALLBACK_NO_FIRST_SLOT: return "KernelFallbackNoFirstSlot";
    case K_FALLBACK_NO_OUTPUT: return "KernelFallbackNoOutput";
    case K_IDENTITY_DEMAND: return "KernelIdentityDemand";
    case K_COPY_FAILURE: return "KernelCopyFailure";
    case K_PARAMETERS: return "KernelParameters";
    case K_BOOL_XOR: return "KernelBoolXor";
    case K_BOOL_OR: return "KernelBoolOr";
    case K_BOOL_AND: return "KernelBoolAnd";
    default: return "KernelDelay";
    }
}
/* Four locals, three graph outputs, then the outputs of the five operations. */
enum { BINARY_LEFT_NOT = 7, BINARY_BOTH = 9, BINARY_WORDS = 12 };
static const char *const binary_names[BINARY_WORDS] = {
    "ALeftSeed", "ARightSeed", "ASibling", "AOutLeaf", "ALeftRelay", "ARightRelay",
    "AOutRelay", "ALeftNot", "ARightNot", "ABoth", "ANoLeft", "ANoRight"
};
static inline const char *k_missing_bool_pin(enum kernel_fixture fixture, int side)
{
    if (fixture == K_BOOL_XOR) return side == 0 ? "XorMissingLeft" : "XorMissingRight";
    return side == 0 ? "OrMissingLeft" : "OrMissingRight";
}
static const uint32_t binary_initial[BINARY_WORDS] = {0, 0, 32, 33, 41, 42, 43, 0, 0, 71, 81, 91};
static const char *const k_word_names[K_WORDS] = {
    "KSeed", "KLeaf", "KGuard", "KRelay", "KResult", "KMissing"
};
/* Storage order in the BIR exported from the two root parameter inputs. */
static const char *const fallback_names[] = {
    "FAccepted", "FNot", "FSeed", "FSrcRelay", "FSrcLeaf", "FDstRelay",
    "FDstLeaf", "FSibling", "FRejected", "FBadLeaf"
};
enum { F_FIRST_OUT = 0, F_NOT = 1, F_SECOND_OUT = 8 };
static inline const char *k_fallback_name(enum kernel_fixture fixture, int word)
{
    if (fixture == K_FALLBACK_NO_FIRST_SLOT) {
        if (word == F_FIRST_OUT) return "FAbsentSlot";
        if (word == F_SECOND_OUT) return "FEmptySlot";
        if (word == 9) return "FEmptyLeaf";
    }
    if (fixture == K_FALLBACK_MISSING_FIRST) {
        if (word == F_FIRST_OUT) return "FMissing";
        if (word == F_SECOND_OUT) return "FControl";
        if (word == 9) return "FControlLeaf";
    }
    return fallback_names[word];
}
static inline int k_fallback_local(int word)
{
    return word == 2 || word == 4 || word == 6 || word == 7 || word == 9;
}
enum { FALLBACK_WORDS = sizeof(fallback_names) / sizeof(fallback_names[0]) };
static inline int k_fallback_words(enum kernel_fixture fixture)
{
    /* The outputless operation has neither the second output word nor its leaf. */
    return fixture == K_FALLBACK_NO_OUTPUT ? F_SECOND_OUT : FALLBACK_WORDS;
}
/* CKFile omits cached operation results. Seed storage before observing any
 * demand, leaving the downstream sentinels independent. */
enum { FALLBACK_ACCEPTED_INITIAL = 71, FALLBACK_REJECTED_INITIAL = 0x40000000 };
static inline uint32_t k_fallback_initial(enum kernel_fixture fixture, int slot)
{
    if (!slot) return FALLBACK_ACCEPTED_INITIAL;
    return fixture == K_FALLBACK ? FALLBACK_REJECTED_INITIAL : 61;
}
static inline void k_print_words(const uint32_t *words, int count)
{
    for (int i = 0; i < count; ++i) printf(" %u", (unsigned)words[i]);
    putchar('\n');
}
#endif
