#!/usr/bin/env python3
"""Send requests to the SENM3Dx controller and check every response byte by byte.

Made to find garbled serial output (bench 2026-12-06: the first 32 bytes of a response
after an idle pause arrived as 64 garbage bytes). Every line that is not plain ASCII is
printed in hex together with the idle time before it; `--log` keeps all received lines.

    python3 tools/serial_capture.py /dev/ttyUSB0 --command "MEAS? 100" --count 50 --interval 1

Several `--command` options are sent in turn (e.g. `STAT?` and `MEAS? 100` for the serial
load test). Protocol: docs/serial-protocol.md.
"""

import argparse
import sys
import time
from dataclasses import dataclass

import serial

BAUD_RATE = 115200
READ_TIMEOUT_S = 0.01
# Resync discards input until the line has been quiet this long; the first open after
# flashing can deliver a burst of stale data (docs/verification.md, note 2).
RESYNC_QUIET_S = 0.1
RESYNC_MAX_S = 2.0
DEFAULT_RESPONSE_TIMEOUT_S = 15.0  # MEAS? 10000 takes 10 s
# A garbled line may have lost its OK/ERR prefix: without a further line within this time,
# it is taken as the end of the response.
GARBLED_QUIET_S = 0.5
MAX_HEX_BYTES = 96
OK_PREFIX = b"OK"
ERR_PREFIX = b"ERR"
LOG_PREFIX = b"#"
LINE_END = b"\n"
ALLOWED_CONTROL_BYTES = {0x0D}  # CR before LF


@dataclass
class Line:
    data: bytes  # without the LF
    gap_before_s: (
        float  # idle time between the previous byte and this line's first byte
    )


@dataclass
class Counts:
    requests: int = 0
    ok: int = 0
    err: int = 0
    timeouts: int = 0
    log_lines: int = 0
    garbled_lines: int = 0
    garbled_ends: int = 0  # responses that ended with a garbled line instead of OK/ERR


def open_port(name: str) -> serial.Serial:
    """Opens the port without resetting the ESP32.

    DTR and RTS keep pyserial's default (asserted). Setting them False before open() resets
    the board: Linux asserts both on open, pyserial then clears DTR before RTS, and RTS
    asserted alone pulls EN low.
    """
    return serial.Serial(name, BAUD_RATE, timeout=READ_TIMEOUT_S)


class LineReader:
    """Splits received bytes into lines and remembers the idle time before each line."""

    def __init__(self, port: serial.Serial, log_file):
        self._port = port
        self._log_file = log_file
        self._buffer = b""
        self._line_gap_s = 0.0
        self._last_byte_time = time.monotonic()

    def read_line(self, deadline: float) -> Line | None:
        """Returns the next complete line, or None if none arrives before `deadline`."""
        while LINE_END not in self._buffer:
            if time.monotonic() > deadline:
                return None
            self._receive()
        data, self._buffer = self._buffer.split(LINE_END, 1)
        line = Line(data, self._line_gap_s)
        self._line_gap_s = 0.0
        self._log(line)
        return line

    def _receive(self) -> None:
        chunk = self._port.read(self._port.in_waiting or 1)
        if not chunk:
            return
        now = time.monotonic()
        if not self._buffer:
            self._line_gap_s = now - self._last_byte_time
        self._buffer += chunk
        self._last_byte_time = now

    def _log(self, line: Line) -> None:
        if self._log_file is None:
            return
        self._log_file.write(
            f"{time.time():.3f} gap={line.gap_before_s:.3f} {line.data.hex(' ')}\n"
        )


def is_garbled(data: bytes) -> bool:
    return any(
        byte >= 0x80 or (byte < 0x20 and byte not in ALLOWED_CONTROL_BYTES)
        for byte in data
    )


def hex_dump(data: bytes) -> str:
    shown = data[:MAX_HEX_BYTES].hex(" ")
    if len(data) > MAX_HEX_BYTES:
        shown += f" ... ({len(data)} bytes)"
    return shown


