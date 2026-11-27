#ifndef BEHAVIOR_KERNEL_PARAMETER_WORDS_H
#define BEHAVIOR_KERNEL_PARAMETER_WORDS_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A unary signature uses the same feedback and raw-copy graph, with a NONE
 * second slot. The manifest chooses a registered result/input combination. */
static inline const char *k_unary_tag(void) { return getenv("NMO_PROBE_UNARY"); }

/* In the Per Second graph the unused right stimulus supplies milliseconds.
 * The raw input's copy to word 9 changes the clock inside its active getter. */
static inline int k_vector_clock(void)
{
    const char *tag = k_unary_tag();
    return tag && !strcmp(tag, "perSecondVectorComponent");
}
static inline int k_sample_size(void) { return k_vector_clock() ? 12 : 4; }
static inline unsigned k_sample_lane(void)
{
    const char *lane = getenv("NMO_PROBE_LANE");
    if (!k_vector_clock() || !lane) return 0;
    if (lane[0] < '0' || lane[0] > '2' || lane[1]) abort();
    return (unsigned)(lane[0] - '0');
}
/* Give the other components distinct finite rates to expose lane mix-ups. */
static inline void k_write_sample(void *storage, uint32_t word)
{
    uint32_t lanes[3] = {0x40400000u, 0xc1000000u, 0x41a00000u};
    lanes[k_sample_lane()] = word;
    memcpy(storage, lanes, (size_t)k_sample_size());
}
static inline int k_per_second(void)
{
    const char *tag = k_unary_tag();
    return tag && (!strcmp(tag, "perSecondFF") || k_vector_clock());
}
static inline int k_change_clock(int src, int dst) { return src == 4 && dst == 9; }
#define K_INITIAL_DELTA_MS 16.0f
#define K_FEEDBACK_DELTA_MS 250.0f

/* Dense BIR word identities for this fixed graph. Each row ends with a
 * passive snapshot in this order. Never ask an operation output to update. */
enum { K_WORDS = 6, COPY_WORDS = 11 };
enum kernel_fixture { K_DELAY, K_PARAMETERS, K_COPY_FAILURE, K_IDENTITY_DEMAND, K_FALLBACK,
                      K_FALLBACK_MISSING_FIRST, K_FALLBACK_NO_FIRST_SLOT, K_FALLBACK_NO_OUTPUT, K_BOOL_AND, K_BOOL_OR, K_BOOL_XOR,
                      K_BOOL_COMPARE, K_INT_COMPARE, K_INT_ORDER, K_FLOAT_ORDER, K_FLOAT_COMPARE, K_MIXED_COMPARE, K_MIXED_ORDER, K_MIXED_MINMAX,
                      K_INT_MINMAX, K_FLOAT_MINMAX };
static inline int k_same_extrema(enum kernel_fixture fixture)
{
    return fixture == K_INT_MINMAX || fixture == K_FLOAT_MINMAX;
}
static inline int k_mixed_fixture(enum kernel_fixture fixture)
{
    return fixture == K_MIXED_COMPARE || fixture == K_MIXED_ORDER || fixture == K_MIXED_MINMAX;
}

static inline int k_integer_fixture(enum kernel_fixture fixture)
{
    return fixture == K_INT_COMPARE || fixture == K_INT_ORDER || fixture == K_INT_MINMAX;
}
static inline int k_float_fixture(enum kernel_fixture fixture)
{
    return fixture == K_FLOAT_ORDER || fixture == K_FLOAT_COMPARE || fixture == K_FLOAT_MINMAX;
}
static inline int k_numeric_fixture(enum kernel_fixture fixture)
{
    return k_integer_fixture(fixture) || k_float_fixture(fixture) || k_mixed_fixture(fixture);
}
static inline int k_order_fixture(enum kernel_fixture fixture)
{
    return fixture == K_INT_ORDER || fixture == K_FLOAT_ORDER || fixture == K_MIXED_ORDER;
}
/* Action 8 advances the two passive FLOAT relay inputs. The bits are copied
 * directly so signed zeros and NaN payloads survive the test setup. */
