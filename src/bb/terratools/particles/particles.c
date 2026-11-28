/** @file particles.c TT_ParticleSystems_RT.dll prototype and emitter-shape registration. */

#include "particles.h"

typedef struct particle_prototype {
    nmo_engine_block_desc_t block;
    nmo_engine_particle_shape_t shape;
} particle_prototype_t;

static const particle_prototype_t prototypes[] = {
    {{NMO_GUID_INIT(0x506b40f7, 0x30852e46), "Point Particle System", tt_particle_system,
      tt_particle_system_callback, NULL}, NMO_ENGINE_PARTICLE_POINT},
    {{NMO_GUID_INIT(0x1f1e7188, 0x0ec26d1f), "LinearParticleSystem", tt_particle_system,
      tt_particle_system_callback, NULL}, NMO_ENGINE_PARTICLE_LINEAR},
    {{NMO_GUID_INIT(0x49957bfe, 0x0ff27ffc), "PlanarParticleSystem", tt_particle_system,
      tt_particle_system_callback, NULL}, NMO_ENGINE_PARTICLE_PLANAR},
    {{NMO_GUID_INIT(0x3d7453f9, 0x1dba691f), "CubicParticleSystem", tt_particle_system,
      tt_particle_system_callback, NULL}, NMO_ENGINE_PARTICLE_CUBIC},
    {{NMO_GUID_INIT(0x3fb65480, 0x6ca450e2), "DiscParticleSystem", tt_particle_system,
      tt_particle_system_callback, NULL}, NMO_ENGINE_PARTICLE_DISC},
    {{NMO_GUID_INIT(0x13172f30, 0x3a7876ed), "ObjectParticleSystem", tt_particle_system,
      tt_particle_system_callback, NULL}, NMO_ENGINE_PARTICLE_OBJECT},
    {{NMO_GUID_INIT(0x4a6524c4, 0x13b55824), "CurveParticleSystem", tt_particle_system,
      tt_particle_system_callback, NULL}, NMO_ENGINE_PARTICLE_CURVE},
    {{NMO_GUID_INIT(0x67c90f47, 0x1480721e), "CylindricalParticleSystem", tt_particle_system,
      tt_particle_system_callback, NULL}, NMO_ENGINE_PARTICLE_CYLINDRICAL},
    {{NMO_GUID_INIT(0x67c88f47, 0x8880721e), "SphericalParticleSystem", tt_particle_system,
      tt_particle_system_callback, NULL}, NMO_ENGINE_PARTICLE_SPHERICAL},
    {{NMO_GUID_INIT(0x569d2cc2, 0x3bcb01b9), "TT_TimedependentPointParticlesystem", tt_particle_system,
      tt_particle_system_callback, NULL}, NMO_ENGINE_PARTICLE_TIME_POINT},
    {{NMO_GUID_INIT(0x02da5a18, 0x52227285), "TT WaveParticleSystem", tt_particle_system,
      tt_particle_system_callback, NULL}, NMO_ENGINE_PARTICLE_WAVE},
};

nmo_engine_particle_shape_t tt_particle_shape(nmo_guid_t prototype)
{
    for (size_t i = 0; i < sizeof(prototypes) / sizeof(prototypes[0]); i++) {
        if (nmo_guid_equals(prototypes[i].block.guid, prototype)) {
            return prototypes[i].shape;
        }
    }
    return NMO_ENGINE_PARTICLE_POINT;
}

nmo_status_t bb_tt_register_particles(nmo_engine_t *engine)
{
    nmo_status_t status = nmo_engine_particles_register(engine);
    for (size_t i = 0; status == NMO_OK && i < sizeof(prototypes) / sizeof(prototypes[0]); i++) {
        status = nmo_engine_register_block_ex(engine, &prototypes[i].block, NMO_ENGINE_BLOCK_CHECKPOINT_SAFE);
    }
    return status;
}
