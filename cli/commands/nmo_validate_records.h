/* Shared presentation helpers for the validation subcommands. */
#ifndef NMO_VALIDATE_RECORDS_H
#define NMO_VALIDATE_RECORDS_H

/* One load diagnostic: a structure issue in JSON, a "Parse error" line in text. */
static nmo_cli_record_t *validate_load_issue_record(const nmo_load_issue_t *issue)
{
    nmo_cli_record_t *item = nmo_cli_record_new();
    if (!item) {
        return NULL;
    }
    nmo_cli_record_str(item, "severity", NULL, "error");
    nmo_cli_record_uint(item, "id", NULL, issue->object_id);
    nmo_cli_record_uint(item, "file_id", NULL, issue->file_id);
    nmo_cli_record_int(item, "class_id", NULL, (int64_t)issue->class_id);
    nmo_cli_record_str(item, "schema", NULL, issue->schema_name);
    nmo_cli_record_uint(item, "section", NULL, issue->section_id);
    nmo_cli_record_uint(item, "dword_offset", NULL, issue->dword_offset);
    nmo_cli_record_int(item, "status", NULL, issue->status);
    nmo_cli_record_str(item, "message", NULL, issue->message);
    nmo_cli_record_set_summary_fmt(
        item,
        "Parse error: object=%u file=%u class=%" PRIu32 " schema=%s section=0x%08X "
        "dword=%zu status=%d: %s",
        issue->object_id, issue->file_id, (uint32_t)issue->class_id,
        issue->schema_name[0] ? issue->schema_name : "unknown",
        issue->section_id, issue->dword_offset, issue->status,
        issue->message[0] ? issue->message : nmo_error_string(issue->status));
    return item;
}

/* A text-only line among the items of an array. */
static bool validate_add_line(nmo_cli_record_array_t *array, const char *format, ...)
{
    nmo_cli_record_t *item = nmo_cli_record_new();
    if (!item) {
        return false;
    }
    nmo_cli_record_omit_json(item);
    va_list args;
    va_start(args, format);
    char *text = nmo_tool_vstrdup_fmt(format, args);
    va_end(args);
    bool ok = text != NULL && nmo_cli_record_set_summary(item, text);
    free(text);
    if (!ok) {
        nmo_cli_record_free(item);
        return false;
    }
    return nmo_cli_record_array_add(array, item);
}

/* Write `rec` for `c` as the report of `input_file`; keeps `rc` unless the
 * report itself cannot be written. */
static int validate_emit(const nmo_cmd_ctx_t *c, nmo_cli_record_t *rec,
                         const char *command, const char *input_file,
                         int key_width, int rc)
{
    nmo_cmd_ctx_t out = *c;
    out.file_path = input_file;
    int emit_rc = nmo_cmd_ctx_emit_record(&out, rec, command, key_width,
                                          c->colorize);
    return emit_rc != NMO_CLI_EXIT_SUCCESS ? emit_rc : rc;
}

static nmo_cli_record_t *validate_checksum_issue_record(const nmo_file_info_t *info)
{
    nmo_cli_record_t *item = nmo_cli_record_new();
    if (!item) {
        return NULL;
    }
    nmo_cli_record_str(item, "severity", NULL, "error");
    nmo_cli_record_str(item, "message", NULL, "file checksum mismatch");
    nmo_cli_record_uint(item, "crc_stored", NULL, info->crc_stored);
    nmo_cli_record_uint(item, "crc_computed", NULL, info->crc_computed);
    nmo_cli_record_set_summary_fmt(
        item, "File checksum mismatch: stored 0x%08" PRIX32 ", computed 0x%08" PRIX32,
        info->crc_stored, info->crc_computed);
    return item;
}

#endif
