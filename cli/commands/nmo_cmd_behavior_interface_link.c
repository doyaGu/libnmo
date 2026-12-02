/**
 * @file nmo_cmd_behavior_interface_link.c
 * @brief nmo behavior interface link edits: routing points and highlight of links.
 */

#include "nmo_cmd_behavior_interface_internal.h"

typedef enum iface_link_op {
    IFACE_LINK_ADD_POINT,
    IFACE_LINK_CLEAR_POINTS,
    IFACE_LINK_REMOVE_POINT,
    IFACE_LINK_MOVE_POINT,
    IFACE_LINK_SET_HIGHLIGHT
} iface_link_op_t;

typedef struct iface_link_args {
    iface_link_op_t op;
    uint32_t target_id;
    uint32_t link_id;
    uint32_t point_index;
    float h;
    float v;
    bool highlight;
} iface_link_args_t;

static const char *iface_link_command_name(iface_link_op_t op)
{
    switch (op) {
    case IFACE_LINK_ADD_POINT:     return "behavior.interface.add-point";
    case IFACE_LINK_CLEAR_POINTS:  return "behavior.interface.clear-points";
    case IFACE_LINK_REMOVE_POINT:  return "behavior.interface.remove-point";
    case IFACE_LINK_MOVE_POINT:    return "behavior.interface.move-point";
    case IFACE_LINK_SET_HIGHLIGHT: return "behavior.interface.set-link-highlight";
    default:                       return "behavior.interface.link";
    }
}

