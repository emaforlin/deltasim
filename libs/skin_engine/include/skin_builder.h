#ifndef SKIN_BUILDER_H
#define SKIN_BUILDER_H

#include "skin_engine.h"
#include "skin_types.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool skin_builder_build_ui(skin_engine_t *engine, skin_desc_t *desc);

#ifdef __cplusplus
}
#endif

#endif /* SKIN_BUILDER_H */