def report_garbled(request_index: int, command: str, line: Line) -> None:
    printable_tail = line.data.decode("ascii", errors="replace")[-60:]
    print(
        f"GARBLED request {request_index} ({command}): {len(line.data)} bytes after {line.gap_before_s:.3f} s idle"
    )
    print(f"  hex:  {hex_dump(line.data)}")
    print(f"  tail: {printable_tail}")


def send(port: serial.Serial, command: str) -> None:
    port.write(command.encode("ascii") + LINE_END)


def count_line(counts: Counts, line: Line) -> None:
    if is_garbled(line.data):
        counts.garbled_lines += 1
    if line.data.startswith(LOG_PREFIX):
        counts.log_lines += 1


def run_request(
    reader: LineReader,
    port: serial.Serial,
    command: str,
    index: int,
    counts: Counts,
    timeout_s: float,
) -> None:
    """Sends one request and reads up to its terminal line, reporting garbled lines."""
    counts.requests += 1
    send(port, command)
    deadline = time.monotonic() + timeout_s
    has_garbled_line = False
    while True:
        line = reader.read_line(deadline)
        if line is None and has_garbled_line:
            counts.garbled_ends += 1
            return
        if line is None:
            counts.timeouts += 1
            print(f"TIMEOUT request {index} ({command})")
            return
        count_line(counts, line)
        if is_garbled(line.data):
            report_garbled(index, command, line)
            has_garbled_line = True
            deadline = min(deadline, time.monotonic() + GARBLED_QUIET_S)
        if line.data.startswith(OK_PREFIX):
            counts.ok += 1
            return
        if line.data.startswith(ERR_PREFIX):
            counts.err += 1
            print(
                f"ERR request {index} ({command}): {line.data.decode('ascii', errors='replace')}"
            )
            return


def resync(port: serial.Serial) -> int:
    """Empty line, then discards input until the line is quiet (docs/serial-protocol.md).

    Returns the number of discarded bytes.
    """
    send(port, "")
    deadline = time.monotonic() + RESYNC_MAX_S
    quiet_since = time.monotonic()
    discarded = 0
    while time.monotonic() - quiet_since < RESYNC_QUIET_S:
        if time.monotonic() > deadline:
            break
        chunk = port.read(port.in_waiting or 1)
        if chunk:
            discarded += len(chunk)
            quiet_since = time.monotonic()
    return discarded


def print_summary(counts: Counts) -> None:
    print(
        f"requests={counts.requests} ok={counts.ok} err={counts.err} timeouts={counts.timeouts} "
        f"garbled_lines={counts.garbled_lines} garbled_ends={counts.garbled_ends} "
        f"log_lines={counts.log_lines}"
    )


def parse_arguments() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument("port", help="serial port, e.g. /dev/ttyUSB0")
    parser.add_argument(
        "--command", action="append", help="request to send (repeatable, sent in turn)"
    )
    parser.add_argument(
        "--count", type=int, default=20, help="number of requests (default 20)"
    )
    parser.add_argument(
        "--interval", type=float, default=0.0, help="idle seconds between requests"
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=DEFAULT_RESPONSE_TIMEOUT_S,
        help="seconds per response",
    )
    parser.add_argument(
        "--log", help="file for every received line (time, idle gap, hex)"
    )
    return parser.parse_args()


def main() -> int:
    args = parse_arguments()
    commands = args.command or ["MEAS? 100"]
    log_file = open(args.log, "w") if args.log else None
    counts = Counts()
    with open_port(args.port) as port:
        discarded = resync(port)
        if discarded:
            print(f"resync: discarded {discarded} bytes")
        reader = LineReader(port, log_file)
        run_request(reader, port, "*IDN?", 0, counts, args.timeout)
        for index in range(1, args.count + 1):
            time.sleep(args.interval)
            command = commands[(index - 1) % len(commands)]
            run_request(reader, port, command, index, counts, args.timeout)
    if log_file is not None:
        log_file.close()
    print_summary(counts)
    is_clean = counts.garbled_lines == 0 and counts.timeouts == 0
    return 0 if is_clean else 1


if __name__ == "__main__":
    sys.exit(main())
