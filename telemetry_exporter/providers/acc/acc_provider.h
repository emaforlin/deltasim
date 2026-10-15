#pragma once

#include <windows.h>

#include "acc_shmem.h"
#include "providers/common/game_provider.h"
#include "providers/common/shmem_reader.h"

class ACCProvider : public IGameProvider {
   public:
    ACCProvider();

    bool Connect();
    bool Poll(NormalizedTelemetry& out);
    const char* Name() const;

   private:
    SharedMemReader<SPageFilePhysics> physics_reader;
    SharedMemReader<SPageFileGraphic> graphics_reader;
    SharedMemReader<SPageFileStatic> static_reader;
};