static const uint32_t k_float_pairs[][2] = {
    {0x7fc01234u, 0x3f800000u}, {0x3f800000u, 0xffc05678u},
    {0, 0x80000000u}, {0x80000000u, 0},
    {0xbf800001u, 0xbf800000u}, {0x7f800000u, 0xff800000u},
    {0x7f801234u, 0x3f800000u}, {0x3f800000u, 0xff805678u},
    {0x7fc01234u, 0xffc05678u}, {0x80000001u, 0}
};
/* Separate storages even when both encodings are identical. Vary sign,
 * payload and quiet bit independently, without doing floating arithmetic. */
static const uint32_t k_float_equality_pairs[][2] = {
    {0x7fc01234u, 0x7fc01234u}, {0x7fc01234u, 0x7fc01235u},
    {0x7fc01234u, 0xffc01234u}, {0x7f801234u, 0x7f801234u},
    {0x7f801234u, 0x7fc01234u}, {0, 0x80000000u}, {0x80000000u, 0},
    {0x80000000u, 0x80000000u}, {0x3f800000u, 0x3f800000u},
    {0x3f800000u, 0x3f800001u}
};
/* Word 4 is INT and word 5 is binary32 in both declared operand orders. */
static const uint32_t k_mixed_pairs[][2] = {
    {16777217u, 0x4b800000u}, {16777216u, 0x4b800000u},
    {0xfeffffffu, 0xcb800000u}, {0xff000000u, 0xcb800000u},
    {0, 0}, {0, 0x80000000u}, {0, 0x7fc01234u}, {0, 0x7f801234u},
    {0x80000000u, 0xcf000000u}, {0x7fffffffu, 0x4f000000u},
    {1, 0x3fc00000u}, {0, 1}, {0, 0x7f800000u}
};
/* The fallback-copy sources make each demand observable even on ties and NaNs. */
static const uint32_t k_minmax_pairs[][2] = {
    {16777217, 0x4b800000}, {16777216, 0x4b800000}, {0xfeffffff, 0xcb800000},
    {0, 0}, {0, 0x80000000}, {37, 0x7fc01234}, {37, 0xff801234},
    {2, 0x3fe00000}, {0xfffffffe, 0xbfe00000}, {0x7fffffff, 0x4f000000},
    {0, 0x4f800001}, {0, 0xcf800001}, {5, 0x7f800000}, {5, 0xff800000},
    {17, 0x5f000000}, {0, 1}, {0xffffffff, 0}, {0xffffffff, 0x80000000}
};
/* Reuse identical raw words for signed INT and binary32 replay. */
static const uint32_t k_same_extrema_pairs[][2] = {
    {0, 0x80000000}, {0x80000000, 0}, {0x7fc01234, 0xffc05678}, {0xffc05678, 0x7fc01234},
    {0x3f800000, 0xff801234}, {0x7f801234, 0xbf800000}, {0xff805678, 0x7f801234},
    {0x7fc01234, 0x7fc01234}, {0x7fffffff, 0x80000000}, {0x80000000, 0x7fffffff},
    {16777217, 16777216}, {0xff800000, 0x7f800000}, {1, 0x80000001},
    {0xbf800000, 0xbf800001}, {0x3f800000, 0x3f800000}
};
static inline int k_has_pair_stimulus(enum kernel_fixture fixture)
{
    return k_float_fixture(fixture) || k_mixed_fixture(fixture) || fixture == K_INT_MINMAX;
}
static inline const uint32_t *k_float_pair(enum kernel_fixture fixture, unsigned i)
{
    const char *pairs = getenv("NMO_PROBE_PAIRS");
    if (pairs) {
        /* Eight hex digits per word, two words per stimulus. */
        static uint32_t words[2];
        size_t length = strlen(pairs);
        if (length % 16 || i >= length / 16) return NULL;
        for (unsigned side = 0; side < 2; ++side) {
            char hex[9] = {0};
            memcpy(hex, pairs + 16 * i + 8 * side, 8);
            if (strspn(hex, "0123456789abcdefABCDEF") != 8) return NULL;
            words[side] = (uint32_t)strtoul(hex, NULL, 16);
        }
        return words;
    }
    if (k_same_extrema(fixture))
        return i < sizeof(k_same_extrema_pairs) / sizeof(k_same_extrema_pairs[0]) ? k_same_extrema_pairs[i] : NULL;
    if (fixture == K_MIXED_MINMAX)
        return i < sizeof(k_minmax_pairs) / sizeof(k_minmax_pairs[0]) ? k_minmax_pairs[i] : NULL;
    if (k_mixed_fixture(fixture))
        return i < sizeof(k_mixed_pairs) / sizeof(k_mixed_pairs[0]) ? k_mixed_pairs[i] : NULL;
    if (fixture == K_FLOAT_COMPARE)
        return i < sizeof(k_float_equality_pairs) / sizeof(k_float_equality_pairs[0]) ? k_float_equality_pairs[i] : NULL;
    return i < sizeof(k_float_pairs) / sizeof(k_float_pairs[0]) ? k_float_pairs[i] : NULL;
}
static inline int k_pair_action(enum kernel_fixture fixture)
{
    return fixture == K_MIXED_ORDER || fixture == K_MIXED_MINMAX ? 16 : 8;
}

