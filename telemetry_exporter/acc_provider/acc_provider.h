#pragma once

#include <Windows.h>

#include "acc_shmem.h"
#include "game_provider/game_provider.h"
#include "utils/shmem_reader.cpp"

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