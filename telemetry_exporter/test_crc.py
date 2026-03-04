#!/usr/bin/env python3
"""Test script to verify CRC calculation matches between Python and C."""

import struct

def telemetry_crc8(data):
    """Compute CRC-8/MAXIM (poly 0x31, init 0x00)."""
    crc = 0x00
    for byte in data:
        crc ^= byte
        for _ in range(8):
            if crc & 0x80:
                crc = ((crc << 1) ^ 0x31) & 0xFF
            else:
                crc = (crc << 1) & 0xFF
    return crc

# Test with some known data
DASHBOARD_STRUCT = struct.Struct('<HHHbBBBhhHB')

# Create test payload with zeros
payload = DASHBOARD_STRUCT.pack(
    0,    # rpm
    9000, # max_rpm
    0,    # speed_kph
    0,    # gear
    0,    # throttle
    0,    # brake
    0,    # clutch
    0,    # oil_temp
    0,    # water_temp
    0,    # fuel
    0     # flags
)

print(f"Payload size: {len(payload)} bytes")
print(f"Payload hex: {payload.hex()}")

# Calculate CRC
packet_type = 0x01
length = len(payload)

crc_data = bytes([packet_type, length]) + payload
crc = telemetry_crc8(crc_data)

print(f"\nType: 0x{packet_type:02X}")
print(f"Length: {length}")
print(f"CRC data: {crc_data.hex()}")
print(f"CRC: 0x{crc:02X}")

# Build complete packet
packet = bytearray()
packet.append(0xAA)
packet.append(0x55)
packet.append(packet_type)
packet.append(length)
packet.extend(payload)
packet.append(crc)

print(f"\nComplete packet ({len(packet)} bytes):")
print(packet.hex())
