#pragma once

#include <windows.h>

#include "acc_shmem.h"
#include "providers/common/game_provider.h"
#include "providers/common/shmem_reader.h"
#include "providers/common/stint_fuel_tracker.h"

class ACCProvider : public IGameProvider {
   public:
    ACCProvider();

    bool Connect() override;
    bool Poll(NormalizedTelemetry& out) override;
    const char* Name() const override;
    const char* Key() const override;

   private:
    SharedMemReader<SPageFilePhysics> physics_reader;
    SharedMemReader<SPageFileGraphic> graphics_reader;
    SharedMemReader<SPageFileStatic> static_reader;

    StintFuelTracker stint_fuel;
};