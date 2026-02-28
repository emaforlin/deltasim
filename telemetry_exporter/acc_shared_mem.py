#!/usr/bin/env python3
"""
ACC Shared Memory Reader - Similar a como SimHub lee telemetría de ACC.
Lectura directa de memoria compartida (solo funciona si ACC corre en la misma máquina).
"""

import mmap
import struct
import time
import sys
import os
from ctypes import *

# ACC Shared Memory Block Names
ACC_PHYSICS = "Local\\acpmf_physics"
ACC_GRAPHICS = "Local\\acpmf_graphics"
ACC_STATIC = "Local\\acpmf_static"

BINARY_MAGIC = b"ACCBIN1\0"
BINARY_VERSION = 1
BINARY_RECORD_STRUCT = struct.Struct('<d i f i h f f f f i i')

class ACCPhysics(Structure):
    """Physics Data Structure (update on every physics tick)"""
    _fields_ = [
        ('packetId', c_int32),
        ('gas', c_float),
        ('brake', c_float),
        ('fuel', c_float),
        ('gear', c_int32),
        ('rpm', c_int32),
        ('steerAngle', c_float),
        ('speedKmh', c_float),
        ('velocity', c_float * 3),
        ('accG', c_float * 3),
        ('wheelSlip', c_float * 4),
        ('wheelsPressure', c_float * 4),
        ('wheelAngularSpeed', c_float * 4),
        ('tyreCoreTemperature', c_float * 4),
        ('suspensionTravel', c_float * 4),
        ('tc', c_float),
        ('heading', c_float),
        ('pitch', c_float),
        ('roll', c_float),
        ('carDamage', c_float * 5),
        ('pitLimiterOn', c_int32),
        ('abs', c_float),
        ('autoShifterOn', c_int32),
        ('turboBoost', c_float),
        ('airTemp', c_float),
        ('roadTemp', c_float),
        ('localAngularVel', c_float * 3),
        ('finalFF', c_float),
        ('brakeTemp', c_float * 4),
        ('clutch', c_float),
        ('isAIControlled', c_int32),
        ('tyreContactPoint', c_float * 4 * 3),
        ('tyreContactNormal', c_float * 4 * 3),
        ('tyreContactHeading', c_float * 4 * 3),
        ('brakeBias', c_float),
        ('localVelocity', c_float * 3),
        ('slipRatio', c_float * 4),
        ('slipAngle', c_float * 4),
        ('waterTemp', c_float),
        ('brakePressure', c_float),
        ('frontBrakeCompound', c_int32),
        ('rearBrakeCompound', c_int32),
        ('padLife', c_float * 4),
        ('discLife', c_float * 4),
        ('ignitionOn', c_int32),
        ('starterEngineOn', c_int32),
        ('isEngineRunning', c_int32),
        ('kerbVibration', c_float),
        ('slipVibrations', c_float),
        ('gVibrations', c_float),
        ('absVibrations', c_float),
    ]

