/** @file nmo_engine_mesh_edit.h Runtime mesh topology, deformation and lighting. */

#ifndef NMO_ENGINE_MESH_EDIT_H
#define NMO_ENGINE_MESH_EDIT_H

#include "engine/sdk/nmo_engine_mesh.h"

#define NMO_ENGINE_MESH_EDIT_PUBLIC_HEADER_KIND NMO_PUBLIC_HEADER_KIND_EXCLUDED
#define NMO_ENGINE_MESH_EDIT_API_TIER NMO_API_TIER_ADVANCED_C

#ifdef __cplusplus
extern "C" {
#endif

/** Set the current mesh, optionally adding it to the entity's mesh collection. */
NMO_API void nmo_engine_entity_select_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh,
                                           bool add);
NMO_API bool nmo_engine_entity_add_mesh(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh);
NMO_API bool nmo_engine_entity_remove_mesh(nmo_engine_t *engine, nmo_object_id_t entity,
                                           nmo_object_id_t mesh);
/** Change an entity's coordinate system and keep its mesh vertices at their world positions. */
NMO_API bool nmo_engine_entity_change_referential(nmo_engine_t *engine, nmo_object_id_t entity,
                                                  nmo_object_id_t referential);
NMO_API void nmo_engine_entity_hide(nmo_engine_t *engine, nmo_object_id_t entity);

typedef struct nmo_engine_mesh_vertex_init {
    nmo_vector_t position;
    nmo_vector_t normal;
    nmo_vector2_t uv;
    uint32_t color;
    uint32_t specular;
} nmo_engine_mesh_vertex_init_t;

typedef struct nmo_engine_mesh_face_init {
    uint16_t vertices[3];
    nmo_vector_t normal;
} nmo_engine_mesh_face_init_t;

/** Create a mesh populated with initial vertices, indices, normals, colors and bounding volumes. */
NMO_API nmo_object_id_t nmo_engine_mesh_create(nmo_engine_t *engine, const char *name,
                                               const nmo_engine_mesh_vertex_init_t *vertices,
                                               int32_t vertex_count,
                                               const nmo_engine_mesh_face_init_t *faces,
                                               int32_t face_count, bool has_colors,
                                               bool has_specular, bool prelit);

NMO_API bool nmo_engine_mesh_set_vertex_count(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t count);
NMO_API bool nmo_engine_mesh_set_face_count(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t count);
NMO_API void nmo_engine_mesh_invert_winding(nmo_engine_t *engine, nmo_object_id_t mesh);
NMO_API bool nmo_engine_mesh_has_positions(const nmo_engine_t *engine, nmo_object_id_t mesh);
NMO_API bool nmo_engine_mesh_is_prelit(const nmo_engine_t *engine, nmo_object_id_t mesh);
NMO_API void nmo_engine_mesh_set_face_material(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t face,
                                               nmo_object_id_t material);
NMO_API void nmo_engine_mesh_set_face_vertices(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t face,
                                               const nmo_vector_t *vertices);
NMO_API void nmo_engine_mesh_set_vertex_position(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t vertex,
                                                 const nmo_vector_t *position);
NMO_API void nmo_engine_mesh_set_vertex_normal(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t vertex,
                                               const nmo_vector_t *normal);
NMO_API void nmo_engine_mesh_set_vertex_color(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t vertex,
                                              uint32_t argb, bool specular);
NMO_API void nmo_engine_mesh_set_vertex_uv(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t vertex,
                                           int32_t channel, const nmo_vector2_t *uv);
/** Publish a group of vertex attribute edits to render consumers. */
NMO_API void nmo_engine_mesh_vertex_attributes_changed(nmo_engine_t *engine, nmo_object_id_t mesh);
/** Rebuild derived mesh data after changing vertex positions. */
NMO_API void nmo_engine_mesh_positions_changed(nmo_engine_t *engine, nmo_object_id_t mesh, bool normals);
/** Restore the mesh's authored vertices when it belongs to the current scene. */
NMO_API void nmo_engine_mesh_reset_positions(nmo_engine_t *engine, nmo_object_id_t mesh);
/** Restore one packed vector per vertex from a saved byte buffer. */
NMO_API void nmo_engine_mesh_restore_positions(nmo_engine_t *engine, nmo_object_id_t mesh, const void *data,
                                               size_t size);
NMO_API bool nmo_engine_mesh_position_box(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_box_t *box);

/** Apply deformation to live vertices. Publish with nmo_engine_mesh_positions_changed. */
NMO_API void nmo_engine_mesh_sine(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_vector_t *axis,
                                  float magnitude, float wavelength, float time);
NMO_API void nmo_engine_mesh_noise(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_vector_t *axis,
                                   float scale, float seed);
