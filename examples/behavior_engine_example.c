/**
 * @file behavior_engine_example.c
 * @brief Demonstrates Behavior graph runtime stepping via nmo::engine.
 *
 * This example loads a Virtools document, initializes the Behavior engine,
 * registers the stock Virtools building block pack (nmo::bb_virtools), starts
 * scripts, and steps three frames at 60 Hz.
 *
 * Runtime graph stepping advances frame state in an isolated engine world;
 * for authoring or modifying static edit plans, see edit_plan_example.c.
 */

#include "nmo_engine.h"
#include "bb/nmo_bb_virtools.h"
#include "document/nmo_document_load.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char *argv[]) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <input.cmo>\n", argv[0]);
        return 1;
    }

    const char *input_path = argv[1];
    nmo_context_desc_t ctx_desc = {
        .allocator = NULL,
        .logger = NULL,
        .thread_pool_size = 1,
    };
    nmo_context_t *ctx = nmo_context_create(&ctx_desc);
    if (ctx == NULL) {
        fprintf(stderr, "Error: Failed to create context\n");
        return 1;
    }

    nmo_document_t *doc = NULL;
    nmo_status_t status = nmo_document_load_file(ctx, input_path, NULL, &doc);
    if (status != NMO_OK) {
        fprintf(stderr, "Error: Failed to load %s (%s)\n",
                input_path, nmo_error_string(status));
        nmo_context_release(ctx);
        return 1;
    }

    nmo_engine_options_t engine_opts = nmo_engine_options_default();
    nmo_engine_t *engine = NULL;
    status = nmo_engine_create(doc, &engine_opts, &engine);
    if (status != NMO_OK) {
        fprintf(stderr, "Error: Failed to create engine (%s)\n", nmo_error_string(status));
        nmo_document_release(doc);
        nmo_context_release(ctx);
        return 1;
    }

    status = nmo_bb_virtools_register(engine);
    if (status == NMO_OK) {
        status = nmo_engine_start(engine, NMO_ENGINE_START_ALL);
    }
    for (int frame = 0; status == NMO_OK && frame < 3; frame++) {
        status = nmo_engine_step(engine, 1000.0f / 60.0f);
    }

    if (status != NMO_OK) {
        fprintf(stderr, "Error: Behavior engine run failed (%s)\n", nmo_error_string(status));
        nmo_engine_destroy(engine);
        nmo_document_release(doc);
        nmo_context_release(ctx);
        return 1;
    }

    printf("Behavior engine stepped %llu frames\n",
           (unsigned long long)nmo_engine_frame(engine));

    nmo_engine_destroy(engine);
    nmo_document_release(doc);
    nmo_context_release(ctx);
    return 0;
}