class ACCGraphics(Structure):
    """Graphics Data Structure (updated every graphics frame)"""
    _fields_ = [
        ('packetId', c_int32),
        ('status', c_int32),
        ('session', c_int32),
        ('currentTime', c_wchar * 15),
        ('lastTime', c_wchar * 15),
        ('bestTime', c_wchar * 15),
        ('split', c_wchar * 15),
        ('completedLaps', c_int32),
        ('position', c_int32),
        ('iCurrentTime', c_int32),
        ('iLastTime', c_int32),
        ('iBestTime', c_int32),
        ('sessionTimeLeft', c_float),
        ('distanceTraveled', c_float),
        ('isInPit', c_int32),
        ('currentSectorIndex', c_int32),
        ('lastSectorTime', c_int32),
        ('numberOfLaps', c_int32),
        ('tyreCompound', c_wchar * 33),
        ('normalizedCarPosition', c_float),
        ('activeCars', c_int32),
        ('carCoordinates', c_float * 60 * 3),
        ('carID', c_int32 * 60),
        ('playerCarID', c_int32),
        ('penaltyTime', c_float),
        ('flag', c_int32),
        ('penalty', c_int32),
        ('idealLineOn', c_int32),
        ('isInPitLane', c_int32),
        ('surfaceGrip', c_float),
        ('mandatoryPitDone', c_int32),
        ('windSpeed', c_float),
        ('windDirection', c_float),
        ('isSetupMenuVisible', c_int32),
        ('mainDisplayIndex', c_int32),
        ('secondaryDisplayIndex', c_int32),
        ('TC', c_int32),
        ('TCCut', c_int32),
        ('EngineMap', c_int32),
        ('ABS', c_int32),
        ('fuelXLap', c_float),
        ('rainLights', c_int32),
        ('flashingLights', c_int32),
        ('lightsStage', c_int32),
        ('exhaustTemperature', c_float),
        ('wiperLV', c_int32),
        ('DriverStintTotalTimeLeft', c_int32),
        ('DriverStintTimeLeft', c_int32),
        ('rainTyres', c_int32),
        ('sessionIndex', c_int32),
        ('usedFuel', c_float),
        ('deltaLapTime', c_wchar * 15),
        ('iDeltaLapTime', c_int32),
        ('estimatedLapTime', c_wchar * 15),
        ('iEstimatedLapTime', c_int32),
        ('isDeltaPositive', c_int32),
        ('iSplit', c_int32),
        ('isValidLap', c_int32),
        ('fuelEstimatedLaps', c_float),
        ('trackStatus', c_wchar * 33),
        ('missingMandatoryPits', c_int32),
        ('Clock', c_float),
        ('directionLightsLeft', c_int32),
        ('directionLightsRight', c_int32),
        ('GlobalYellow', c_int32),
        ('GlobalYellow1', c_int32),
        ('GlobalYellow2', c_int32),
        ('GlobalYellow3', c_int32),
        ('GlobalWhite', c_int32),
        ('GlobalGreen', c_int32),
        ('GlobalChequered', c_int32),
        ('GlobalRed', c_int32),
        ('mfdTyreSet', c_int32),
        ('mfdFuelToAdd', c_float),
        ('mfdTyrePressureLF', c_float),
        ('mfdTyrePressureRF', c_float),
        ('mfdTyrePressureLR', c_float),
        ('mfdTyrePressureRR', c_float),
        ('trackGripStatus', c_int32),
        ('rainIntensity', c_int32),
        ('rainIntensityIn10min', c_int32),
        ('rainIntensityIn30min', c_int32),
        ('currentTyreSet', c_int32),
        ('strategyTyreSet', c_int32),
    ]

class ACCStatic(Structure):
    """Static Data Structure (does not change during a session)"""
    _fields_ = [
        ('smVersion', c_wchar * 15),
        ('acVersion', c_wchar * 15),
        ('numberOfSessions', c_int32),
        ('numCars', c_int32),
        ('carModel', c_wchar * 33),
        ('track', c_wchar * 33),
        ('playerName', c_wchar * 33),
        ('playerSurname', c_wchar * 33),
        ('playerNick', c_wchar * 33),
        ('sectorCount', c_int32),
        ('maxRpm', c_int32),
        ('maxFuel', c_float),
        ('penaltiesEnabled', c_int32),
        ('aidFuelRate', c_float),
        ('aidTireRate', c_float),
        ('aidMechanicalDamage', c_float),
        ('aidAllowTyreBlankets', c_int32),
        ('aidStability', c_float),
        ('aidAutoClutch', c_int32),
        ('aidAutoBlip', c_int32),
        ('PitWindowStart', c_int32),
        ('PitWindowEnd', c_int32),
        ('isOnline', c_int32),
        ('dryTyresName', c_wchar * 33),
        ('wetTyresName', c_wchar * 33),
    ]

def read_shared_memory(name, struct_type):
    """Read a block of ACC shared memory"""
    try:
        # En Windows, usamos CreateFileMapping/MapViewOfFile a través de mmap
        # mmap.mmap(-1, ...) crea memoria compartida en Windows
        shmem = mmap.mmap(-1, sizeof(struct_type), name)
        data = struct_type.from_buffer_copy(shmem.read(sizeof(struct_type)))
        shmem.close()
        return data
    except Exception as e:
        return None

def format_gear(gear):
    """Formats gear for display"""
    if gear == 0:
        return "R"
    elif gear == 1:
        return "N"
    else:
        return str(gear - 1)

def open_binary_writer(filename):
    """Create telemetry binary file and write a small header."""
    file_handle = open(filename, 'wb')
    file_handle.write(BINARY_MAGIC)
    file_handle.write(struct.pack('<II', BINARY_VERSION, BINARY_RECORD_STRUCT.size))
    file_handle.flush()
    return file_handle