static int iface_link_mutate(
    nmo_cmd_ctx_t *c,
    nmo_object_t *beh_obj,
    nmo_interface_data_t *idata,
    bool dry_run,
    void *user_data)
{
    (void)c;
    (void)dry_run;
    iface_link_args_t *args = (iface_link_args_t *)user_data;
    if (args == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_interface_link_t *link = nmo_interface_find_link(idata, args->link_id);
    if (link == NULL) {
        fprintf(stderr, "Error: Link %u not found in interface data\n", args->link_id);
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    nmo_status_t st = NMO_OK;
    switch (args->op) {
    case IFACE_LINK_ADD_POINT: {
        nmo_arena_t *arena = nmo_object_get_storage_arena(beh_obj);
        st = nmo_interface_link_add_point(link, arena, args->h, args->v);
        break;
    }
    case IFACE_LINK_CLEAR_POINTS:
        nmo_interface_link_clear_points(link);
        break;
    case IFACE_LINK_REMOVE_POINT:
        st = nmo_interface_link_remove_point(link, (size_t)args->point_index);
        break;
    case IFACE_LINK_MOVE_POINT:
        if ((size_t)args->point_index >= link->point_count) {
            fprintf(stderr, "Error: Point index %u out of range (count=%zu)\n",
                    args->point_index, link->point_count);
            return NMO_CLI_EXIT_ARG_ERROR;
        }
        link->points[args->point_index * 2] = args->h;
        link->points[args->point_index * 2 + 1] = args->v;
        break;
    case IFACE_LINK_SET_HIGHLIGHT:
        link->highlight = args->highlight;
        break;
    default:
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    if (st != NMO_OK) {
        fprintf(stderr, "Error: %s\n", nmo_error_string(st));
        return args->op == IFACE_LINK_ADD_POINT
            ? NMO_CLI_EXIT_IO_ERROR
            : NMO_CLI_EXIT_ARG_ERROR;
    }

    return NMO_CLI_EXIT_SUCCESS;
}

static int iface_link_report(
    nmo_cmd_ctx_t *c,
    bool dry_run,
    const char *output_path,
    void *user_data)
{
    iface_link_args_t *args = (iface_link_args_t *)user_data;
    if (args == NULL) {
        return NMO_CLI_EXIT_INTERNAL_ERROR;
    }

    nmo_cli_record_t *rec = iface_report_new(dry_run);
    bool ok = rec != NULL;
    ok = ok && nmo_cli_record_uint(rec, "target_id", NULL, args->target_id);
    ok = ok && nmo_cli_record_uint(rec, "link_id", NULL, args->link_id);
    if (args->op == IFACE_LINK_REMOVE_POINT || args->op == IFACE_LINK_MOVE_POINT) {
        ok = ok && nmo_cli_record_uint(rec, "point_index", NULL, args->point_index);
    }
    switch (args->op) {
    case IFACE_LINK_ADD_POINT:
        ok = ok && nmo_cli_record_raw_fmt(rec, "Added point (%.1f, %.1f) to link %u\n",
                                          (double)args->h, (double)args->v, args->link_id);
        break;
    case IFACE_LINK_CLEAR_POINTS:
        ok = ok && nmo_cli_record_raw_fmt(rec, "Cleared all routing points from link %u\n",
                                          args->link_id);
        break;
    case IFACE_LINK_REMOVE_POINT:
        ok = ok && nmo_cli_record_raw_fmt(rec, "Removed point %u from link %u\n",
                                          args->point_index, args->link_id);
        break;
    case IFACE_LINK_MOVE_POINT:
        ok = ok && nmo_cli_record_raw_fmt(rec, "Moved point %u of link %u to (%.1f, %.1f)\n",
                                          args->point_index, args->link_id,
                                          (double)args->h, (double)args->v);
        break;
    case IFACE_LINK_SET_HIGHLIGHT:
        ok = ok && nmo_cli_record_raw_fmt(rec, "Set link %u highlight %s\n",
                                          args->link_id, args->highlight ? "on" : "off");
        break;
    default:
        ok = false;
        break;
    }
    return iface_report_emit(c, rec, ok, dry_run, output_path,
                             iface_link_command_name(args->op));
}

/* ================================================================
 * Interface edit: link operations
 * ================================================================ */

static int iface_link_parse_u32_id(const char *text, const char *what, uint32_t *out) {
    if (!nmo_tool_parse_u32(text, out)) {
        fprintf(stderr, "Error: Invalid %s '%s'\n", what, text);
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    return NMO_CLI_EXIT_SUCCESS;
}

int nmo_cmd_behavior_iface_add_point(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    const char *usage =
        "Usage: nmo behavior interface add-point [--id <id> | --name <name> | <id>] <link_id> <h> <v> <file> -o <out>";
    iface_write_parsed_t p;
    if (iface_parse_write_args(argc, argv, global, NULL, 0, NULL, 3, usage, &p) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    uint32_t link_id = 0;
    float h = 0.0f, v = 0.0f;
    if (iface_link_parse_u32_id(p.pos_args[p.value_offset], "link ID", &link_id) != NMO_CLI_EXIT_SUCCESS ||
        !iface_parse_f32_arg(p.pos_args[p.value_offset + 1], &h) ||
        !iface_parse_f32_arg(p.pos_args[p.value_offset + 2], &v)) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    iface_link_args_t args = {.op = IFACE_LINK_ADD_POINT, .link_id = link_id, .h = h, .v = v};
    return iface_run_write(&p, "behavior.interface.add-point", usage,
                           &args.target_id, &args, iface_link_mutate, iface_link_report);
}

int nmo_cmd_behavior_iface_clear_points(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    const char *usage =
        "Usage: nmo behavior interface clear-points [--id <id> | --name <name> | <id>] <link_id> <file> -o <out>";
    iface_write_parsed_t p;
    if (iface_parse_write_args(argc, argv, global, NULL, 0, NULL, 1, usage, &p) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    uint32_t link_id = 0;
    if (iface_link_parse_u32_id(p.pos_args[p.value_offset], "link ID", &link_id) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    iface_link_args_t args = {.op = IFACE_LINK_CLEAR_POINTS, .link_id = link_id};
    return iface_run_write(&p, "behavior.interface.clear-points", usage,
                           &args.target_id, &args, iface_link_mutate, iface_link_report);
}

int nmo_cmd_behavior_iface_remove_point(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    const char *usage =
        "Usage: nmo behavior interface remove-point [--id <id> | --name <name> | <id>] <link_id> <point_index> <file> -o <out>";
    iface_write_parsed_t p;
    if (iface_parse_write_args(argc, argv, global, NULL, 0, NULL, 2, usage, &p) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    uint32_t link_id = 0, point_index = 0;
    if (iface_link_parse_u32_id(p.pos_args[p.value_offset], "link ID", &link_id) != NMO_CLI_EXIT_SUCCESS ||
        iface_link_parse_u32_id(p.pos_args[p.value_offset + 1], "point index", &point_index) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    iface_link_args_t args = {.op = IFACE_LINK_REMOVE_POINT, .link_id = link_id, .point_index = point_index};
    return iface_run_write(&p, "behavior.interface.remove-point", usage,
                           &args.target_id, &args, iface_link_mutate, iface_link_report);
}

int nmo_cmd_behavior_iface_move_point(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    const char *usage =
        "Usage: nmo behavior interface move-point [--id <id> | --name <name> | <id>] <link_id> <point_index> <h> <v> <file> -o <out>";
    iface_write_parsed_t p;
    if (iface_parse_write_args(argc, argv, global, NULL, 0, NULL, 4, usage, &p) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    uint32_t link_id = 0, point_index = 0;
    float h = 0.0f, v = 0.0f;
    if (iface_link_parse_u32_id(p.pos_args[p.value_offset], "link ID", &link_id) != NMO_CLI_EXIT_SUCCESS ||
        iface_link_parse_u32_id(p.pos_args[p.value_offset + 1], "point index", &point_index) != NMO_CLI_EXIT_SUCCESS ||
        !iface_parse_f32_arg(p.pos_args[p.value_offset + 2], &h) ||
        !iface_parse_f32_arg(p.pos_args[p.value_offset + 3], &v)) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    iface_link_args_t args = {.op = IFACE_LINK_MOVE_POINT, .link_id = link_id, .point_index = point_index, .h = h, .v = v};
    return iface_run_write(&p, "behavior.interface.move-point", usage,
                           &args.target_id, &args, iface_link_mutate, iface_link_report);
}

int nmo_cmd_behavior_iface_set_link_highlight(int argc, char **argv, const nmo_cli_global_opts_t *global) {
    const char *usage =
        "Usage: nmo behavior interface set-link-highlight [--id <id> | --name <name> | <id>] <link_id> on|off <file> -o <out>";
    iface_write_parsed_t p;
    if (iface_parse_write_args(argc, argv, global, NULL, 0, NULL, 2, usage, &p) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }
    uint32_t link_id = 0;
    if (iface_link_parse_u32_id(p.pos_args[p.value_offset], "link ID", &link_id) != NMO_CLI_EXIT_SUCCESS) {
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    bool highlight;
    if (strcmp(p.pos_args[p.value_offset + 1], "on") == 0) {
        highlight = true;
    } else if (strcmp(p.pos_args[p.value_offset + 1], "off") == 0) {
        highlight = false;
    } else {
        fprintf(stderr, "Error: Expected 'on' or 'off', got '%s'\n",
                p.pos_args[p.value_offset + 1]);
        return NMO_CLI_EXIT_ARG_ERROR;
    }

    iface_link_args_t args = {.op = IFACE_LINK_SET_HIGHLIGHT, .link_id = link_id, .highlight = highlight};
    return iface_run_write(&p, "behavior.interface.set-link-highlight", usage,
                           &args.target_id, &args, iface_link_mutate, iface_link_report);
}