/* Preserve the one-digit command format for older fixture versions. */
static inline int k_parse_action(const char *text, int maximum)
{
    if (text[0] < '0' || text[0] > '9') return -1;
    int action = text[0] - '0';
    if (text[1]) {
        if (!action || text[1] < '0' || text[1] > '9' || text[2]) return -1;
        action = action * 10 + text[1] - '0';
    }
    return action <= maximum ? action : -1;
}
static inline int k_is_comparison(enum kernel_fixture fixture)
{
    return fixture == K_BOOL_COMPARE || k_numeric_fixture(fixture);
}
static inline int k_is_binary_fixture(enum kernel_fixture fixture)
{
    return fixture == K_BOOL_AND || fixture == K_BOOL_OR || fixture == K_BOOL_XOR || k_is_comparison(fixture);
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
    if (!strcmp(arg, "--int-compare")) return K_INT_COMPARE;
    if (!strcmp(arg, "--int-minmax")) return K_INT_MINMAX;
    if (!strcmp(arg, "--float-minmax")) return K_FLOAT_MINMAX;
    if (!strcmp(arg, "--mixed-minmax")) return K_MIXED_MINMAX;
    if (!strcmp(arg, "--mixed-order")) return K_MIXED_ORDER;
    if (!strcmp(arg, "--mixed-compare")) return K_MIXED_COMPARE;
    if (!strcmp(arg, "--float-compare")) return K_FLOAT_COMPARE;
    if (!strcmp(arg, "--float-order")) return K_FLOAT_ORDER;
    if (!strcmp(arg, "--int-order")) return K_INT_ORDER;
    if (!strcmp(arg, "--bool-compare")) return K_BOOL_COMPARE;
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
    case K_INT_COMPARE: return "KernelIntCompare";
    case K_INT_ORDER: return "KernelIntOrder";
    case K_INT_MINMAX: return "KernelIntMinMax";
    case K_FLOAT_MINMAX: return "KernelFloatMinMax";
    case K_MIXED_MINMAX: return "KernelMixedMinMax";
    case K_MIXED_ORDER: return "KernelMixedOrder";
    case K_MIXED_COMPARE: return "KernelMixedCompare";
    case K_FLOAT_COMPARE: return "KernelFloatCompare";
    case K_FLOAT_ORDER: return "KernelFloatOrder";
    case K_BOOL_COMPARE: return "KernelBoolCompare";
    case K_BOOL_XOR: return "KernelBoolXor";
    case K_BOOL_OR: return "KernelBoolOr";
    case K_BOOL_AND: return "KernelBoolAnd";
    default: return "KernelDelay";
    }
}
/* Four locals, three graph outputs, then the outputs of the five operations. */
enum { BINARY_LEFT_OPERAND = 7, BINARY_BOTH = 9, BINARY_WORDS = 12, COMPARE_WORDS = 19, MIXED_ORDER_WORDS = 28, MIXED_MINMAX_WORDS = 30 };
static inline int k_first_result(enum kernel_fixture fixture)
{
    if (k_same_extrema(fixture)) return 11;
    if (fixture == K_MIXED_MINMAX) return 14;
    if (fixture == K_MIXED_ORDER) return 12;
    return fixture == K_MIXED_COMPARE ? 10 : BINARY_BOTH;
}
static const char *const binary_names[COMPARE_WORDS] = {
    "ALeftSeed", "ARightSeed", "ASibling", "AOutLeaf", "ALeftRelay", "ARightRelay",
    "AOutRelay", "ALeftNot", "ARightNot", "ABoth", "ANoLeft", "ANoRight",
    "NeBoth", "NeNoLeft", "NeNoRight", "EqHigh", "NeHigh", "EqByte", "NeByte"
};
static inline const char *k_binary_name(enum kernel_fixture fixture, int i)
{
    if (k_same_extrema(fixture) && i >= 9) {
        static const char *const names[] = {"CopyLeft", "CopyRight", "Min", "Max", "MirrorMin", "MirrorMax", "RawMin", "RawMax"};
        return names[i - 9];
    }
    if (fixture == K_MIXED_MINMAX && i >= 9) {
        static const char *const names[] = {"FloatFromRight", "FloatFeedback", "IntFromFloat", "CopyInt", "CopyFloat",
            "MinI_IF","MaxI_IF","MinI_FI","MaxI_FI","MinF_IF","MaxF_IF","MinF_FI","MaxF_FI",
            "RawMinI_IF","RawMaxI_IF","RawMinI_FI","RawMaxI_FI","RawMinF_IF","RawMaxF_IF","RawMinF_FI","RawMaxF_FI"};
        return names[i - 9];
    }
    if (fixture == K_MIXED_ORDER && i >= 9) {
        static const char *const names[] = {"FloatFromRight", "FloatFeedback", "IntFromFloat",
            "LtIF", "LeIF", "GtIF", "GeIF", "LtFI", "LeFI", "GtFI", "GeFI",
            "RawLtIF", "RawLeIF", "RawGtIF", "RawGeIF", "RawLtFI", "RawLeFI", "RawGtFI", "RawGeFI"};
        return names[i - 9];
    }
    if (fixture == K_MIXED_COMPARE && i >= 9) {
        static const char *const names[] = {"FloatFromRight", "EqIF", "NeIF", "EqFI", "NeFI",
                                            "RawEqIF", "RawNeIF", "RawEqFI", "RawNeFI"};
        return names[i - 9];
    }
    if (k_numeric_fixture(fixture) && i == 7) return "LeftOpposite";
    if (k_numeric_fixture(fixture) && i == 8) return "RightOpposite";
    if (fixture == K_FLOAT_COMPARE && i >= BINARY_BOTH) {
        static const char *const names[] = {"Eq", "Ne", "RawEq", "RawNe"};
        return names[i - BINARY_BOTH];
    }
    if (k_order_fixture(fixture) && i >= BINARY_BOTH) {
        static const char *const names[] = {"Lt", "Le", "Gt", "Ge", "RawLt", "RawLe", "RawGt", "RawGe"};
        return names[i - BINARY_BOTH];
    }
    return binary_names[i];
}
static inline int k_has_named_missing_pins(enum kernel_fixture fixture)
{
    return fixture == K_BOOL_OR || fixture == K_BOOL_XOR || fixture == K_BOOL_COMPARE || fixture == K_INT_COMPARE;
}
static inline const char *k_missing_pin(enum kernel_fixture fixture, int side)
{
    if (k_is_comparison(fixture)) {
        static const char *const names[] = {"EqMissingLeft", "EqMissingRight", "NeMissingLeft", "NeMissingRight"};
        return names[side];
    }
    if (fixture == K_BOOL_XOR) return side == 0 ? "XorMissingLeft" : "XorMissingRight";
    return side == 0 ? "OrMissingLeft" : "OrMissingRight";
}
static const uint32_t binary_initial[COMPARE_WORDS] = {0, 0, 32, 33, 41, 42, 43, 0, 0, 71, 81, 91,
                                                       72, 82, 92, 61, 62, 63, 64};