NMO_API bool nmo_engine_mesh_taper(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *box,
                                   const nmo_vector_t *axis, float amount, float curve, bool symmetry,
                                   bool first, bool second);
NMO_API void nmo_engine_mesh_twist(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *box,
                                   const nmo_vector_t *axis, float angle, float bias);
NMO_API void nmo_engine_mesh_bend(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *box,
                                  const nmo_vector_t *axis, float angle, float direction, bool normals);
NMO_API void nmo_engine_mesh_stretch(nmo_engine_t *engine, nmo_object_id_t mesh, const nmo_box_t *box,
                                     const nmo_vector_t *axis, float stretch, float amplify);
NMO_API bool nmo_engine_mesh_translate_vertices(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t start,
                                                int32_t count, const nmo_vector_t *translation,
                                                nmo_object_id_t entity, nmo_object_id_t referential);
typedef struct nmo_engine_displacement_image {
    int32_t width, height, slot;
} nmo_engine_displacement_image_t;
/** Resolve the image slot and bitmap dimensions before evaluating displacement settings. */
NMO_API bool nmo_engine_mesh_displacement_image(nmo_engine_t *engine, nmo_object_id_t texture,
                                                nmo_engine_displacement_image_t *image);
NMO_API bool nmo_engine_mesh_displace(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_object_id_t texture,
                                      const nmo_engine_displacement_image_t *image, const nmo_color_t *scale,
                                      const nmo_vector2_t *min, const nmo_vector2_t *max, bool reset,
                                      bool normals, bool along_normal);

/** Duplicate the mesh into an object related to the owner. */
NMO_API nmo_object_id_t nmo_engine_mesh_duplicate(nmo_engine_t *engine, nmo_object_id_t owner,
                                                  nmo_object_id_t mesh, const char *name);
NMO_API bool nmo_engine_mesh_interpolate(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_object_id_t from,
                                         nmo_object_id_t to, float factor, bool normals);
/** Copy the current positions to a caller-owned array of the exact vertex count. */
NMO_API bool nmo_engine_mesh_read_positions(const nmo_engine_t *engine, nmo_object_id_t mesh,
                                            nmo_vector_t *positions, size_t count);
NMO_API void nmo_engine_mesh_scale_positions(nmo_engine_t *engine, nmo_object_id_t mesh,
                                             const nmo_vector_t *base, size_t count, float weight);
/** Accumulate a mesh with the same vertex count, optionally relative to a neutral pose. */
NMO_API void nmo_engine_mesh_accumulate_positions(nmo_engine_t *engine, nmo_object_id_t mesh,
                                                  nmo_object_id_t source, const nmo_vector_t *neutral,
                                                  size_t count, float weight);
NMO_API bool nmo_engine_mesh_dissociate_faces(nmo_engine_t *engine, nmo_object_id_t mesh);
NMO_API bool nmo_engine_mesh_sphere(nmo_engine_t *engine, nmo_object_id_t mesh, nmo_vector_t *center,
                                    float *radius);
NMO_API void nmo_engine_mesh_spread_faces(nmo_engine_t *engine, nmo_object_id_t mesh,
                                          const nmo_vector_t *center, const nmo_vector_t *direction,
                                          float distance, float delta, bool rotate, bool separate_corners);
NMO_API bool nmo_engine_mesh_bake_lighting(nmo_engine_t *engine, nmo_object_id_t entity, nmo_object_id_t mesh,
                                           bool specular);

NMO_API bool nmo_engine_patch_mesh_has_steps(const nmo_engine_t *engine, nmo_object_id_t mesh);
NMO_API void nmo_engine_patch_mesh_set_steps(nmo_engine_t *engine, nmo_object_id_t mesh, int32_t steps);
typedef enum nmo_engine_progressive_mesh_option {
    NMO_ENGINE_PROGRESSIVE_MESH_ENABLED,
    NMO_ENGINE_PROGRESSIVE_MESH_MORPH,
    NMO_ENGINE_PROGRESSIVE_MESH_STEP,
} nmo_engine_progressive_mesh_option_t;
NMO_API void nmo_engine_mesh_set_progressive_option(nmo_engine_t *engine, nmo_object_id_t mesh,
                                                    nmo_engine_progressive_mesh_option_t option,
                                                    int32_t value);

typedef float (*nmo_engine_vertex_match_threshold_fn)(void *user);
/** Sample at most `source_capacity` source vertices, then read the threshold and match owner vertices.
 * The returned byte buffer can be saved for nmo_engine_mesh_follow_vertices().
 * Free with nmo_free(nmo_engine_host_allocator(engine), ...). */
NMO_API void *nmo_engine_mesh_match_vertices(nmo_engine_t *engine, nmo_object_id_t owner,
                                             const nmo_object_id_t *objects, size_t count,
                                             size_t source_capacity,
                                             nmo_engine_vertex_match_threshold_fn threshold, void *user,
                                             size_t *bytes);
