#!/usr/bin/env python
"""Capture potentiometer UART readings and export them to an Excel chart.

Expected firmware line:
    POT raw=2048 voltage=1650mV value=2501ohm
"""

from __future__ import annotations

import argparse
import math
import re
import sys
import time
from dataclasses import dataclass
from datetime import datetime, timedelta
from pathlib import Path

from openpyxl import Workbook
from openpyxl.chart import ScatterChart, Reference, Series
from openpyxl.styles import Alignment, Font, PatternFill
from openpyxl.utils import get_column_letter


LINE_RE = re.compile(
    r"POT\s+raw=(?P<raw>\d+)\s+voltage=(?P<voltage>\d+)mV\s+value=(?P<ohm>\d+)ohm"
)


@dataclass
class PotReading:
    index: int
    timestamp: datetime
    elapsed_s: float
    raw: int
    voltage_mv: int
    resistance_ohm: int


def parse_line(line: str, index: int, started_at: float) -> PotReading | None:
    match = LINE_RE.search(line)
    if match is None:
        return None

    return PotReading(
        index=index,
        timestamp=datetime.now(),
        elapsed_s=time.monotonic() - started_at,
        raw=int(match.group("raw")),
        voltage_mv=int(match.group("voltage")),
        resistance_ohm=int(match.group("ohm")),
    )


def make_demo_readings(duration_s: float, sample_period_s: float) -> list[PotReading]:
    readings: list[PotReading] = []
    sample_count = max(1, int(duration_s / sample_period_s))
    now = datetime.now()

    for i in range(sample_count):
        elapsed = i * sample_period_s
        phase = i / max(1, sample_count - 1)
        wave = (math.sin(phase * math.tau * 1.3) + 1.0) / 2.0
        resistance = int(round(wave * 5000.0))
        raw = int(round((resistance / 5000.0) * 4095.0))
        voltage = int(round((raw / 4095.0) * 3300.0))
        readings.append(
            PotReading(
                index=i + 1,
                timestamp=now,
                elapsed_s=elapsed,
                raw=raw,
                voltage_mv=voltage,
                resistance_ohm=resistance,
            )
        )

    return readings


def make_readings_from_log(log_path: Path, sample_period_s: float) -> list[PotReading]:
    readings: list[PotReading] = []
    first_timestamp = datetime.now()

    for line in log_path.read_text(encoding="utf-8", errors="ignore").splitlines():
        match = LINE_RE.search(line)
        if match is None:
            continue

        elapsed = len(readings) * sample_period_s
        readings.append(
            PotReading(
                index=len(readings) + 1,
                timestamp=first_timestamp + timedelta(seconds=elapsed),
                elapsed_s=elapsed,
                raw=int(match.group("raw")),
                voltage_mv=int(match.group("voltage")),
                resistance_ohm=int(match.group("ohm")),
            )
        )

    return readings


def list_serial_ports() -> list[str]:
    try:
        from serial.tools import list_ports
    except ModuleNotFoundError:
        return []

    return [port.device for port in list_ports.comports()]


def pick_serial_port() -> str:
    try:
        from serial.tools import list_ports
    except ModuleNotFoundError as exc:
        raise SystemExit(
            "pyserial is required for live UART capture. Install it with:\n"
            "  python -m pip install pyserial"
        ) from exc

    ports = list(list_ports.comports())
    if not ports:
        raise SystemExit("No serial ports found. Connect the board or pass --port COMx.")

    preferred_words = ("ST", "STLINK", "ST-LINK", "STM", "VCP", "USB SERIAL")
    for port in ports:
        text = f"{port.device} {port.description} {port.manufacturer}".upper()
        if any(word in text for word in preferred_words):
            return port.device

    return ports[0].device


def capture_readings(port: str, baud: int, duration_s: float) -> list[PotReading]:
    try:
        import serial
    except ModuleNotFoundError as exc:
        raise SystemExit(
            "pyserial is required for live UART capture. Install it with:\n"
            "  python -m pip install pyserial"
        ) from exc

    readings: list[PotReading] = []
    started_at = time.monotonic()
    deadline = started_at + duration_s

    with serial.Serial(port=port, baudrate=baud, timeout=1.0) as ser:
        ser.reset_input_buffer()
        print(f"Recording {duration_s:.1f}s from {port} at {baud} baud...")

        while time.monotonic() < deadline:
            raw_line = ser.readline()
            if not raw_line:
                continue

            line = raw_line.decode("ascii", errors="ignore").strip()
            reading = parse_line(line, len(readings) + 1, started_at)
            if reading is None:
                print(f"skip: {line}")
                continue

            readings.append(reading)
            print(
                f"{reading.elapsed_s:7.2f}s  "
                f"{reading.resistance_ohm:5d} ohm  "
                f"raw={reading.raw:4d}  "
                f"{reading.voltage_mv:4d}mV"
            )

    return readings