static inline uint32_t k_result_seed(enum kernel_fixture fixture, int i)
{
    if (fixture == K_MIXED_ORDER || fixture == K_MIXED_MINMAX || k_same_extrema(fixture)) return 0xa55ac340u + (unsigned)i;
    if (k_has_pair_stimulus(fixture)) return binary_initial[i] | 0xa55ac300u;
    return binary_initial[i] | (k_integer_fixture(fixture) ? 0xa5000000u : 0);
}
static inline int k_binary_words(enum kernel_fixture fixture)
{
    if (k_same_extrema(fixture)) return k_first_result(fixture) + 6;
    if (fixture == K_MIXED_MINMAX) return MIXED_MINMAX_WORDS;
    if (fixture == K_MIXED_ORDER) return MIXED_ORDER_WORDS;
    if (fixture == K_MIXED_COMPARE) return k_first_result(fixture) + 8;
    if (fixture == K_FLOAT_COMPARE) return BINARY_BOTH + 4;
    if (k_order_fixture(fixture)) return BINARY_BOTH + 8;
    return k_is_comparison(fixture) ? COMPARE_WORDS : BINARY_WORDS;
}
static inline int k_binary_source(enum kernel_fixture fixture, int variant, int side)
{
    if (k_same_extrema(fixture)) {
        if (variant >= 4) return 9 + side;
        return variant >= 2 ? 8 - side : 7 + side;
    }
    if (fixture == K_MIXED_MINMAX) {
        const int is_float = (variant % 4 >= 2) == (side == 0);
        if (variant >= 8) return is_float ? 13 : 12;
        return is_float ? 9 : variant % 8 >= 4 ? 11 : 7;
    }
    if (fixture == K_MIXED_ORDER) {
        const int float_first = (variant % 8 >= 4);
        const int is_float = float_first == (side == 0);
        if (variant >= 8) return is_float ? 5 : 4;
        return is_float ? 9 : float_first ? 11 : 7;
    }
    if (fixture == K_MIXED_COMPARE) {
        const int float_side = (variant % 4 < 2) ? 1 : 0;
        return variant < 4 ? (side == float_side ? 9 : 7) : (side == float_side ? 5 : 4);
    }
    if (fixture == K_FLOAT_COMPARE) return (variant < 2 ? BINARY_LEFT_OPERAND : 4) + side;
    if (k_order_fixture(fixture)) return (variant < 4 ? BINARY_LEFT_OPERAND : 4) + side;
    if (fixture == K_INT_COMPARE && variant >= 6)
        return variant < 8 ? 4 + side : (side == 0 ? 0 : 4);
    /* The four raw-word controls are (high, zero) and (one, two). */
    if (variant >= 6) return (variant < 8 ? 2 : 4) + side;
    return variant % 3 == side + 1 ? -1 : BINARY_LEFT_OPERAND + side;
}
static inline int k_not_equal(enum kernel_fixture fixture, int variant)
{
    if (fixture == K_FLOAT_COMPARE || fixture == K_MIXED_COMPARE) return variant % 2;
    return (variant >= 3 && variant < 6) || variant == 7 || variant == 9;
}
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
