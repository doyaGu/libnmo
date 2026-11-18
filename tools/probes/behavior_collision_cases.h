#ifndef BEHAVIOR_COLLISION_CASES_H
#define BEHAVIOR_COLLISION_CASES_H
/* Actual helper samples; all matrices have finite nonzero orthogonal axes. */
typedef struct behavior_collision_case {
    const char *name;
    float amin[3], amax[3], bmin[3], bmax[3];
} behavior_collision_case_t;
static const behavior_collision_case_t behavior_collision_cases[] = {
    {"obb_standard_overlap", {-1, -1, -1}, {1, 1, 1}, {0, -1, -1}, {2, 1, 1}},
    {"obb_standard_separate", {-1, -1, -1}, {1, 1, 1}, {3, -1, -1}, {4, 1, 1}},
    {"obb_large_center_overflow",
     {1.0e38f, -1, -1},
     {3.0e38f, 1, 1},
     {-1.5e38f, -1, -1},
     {1.5e38f, 1, 1}},
    {"obb_large_false_positive",
     {1.0e38f, -1, -1},
     {3.0e38f, 1, 1},
     {-3.0e38f, -1, -1},
     {-1.0e38f, 1, 1}},
};
typedef struct behavior_segment_case {
    const char *name;
    float o0[3], d0[3], o1[3], d1[3];
} behavior_segment_case_t;
static const behavior_segment_case_t behavior_segment_cases[] = {
    {"segment_cross", {0, 0, 0}, {1, 0, 0}, {.5f, -1, 0}, {0, 2, 0}},
    {"segment_parallel", {0, 0, 0}, {1, 0, 0}, {2, 1, 0}, {1, 0, 0}},
    {"segment_zero_first", {0, 0, 0}, {0, 0, 0}, {0, -1, 0}, {0, 2, 0}},
    {"segment_skew", {.2f, .3f, .4f}, {1.1f, .7f, -.8f}, {.8f, -.5f, .4f}, {-.2f, 1.7f, .3f}},
};
typedef struct behavior_face_case {
    const char *name;
    float a[3][3], na[3], b[3][3], nb[3];
} behavior_face_case_t;
static const behavior_face_case_t behavior_face_cases[] = {
    {"face_coplanar_overlap",
     {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}},
     {0, 0, 1},
     {{.2f, .2f, 0}, {1, .2f, 0}, {.2f, 1, 0}},
     {0, 0, 1}},
    {"face_coplanar_separate",
     {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}},
     {0, 0, 1},
     {{2, 0, 0}, {3, 0, 0}, {2, 1, 0}},
     {0, 0, 1}},
    {"face_edge_contact",
     {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}},
     {0, 0, 1},
     {{1, 0, 0}, {0, 1, 0}, {1, 1, 0}},
     {0, 0, -1}},
    {"face_noncoplanar",
     {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}},
     {0, 0, 1},
     {{.25f, -1, -1}, {.25f, 1, 0}, {.25f, -1, 1}},
     {1, 0, 0}},
};
typedef struct behavior_ball_case {
    const char *name;
    float vertices[3][3], ball[3], radius;
} behavior_ball_case_t;
static const behavior_ball_case_t behavior_ball_cases[] = {
    {"ball_face_interior", {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}, {.2f, .2f, .1f}, .2f},
    {"ball_face_nonaxis_contact", {{0, 0, 0}, {.7f, .2f, 0}, {-.2f, .8f, 0}}, {.2f, .3f, .1f}, .2f},
    {"ball_face_obtuse_third_corner",
     {{0, 0, 0}, {1, 0, 0}, {-100, .001f, 0}},
     {-100, -.001f, .1f},
     .2f},
};
#endif
