import struct

BINARY_MAGIC = b"ACCBIN1\0"
BINARY_VERSION = 1
BINARY_RECORD_STRUCT = struct.Struct('<d i f i h f f f f i i')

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

def main():
    filename = 'acc_telemetry.bin'
    try:
        telemetry_records = read_binary_file(filename)
        for record in telemetry_records:
            print(record)
    except Exception as e:
        print(f"Error reading binary file: {e}")

main()