NMO_API void nmo_engine_mesh_follow_vertices(nmo_engine_t *engine, nmo_object_id_t owner, const void *objects,
                                             size_t objects_size, const void *table, size_t table_size);
NMO_API void nmo_engine_entity_follow_visible_bounds(nmo_engine_t *engine, nmo_object_id_t owner,
                                                     const void *objects, size_t size);

NMO_API void nmo_engine_generate_plane(nmo_engine_t *engine, nmo_vector_t position, nmo_vector_t scale,
    int32_t size_x, int32_t size_y);
NMO_API bool nmo_engine_deformation_mesh_count(nmo_engine_t *engine, nmo_object_id_t entity, uint32_t *count);
/** Save the entity's current mesh positions into a host-allocated buffer.
 * Free with nmo_free(nmo_engine_host_allocator(engine), ...). */
NMO_API void *nmo_engine_save_mesh_positions(nmo_engine_t *engine, nmo_object_id_t entity,
                                             size_t *out_size);
/** Restore the entity's mesh positions from a saved buffer and rebuild normals. */
NMO_API void nmo_engine_restore_mesh_positions(nmo_engine_t *engine, nmo_object_id_t entity,
                                               const void *data, size_t size);
/** Return whether the entity's mesh has a live RGBA texture on `material_channel + 1`. */
NMO_API bool nmo_engine_mesh_has_alpha_map(nmo_engine_t *engine, nmo_object_id_t entity,
                                           int32_t material_channel);
NMO_API bool nmo_engine_displace_alpha(nmo_engine_t *engine, nmo_object_id_t entity,
                                       int32_t material_channel, float height);
NMO_API void nmo_engine_deform_magnet(nmo_engine_t *engine, nmo_object_id_t entity,
                                      const void *rest_positions, size_t rest_size,
                                      nmo_vector_t centre, float radius, float max_distance,
                                      float min_distance, float strength, bool sinus, float time);

typedef struct nmo_engine_circular_wave_input {
    float time_factor;
    float height;
    float wavelength;
    nmo_vector_t position;
} nmo_engine_circular_wave_input_t;

/** Prepare circular wave state into a host-allocated buffer.
 * Free with nmo_free(nmo_engine_host_allocator(engine), ...). */
NMO_API void *nmo_engine_prepare_circular_waves(nmo_engine_t *engine, nmo_object_id_t entity,
                                                const nmo_engine_circular_wave_input_t *inputs,
                                                int32_t count, size_t *out_size);
NMO_API bool nmo_engine_step_circular_waves(nmo_engine_t *engine, nmo_object_id_t entity,
                                            int32_t count, float delta,
                                            void *waves_data, size_t waves_size);

typedef struct nmo_engine_spectral_wave_input {
    float y_wavelength;
    float x_wavelength;
    float x_amplitude;
} nmo_engine_spectral_wave_input_t;

/** Prepare Pierson-Moskowitz wave buffers and wind rotation matrix.
 * Free `*out_x_waves` and `*out_y_waves` with nmo_free(nmo_engine_host_allocator(engine), ...). */
NMO_API void nmo_engine_prepare_spectral_waves(nmo_engine_t *engine,
                                               const nmo_engine_spectral_wave_input_t *inputs,
                                               int32_t count, float wind, float max_amplitude,
                                               void **out_x_waves, size_t *out_x_size,
                                               void **out_y_waves, size_t *out_y_size,
                                               nmo_matrix_t *out_wind);
NMO_API bool nmo_engine_step_spectral_waves(nmo_engine_t *engine, nmo_object_id_t entity,
                                            int32_t count, float time, float wave_scale,
                                            const void *x_waves, size_t x_size,
                                            void *y_waves, size_t y_size,
                                            const nmo_matrix_t *wind_matrix);

/** Prepare ripple grid and rest-position buffers.
 * Free `*out_grid` and `*out_rest` with nmo_free(nmo_engine_host_allocator(engine), ...). */
NMO_API bool nmo_engine_prepare_ripple(nmo_engine_t *engine, nmo_object_id_t entity, uint32_t count,
                                       void **out_grid, size_t *out_grid_size,
                                       void **out_rest, size_t *out_rest_size);
NMO_API bool nmo_engine_ripple_is_ready(uint32_t count, const void *grid, size_t grid_size,
                                        const void *rest, size_t rest_size);
NMO_API bool nmo_engine_step_ripple(nmo_engine_t *engine, nmo_object_id_t entity,
                                    uint32_t count, int32_t side,
                                    void *grid_data, size_t grid_size,
                                    const void *rest_data, size_t rest_size,
                                    bool dropping, float drop, float viscosity, float speed);

#ifdef __cplusplus
}
#endif

#endif /* NMO_ENGINE_MESH_EDIT_H */