def write_to_binary_file(file_handle, physics, graphics=None):
    """Write one fixed-size telemetry record to binary file in real time."""
    if file_handle is None or physics is None:
        return

    lap = graphics.completedLaps if graphics else -1
    position = graphics.position if graphics else -1

    record = BINARY_RECORD_STRUCT.pack(
        time.time(),
        int(physics.packetId),
        float(physics.speedKmh),
        int(physics.rpm),
        int(physics.gear),
        float(physics.gas),
        float(physics.brake),
        float(physics.fuel),
        float(physics.waterTemp),
        int(lap),
        int(position),
    )

    file_handle.write(record)
    file_handle.flush()

def main():
    print("=" * 70)
    print("🏁 ACC Shared Memory Reader")
    print("=" * 70)
    print()
    
    last_packet_id = -1
    updates_count = 0
    start_time = time.time()
    output_filename = "acc_telemetry.bin"

    try:
        binary_file = open_binary_writer(output_filename)
    except Exception as e:
        print(f"❌ No se pudo abrir el archivo binario '{output_filename}': {e}")
        return 1

    print(f"💾 Writing binary telemetry to: {os.path.abspath(output_filename)}")
    
    print("⏳ Waiting for ACC to start...")
    print("   Open ACC and start a session to see live telemetry data.")
    print()
    
    try:
        while True:
            # Read physics data
            physics = read_shared_memory(ACC_PHYSICS, ACCPhysics)
            
            if physics is None:
                print("\r❌ ACC no detectado. Esperando...  ", end='', flush=True)
                time.sleep(1)
                continue
            
            # Read graphics data
            graphics = read_shared_memory(ACC_GRAPHICS, ACCGraphics)
            
            # Only display when new data is available
            if physics.packetId != last_packet_id:
                last_packet_id = physics.packetId
                updates_count += 1
                
                # Clear previous line
                if updates_count == 1:
                    print("\r" + " " * 50 + "\r", end='')
                    print("✅ ¡ACC DETECTED!\n")
                
                # Calculate FPS
                elapsed = time.time() - start_time
                fps = updates_count / elapsed if elapsed > 0 else 0
                
                # Formatear datos
                gear_str = format_gear(physics.gear)
                gas_pct = int(physics.gas * 100)
                brake_pct = int(physics.brake * 100)

                # Escribir en binario en tiempo real
                write_to_binary_file(binary_file, physics, graphics)
                
                # Mostrar datos
                print(f"📊 Update #{updates_count:05d} ({fps:.1f} Hz) | "
                      f"RPM: {physics.rpm:5d} | "
                      f"Speed: {physics.speedKmh:6.1f} km/h | "
                      f"Gear: {gear_str:>2s} | "
                      f"Gas: {gas_pct:3d}% | "
                      f"Brake: {brake_pct:3d}%")
                
                # Mostrar info de sesión si está disponible
                if graphics and updates_count % 20 == 0:
                    print(f"   ⏱️  Lap: {graphics.completedLaps} | "
                          f"Pos: {graphics.position} | "
                          f"Fuel: {physics.fuel:.1f}L | "
                          f"Water: {physics.waterTemp:.0f}°C")
            
            time.sleep(0.016)  # ~60 Hz
            
    except KeyboardInterrupt:
        print("\n\n⛔ User Interrupted. Exiting...")
        print(f"\n📈 Statistics:")
        print(f"   Total updates: {updates_count}")
        print(f"   Runtime: {time.time() - start_time:.1f}s")
        print(f"   Average FPS: {updates_count / (time.time() - start_time):.1f}")
        
    except Exception as e:
        print(f"\n❌ Error: {e}")
        import traceback
        traceback.print_exc()
        return 1
    finally:
        try:
            binary_file.close()
            print(f"\n💾 Binary file closed ({os.path.abspath(output_filename)})")
        except Exception:
            pass
    
    return 0

if __name__ == "__main__":
    if sys.platform != "win32":
        print("❌ ERROR: Este script solo funciona en Windows")
        print("   Shared Memory de ACC solo está disponible en Windows")
        print()
        print("   Alternativas para Linux:")
        print("   1. Usar acc_data_relay.py con Broadcasting UDP")
        print("   2. Correr ACC en Windows y leer remotamente")
        sys.exit(1)
    
    sys.exit(main())
