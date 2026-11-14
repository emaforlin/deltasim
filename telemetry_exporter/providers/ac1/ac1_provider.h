#pragma once

#include <windows.h>

#include "ac1_shmem.h"
#include "providers/common/game_provider.h"
#include "providers/common/shmem_reader.h"
#include "providers/common/stint_fuel_tracker.h"

/**
 * The original Assetto Corsa (AC1): three fixed blocks, like ACC, under ACC's own
 * block names. The session only picks it while acs.exe is the Kunos title
 * running (providers/common/kunos_game.h): the blocks cannot say which game
 * wrote them.
 */
class AC1Provider : public IGameProvider {
   public:
    AC1Provider();

    bool Connect() override;
    bool Poll(NormalizedTelemetry& out) override;
    const char* Name() const override;
    const char* Key() const override;

   private:
    SharedMemReader<ac1::SPageFilePhysics> physics_reader;
    SharedMemReader<ac1::SPageFileGraphic> graphics_reader;
    SharedMemReader<ac1::SPageFileStatic> static_reader;

    StintFuelTracker stint_fuel;
};
