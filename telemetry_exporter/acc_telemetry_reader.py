import struct
import serial
import time


BINARY_MAGIC = b"ACCBIN1\0"
BINARY_VERSION = 1
BINARY_RECORD_STRUCT = struct.Struct('<d i f i h f f f f i i')

# Telemetry protocol constants
TELEMETRY_START_BYTE_1 = 0xAA
TELEMETRY_START_BYTE_2 = 0x55
TELEM_PKT_DASHBOARD = 0x01
TELEM_PKT_TIMING = 0x02

# Dashboard payload: <HHHbBBBhhHB (17 bytes)
# rpm(H) max_rpm(H) speed_kph(H) gear(b) throttle(B) brake(B) clutch(B) 
# oil_temp(h) water_temp(h) fuel(H) flags(B)
DASHBOARD_STRUCT = struct.Struct('<HHHbBBBhhHB')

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

def create_telemetry_packet(packet_type, payload):
    """Create a telemetry packet with framing and CRC."""
    length = len(payload)
    if length > 240:
        raise ValueError(f"Payload too large: {length} bytes")
    
    # Build packet: START(2) + TYPE(1) + LENGTH(1) + PAYLOAD + CRC(1)
    packet = bytearray()
    packet.append(TELEMETRY_START_BYTE_1)
    packet.append(TELEMETRY_START_BYTE_2)
    packet.append(packet_type)
    packet.append(length)
    packet.extend(payload)
    
    # Calculate CRC over TYPE + LENGTH + PAYLOAD
    crc_data = bytes([packet_type, length]) + payload
    crc = telemetry_crc8(crc_data)
    packet.append(crc)
    
    return bytes(packet)

def acc_to_dashboard_packet(record):
    """Convert ACC telemetry record to dashboard packet payload."""
    # Map ACC data to dashboard fields
    rpm = max(0, min(65535, int(record['rpm'])))
    max_rpm = 9000  # Default, adjust based on car
    speed_kph = max(0, min(65535, int(record['speedKmh'])))
    gear = max(-1, min(127, record['gearRaw']))
    throttle_pct = max(0, min(100, int(record['gas'] * 100)))
    brake_pct = max(0, min(100, int(record['brake'] * 100)))
    clutch_pct = 0  # Not available in ACC data
    oil_temp_c = 0  # Not available in ACC data
    water_temp_c = int(record['waterTemp'])
    fuel_pct = max(0, min(1000, int(record['fuel'] * 1000)))
    flags = 0  # No flags available
    
    # Pack into binary payload
    payload = DASHBOARD_STRUCT.pack(
        rpm, max_rpm, speed_kph, gear,
        throttle_pct, brake_pct, clutch_pct,
        oil_temp_c, water_temp_c, fuel_pct, flags
    )
    
    return create_telemetry_packet(TELEM_PKT_DASHBOARD, payload)

def read_binary_file(filename):
    """Read telemetry records from binary file and return a list of dicts."""
    records = []

    with open(filename, 'rb') as file_handle:
        magic = file_handle.read(len(BINARY_MAGIC))
        if magic != BINARY_MAGIC:
            raise ValueError("Invalid binary file magic")

        header = file_handle.read(8)
        if len(header) != 8:
            raise ValueError("Invalid or incomplete binary header")

        version, record_size = struct.unpack('<II', header)
        if version != BINARY_VERSION:
            raise ValueError(f"Unsupported binary version: {version}")
        if record_size != BINARY_RECORD_STRUCT.size:
            raise ValueError(
                f"Unexpected record size: {record_size} (expected {BINARY_RECORD_STRUCT.size})"
            )

        while True:
            raw_record = file_handle.read(BINARY_RECORD_STRUCT.size)
            if not raw_record:
                break

            if len(raw_record) != BINARY_RECORD_STRUCT.size:
                raise ValueError("Truncated record found at end of file")

            unpacked = BINARY_RECORD_STRUCT.unpack(raw_record)
            records.append({
                'timestamp': unpacked[0],
                'packetId': unpacked[1],
                'speedKmh': unpacked[2],
                'rpm': unpacked[3],
                'gearRaw': unpacked[4],
                'gas': unpacked[5],
                'brake': unpacked[6],
                'fuel': unpacked[7],
                'waterTemp': unpacked[8],
                'lap': unpacked[9],
                'position': unpacked[10],
            })

    return records

SERIAL_PORT="/dev/ttyCH343USB0"
BAUDS=115200

def main():
    filename = 'acc_telemetry.test.bin'
    
    try:
        # Read all telemetry records from file
        telemetry_records = read_binary_file(filename)
        print(f"Loaded {len(telemetry_records)} telemetry records")
        
        # Open serial port
        try:
            ser = serial.Serial(SERIAL_PORT, BAUDS, timeout=1)
            print(f"Opened serial port {SERIAL_PORT} at {BAUDS} baud")
        except serial.SerialException as e:
            print(f"Error opening serial port: {e}")
            print("Continuing in test mode (no serial output)...")
            ser = None
        
        # Send records with timing
        for i, record in enumerate(telemetry_records):
            # Create dashboard packet
            packet = acc_to_dashboard_packet(record)
            
            # Send to serial port
            if ser:
                ser.write(packet)
                ser.flush()
            
            # Print progress
            if i % 100 == 0:
                print(f"Sent record {i}/{len(telemetry_records)}: "
                      f"Speed={record['speedKmh']:.0f} km/h, "
                      f"RPM={record['rpm']}, "
                      f"Gear={record['gearRaw']}")
            
            # Small delay to avoid overwhelming the UART buffer
            time.sleep(0.01)  # 10ms between packets = 100 packets/second
        
        print(f"\nCompleted sending {len(telemetry_records)} records")
        
        if ser:
            ser.close()
            print("Serial port closed")
            
    except Exception as e:
        print(f"Error: {e}")
        import traceback
        traceback.print_exc()

if __name__ == "__main__":
    main()
