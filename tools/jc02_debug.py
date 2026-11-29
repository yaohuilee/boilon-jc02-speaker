"""Send a command to a JC-02 debug build over USB Serial/JTAG."""

import argparse
import sys
import time

import serial


def exchange(port, command, timeout=3.0):
    port.reset_input_buffer()
    port.write(f"JC02 {command}\n".encode("ascii"))
    deadline = time.monotonic() + timeout
    pending = b""
    while time.monotonic() < deadline:
        pending += port.read_until(size=4096)
        while b"\n" in pending:
            line, pending = pending.split(b"\n", 1)
            if line.startswith((b"JC02 OK ", b"JC02 ERR ")):
                return line.decode("utf-8").strip()
        if len(pending) >= 4096:
            pending = b""
    raise TimeoutError("No JC02 reply. Check the port and whether the USB debug build is running.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="Serial port, for example COM10")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("ping")
    commands.add_parser("status")
    commands.add_parser("web")
    commands.add_parser("music")
    key = commands.add_parser("key")
    key.add_argument("name", choices=("confirm", "previous", "next", "confirm_hold"))
    args = parser.parse_args()
    command = args.command.upper()
    if args.command == "key":
        command += f" {args.name}"

    try:
        with serial.Serial(baudrate=115200, timeout=0.1, write_timeout=1) as port:
            port.port = args.port
            port.dtr = False
            port.rts = False
            port.open()
            reply = exchange(port, command)
        print(reply)
        return int(reply.startswith("JC02 ERR "))
    except (serial.SerialException, TimeoutError) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