def autosize_columns(ws) -> None:
    for column_cells in ws.columns:
        width = 10
        for cell in column_cells:
            if cell.value is not None:
                width = max(width, min(28, len(str(cell.value)) + 2))
        ws.column_dimensions[get_column_letter(column_cells[0].column)].width = width


def save_workbook(readings: list[PotReading], output_path: Path) -> None:
    if not readings:
        raise SystemExit("No potentiometer readings were captured.")

    wb = Workbook()
    ws = wb.active
    ws.title = "Readings"

    headers = [
        "Index",
        "Timestamp",
        "Elapsed (s)",
        "ADC Raw",
        "Voltage (mV)",
        "Resistance (ohm)",
    ]
    ws.append(headers)

    for reading in readings:
        ws.append(
            [
                reading.index,
                reading.timestamp,
                reading.elapsed_s,
                reading.raw,
                reading.voltage_mv,
                reading.resistance_ohm,
            ]
        )

    header_fill = PatternFill("solid", fgColor="D9EAF7")
    for cell in ws[1]:
        cell.font = Font(bold=True)
        cell.fill = header_fill
        cell.alignment = Alignment(horizontal="center")

    for row in ws.iter_rows(min_row=2, min_col=2, max_col=2):
        row[0].number_format = "yyyy-mm-dd hh:mm:ss"

    for row in ws.iter_rows(min_row=2, min_col=3, max_col=3):
        row[0].number_format = "0.00"

    for row in ws.iter_rows(min_row=2, min_col=4, max_col=6):
        for cell in row:
            cell.number_format = "#,##0"

    ws.freeze_panes = "A2"
    autosize_columns(ws)

    summary = wb.create_sheet("Summary")
    summary["A1"] = "5k potentiometer capture"
    summary["A1"].font = Font(bold=True, size=14)
    summary["A3"] = "Samples"
    summary["B3"] = len(readings)
    summary["A4"] = "Min resistance (ohm)"
    summary["B4"] = "=MIN(Readings!F:F)"
    summary["A5"] = "Max resistance (ohm)"
    summary["B5"] = "=MAX(Readings!F:F)"
    summary["A6"] = "Average resistance (ohm)"
    summary["B6"] = "=AVERAGE(Readings!F:F)"
    summary["A7"] = "Latest resistance (ohm)"
    summary["B7"] = f"=Readings!F{len(readings) + 1}"
    summary["A8"] = "Source format"
    summary["B8"] = "POT raw=<n> voltage=<mV>mV value=<ohm>ohm"

    for row in summary.iter_rows(min_row=3, max_row=8, min_col=1, max_col=2):
        row[0].font = Font(bold=True)
        row[1].number_format = "#,##0"

    summary.column_dimensions["A"].width = 26
    summary.column_dimensions["B"].width = 42

    chart = ScatterChart()
    chart.title = "Potentiometer Resistance Over Time"
    chart.style = 13
    chart.x_axis.title = "Elapsed (s)"
    chart.y_axis.title = "Resistance (ohm)"
    chart.height = 12
    chart.width = 22

    x_values = Reference(ws, min_col=3, min_row=2, max_row=len(readings) + 1)
    y_values = Reference(ws, min_col=6, min_row=2, max_row=len(readings) + 1)
    series = Series(y_values, x_values, title="Resistance")
    chart.series.append(series)
    summary.add_chart(chart, "D3")

    output_path.parent.mkdir(parents=True, exist_ok=True)
    wb.save(output_path)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Record STM32 potentiometer UART data to an Excel chart."
    )
    parser.add_argument("--port", help="Serial port, e.g. COM5. Auto-detects if omitted.")
    parser.add_argument("--baud", type=int, default=9600, help="UART baud rate.")
    parser.add_argument("--duration", type=float, default=30.0, help="Capture seconds.")
    parser.add_argument(
        "--output",
        type=Path,
        default=Path("outputs") / "potentiometer_readings.xlsx",
        help="Output .xlsx path.",
    )
    parser.add_argument(
        "--demo",
        action="store_true",
        help="Generate demo data without opening a serial port.",
    )
    parser.add_argument(
        "--input-log",
        type=Path,
        help="Parse a captured UART text log instead of opening a serial port.",
    )
    parser.add_argument(
        "--log-sample-period",
        type=float,
        default=0.5,
        help="Seconds between samples when parsing --input-log.",
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()

    if args.input_log:
        readings = make_readings_from_log(args.input_log, args.log_sample_period)
    elif args.demo:
        readings = make_demo_readings(args.duration, sample_period_s=0.5)
    else:
        port = args.port or pick_serial_port()
        readings = capture_readings(port, args.baud, args.duration)

    save_workbook(readings, args.output)
    print(f"Saved {len(readings)} readings to {args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
