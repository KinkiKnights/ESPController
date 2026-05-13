# Captures NDJSON lines (session f2ad96) from USB CDC serial into debug-f2ad96.log
# Usage: python tools/agent_ndjson_serial.py COM5
import sys
import pathlib

try:
    import serial
except ImportError:
    print("Install pyserial: pip install pyserial", file=sys.stderr)
    sys.exit(1)

ROOT = pathlib.Path(__file__).resolve().parents[1]
LOG = ROOT / "debug-f2ad96.log"


def main():
    if len(sys.argv) < 2:
        print("Usage: python tools/agent_ndjson_serial.py COMx", file=sys.stderr)
        sys.exit(1)
    port = sys.argv[1]
    ser = serial.Serial(port, 115200, timeout=0.2)
    buf = b""
    while True:
        chunk = ser.read(4096)
        if not chunk:
            continue
        buf += chunk
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            try:
                s = line.decode("utf-8", errors="replace").strip()
            except Exception:
                continue
            if '"sessionId":"f2ad96"' in s or '"sessionId": "f2ad96"' in s:
                with open(LOG, "a", encoding="utf-8") as f:
                    f.write(s + "\n")


if __name__ == "__main__":
    main()
