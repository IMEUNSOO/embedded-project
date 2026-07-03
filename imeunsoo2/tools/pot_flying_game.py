#!/usr/bin/env python
"""8-bit flying game controlled by STM32 potentiometer UART readings.

The firmware line format expected on UART is:
    GAME ON
    POT raw=2048 voltage=1650mV value=2501ohm pot2_raw=1200 pot2_voltage=967mV pot2_value=1465ohm cds_raw=1234 cds_voltage=994mV
    GAME OFF
"""

from __future__ import annotations

import argparse
import atexit
import math
import queue
import random
import re
import subprocess
import sys
import threading
import time
import tkinter as tk
from pathlib import Path

try:
    import winsound
except ImportError:  # Non-Windows fallback.
    winsound = None


WIDTH = 960
HEIGHT = 540
GROUND_CLEARANCE = 54
TOP_LIMIT = 64
SPRITE_SCALE = 5
LINE_RE = re.compile(
    r"POT\s+raw=(?P<raw>\d+)\s+voltage=(?P<voltage>\d+)mV\s+value=(?P<ohm>\d+)ohm"
    r"(?:\s+pot2_raw=(?P<raw2>\d+)\s+pot2_voltage=(?P<voltage2>\d+)mV\s+pot2_value=(?P<ohm2>\d+)ohm)?"
    r"(?:\s+cds_raw=(?P<cds_raw>\d+)\s+cds_voltage=(?P<cds_voltage>\d+)mV)?"
    r"(?:\s+summer=(?P<summer>\d+))?"
)
BOOST_DURATION_SECONDS = 8.0


class SerialPotReader(threading.Thread):
    def __init__(
        self,
        port: str,
        baud: int,
        output: queue.Queue[tuple[str, int, int, int, int, int, int, int, int]],
        stop_event: threading.Event,
        demo: bool,
        command_file: Path,
    ) -> None:
        super().__init__(daemon=True)
        self.port = port
        self.baud = baud
        self.output = output
        self.stop_event = stop_event
        self.demo = demo
        self.command_file = command_file
        self.process: subprocess.Popen[str] | None = None

    def _log_debug(self, message: str) -> None:
        try:
            log_path = Path(__file__).resolve().parent.parent / "outputs" / "serial_reader_debug.log"
            log_path.parent.mkdir(parents=True, exist_ok=True)
            with log_path.open("a", encoding="utf-8") as log_file:
                log_file.write(f"{time.strftime('%H:%M:%S')} {message}\n")
        except OSError:
            pass

    def shutdown(self) -> None:
        if self.process is None or self.process.poll() is not None:
            return

        self.process.terminate()
        try:
            self.process.wait(timeout=1.0)
        except subprocess.TimeoutExpired:
            self.process.kill()

    def run(self) -> None:
        if self.demo:
            self._run_demo()
            return

        script = Path(__file__).with_name("serial_pot_stream.ps1")
        command = [
            "powershell",
            "-NoProfile",
            "-ExecutionPolicy",
            "Bypass",
            "-File",
            str(script),
            "-Port",
            self.port,
            "-Baud",
            str(self.baud),
            "-CommandFile",
            str(self.command_file),
        ]

        while not self.stop_event.is_set():
            try:
                self._log_debug("starting serial bridge")
                self.process = subprocess.Popen(
                    command,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.DEVNULL,
                    text=True,
                    encoding="utf-8",
                    errors="ignore",
                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                )

                assert self.process.stdout is not None
                while not self.stop_event.is_set():
                    line = self.process.stdout.readline()
                    if line == "":
                        if self.process.poll() is not None:
                            self._log_debug(f"serial bridge exited with {self.process.returncode}")
                            break
                        continue
                    self._handle_line(line)
            except Exception as exc:
                self._log_debug(f"serial bridge exception: {exc!r}")
            finally:
                self.shutdown()
                self.process = None

            if not self.stop_event.is_set():
                time.sleep(0.8)

    def _run_demo(self) -> None:
        started_at = time.monotonic()
        self.output.put(("on", 0, 0, 0, 0, 0, 0, 0, 0))
        while not self.stop_event.is_set():
            phase = (time.monotonic() - started_at) * 0.55
            ohm = int((math.sin(phase) + 1.0) * 2500.0)
            raw = int((ohm / 5000.0) * 4095.0)
            mv = int((raw / 4095.0) * 3300.0)
            ohm2 = int((math.sin(phase * 0.82 + 1.8) + 1.0) * 2500.0)
            raw2 = int((ohm2 / 5000.0) * 4095.0)
            mv2 = int((raw2 / 4095.0) * 3300.0)
            light_raw = int((math.sin(phase * 0.45) + 1.0) * 2047.5)
            light_mv = int((light_raw / 4095.0) * 3300.0)
            self.output.put(("pot", raw, mv, ohm, raw2, mv2, ohm2, light_raw, light_mv))
            time.sleep(0.05)

    def _handle_line(self, line: str) -> None:
        text = line.strip().upper()
        if text in {"GAME ON", "LED ON"}:
            self.output.put(("on", 0, 0, 0, 0, 0, 0, 0, 0))
            return
        if text in {"GAME OFF", "LED OFF"}:
            self.output.put(("off", 0, 0, 0, 0, 0, 0, 0, 0))
            return
        if text in {"SUMMER ON", "THEME SUMMER"}:
            self.output.put(("summer", 1, 0, 0, 0, 0, 0, 0, 0))
            return
        if text in {"SUMMER OFF", "THEME DEFAULT"}:
            self.output.put(("summer", 0, 0, 0, 0, 0, 0, 0, 0))
            return

        match = LINE_RE.search(line)
        if match is None:
            return

        pot_raw = int(match.group("raw"))
        pot_voltage = int(match.group("voltage"))
        pot2_raw = int(match.group("raw2")) if match.group("raw2") is not None else pot_raw
        pot2_voltage = int(match.group("voltage2")) if match.group("voltage2") is not None else pot_voltage
        pot2_ohm = int(match.group("ohm2")) if match.group("ohm2") is not None else int(match.group("ohm"))
        cds_raw = int(match.group("cds_raw")) if match.group("cds_raw") is not None else pot_raw
        cds_voltage = int(match.group("cds_voltage")) if match.group("cds_voltage") is not None else pot_voltage

        if match.group("summer") is not None:
            summer_enabled = 1 if int(match.group("summer")) != 0 else 0
            self.output.put(("summer", summer_enabled, 0, 0, 0, 0, 0, 0, 0))

        self.output.put(
            ("pot", pot_raw, pot_voltage, int(match.group("ohm")), pot2_raw, pot2_voltage, pot2_ohm, cds_raw, cds_voltage)
        )


class Chiptune(threading.Thread):
    def __init__(self, stop_event: threading.Event, enabled: bool) -> None:
        super().__init__(daemon=True)
        self.stop_event = stop_event
        self.enabled = enabled and winsound is not None

    def run(self) -> None:
        if not self.enabled:
            return

        notes = [
            (392, 180),
            (523, 180),
            (659, 180),
            (784, 360),
            (659, 180),
            (523, 180),
            (440, 360),
            (0, 120),
            (349, 180),
            (440, 180),
            (587, 180),
            (698, 360),
            (587, 180),
            (440, 180),
            (392, 360),
            (0, 160),
        ]

        while not self.stop_event.is_set():
            for frequency, duration in notes:
                if self.stop_event.is_set():
                    return
                if frequency == 0:
                    time.sleep(duration / 1000.0)
                else:
                    winsound.Beep(frequency, duration)


class FlyingGame:
    def __init__(self, args: argparse.Namespace) -> None:
        self.args = args
        self.stop_event = threading.Event()
        self.readings: queue.Queue[tuple[str, int, int, int, int, int, int, int, int]] = queue.Queue()
        self.raw = 0
        self.voltage_mv = 0
        self.ohm = 0
        self.pot_value = None
        self.pot_min = 4095.0
        self.pot_max = 0.0
        self.raw2 = 0
        self.voltage2_mv = 0
        self.ohm2 = 0
        self.pot2_value = None
        self.pot2_min = 4095.0
        self.pot2_max = 0.0
        self.cds_raw = 0
        self.cds_voltage_mv = 0
        self.light_value = 0.0
        self.light_min = 4095.0
        self.light_max = 0.0
        self.light_mode = "day"
        self.season_mode = "normal"
        self.game_active = args.demo or args.start_open
        self.status = "a-status"
        self.boost_until = 0.0
        self.target_y = HEIGHT * 0.5
        self.sprite_y = self.target_y
        self.sprite_x = WIDTH * 0.56
        self.target2_y = HEIGHT * 0.55
        self.sprite2_y = self.target2_y
        self.sprite2_x = WIDTH * 0.27
        self.cloud_offset = 0.0
        self.item_x = WIDTH + 120.0
        self.item_y = HEIGHT * 0.45
        self.item_visible = True
        self.item_respawn_at = 0.0
        self.frame = 0
        self.last_reading_at = 0.0
        self.command_file = Path(__file__).resolve().parent.parent / "outputs" / "game_status_command.txt"
        self.command_file.parent.mkdir(parents=True, exist_ok=True)
        self._send_status("A")

        self.root = tk.Tk()
        self.root.title("Potentiometer Sky Ride")
        self.root.resizable(False, False)
        self.canvas = tk.Canvas(
            self.root,
            width=WIDTH,
            height=HEIGHT,
            bg="#3b86ff",
            highlightthickness=0,
        )
        self.canvas.pack()
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        if not self.game_active:
            self.root.withdraw()

        self.serial_thread = SerialPotReader(
            args.port,
            args.baud,
            self.readings,
            self.stop_event,
            args.demo,
            self.command_file,
        )
        self.music_thread = Chiptune(self.stop_event, args.pc_music and not args.no_music)
        atexit.register(self._shutdown_background)

    def run(self) -> None:
        self.serial_thread.start()
        self.music_thread.start()
        self._tick()
        self.root.mainloop()

    def close(self) -> None:
        self._shutdown_background()
        self.root.destroy()

    def _shutdown_background(self) -> None:
        self.stop_event.set()
        self.serial_thread.shutdown()

    def _tick(self) -> None:
        self._consume_readings()
        if self.game_active:
            self._update()
            self._draw()
        self.root.after(16, self._tick)

    def _consume_readings(self) -> None:
        got_reading = False
        while True:
            try:
                kind, raw, voltage_mv, ohm, raw2, voltage2_mv, ohm2, cds_raw, cds_voltage_mv = self.readings.get_nowait()
            except queue.Empty:
                break

            if kind == "on":
                self._show_game()
            elif kind == "off":
                self._hide_game()
            elif kind == "summer":
                self.season_mode = "summer" if raw != 0 else "normal"
            elif kind == "pot":
                self.raw = raw
                self.voltage_mv = voltage_mv
                self.ohm = ohm
                self.raw2 = raw2
                self.voltage2_mv = voltage2_mv
                self.ohm2 = ohm2
                self._update_pot_range(raw, 1)
                self._update_pot_range(raw2, 2)
                self.cds_raw = cds_raw
                self.cds_voltage_mv = cds_voltage_mv
                self._update_light_mode(cds_raw)
                self._show_game()
                got_reading = True

        if got_reading:
            self.last_reading_at = time.monotonic()

    def _show_game(self) -> None:
        if not self.game_active:
            self.game_active = True
            self._set_status("A")
            self._respawn_item()
            self.root.deiconify()
            self.root.lift()

    def _hide_game(self) -> None:
        if self.game_active:
            self.game_active = False
            self._set_status("A")
            self.root.withdraw()

    def _send_status(self, status: str) -> None:
        try:
            self.command_file.write_text(f"STATUS {status}\n", encoding="ascii")
        except OSError:
            pass

    def _set_status(self, status: str) -> None:
        next_status = "b-status" if status == "B" else "a-status"
        if self.status != next_status:
            self.status = next_status
            self._send_status(status)
        elif status == "A":
            self._send_status("A")

    def _speed_multiplier(self) -> float:
        return 1.85 if self.status == "b-status" else 1.0

    def _update_light_mode(self, raw: int) -> None:
        if self.light_value == 0.0:
            self.light_value = float(raw)
        else:
            self.light_value = (self.light_value * 0.45) + (float(raw) * 0.55)

        if float(raw) < self.light_min:
            self.light_min = float(raw)
        if float(raw) > self.light_max:
            self.light_max = float(raw)

        observed_span = self.light_max - self.light_min
        if self.args.auto_light and observed_span >= float(self.args.light_auto_span):
            threshold = (self.light_min + self.light_max) * 0.5
            hysteresis = min(float(self.args.light_hysteresis), max(20.0, observed_span * 0.18))
        else:
            threshold = float(self.args.light_threshold)
            hysteresis = float(self.args.light_hysteresis)

        if self.args.invert_light:
            day_limit = threshold - hysteresis
            night_limit = threshold + hysteresis

            if self.light_mode == "day" and self.light_value >= night_limit:
                self.light_mode = "night"
            elif self.light_mode == "night" and self.light_value <= day_limit:
                self.light_mode = "day"
        else:
            day_limit = threshold + hysteresis
            night_limit = threshold - hysteresis

            if self.light_mode == "day" and self.light_value <= night_limit:
                self.light_mode = "night"
            elif self.light_mode == "night" and self.light_value >= day_limit:
                self.light_mode = "day"

    def _update_pot_range(self, raw: int, player: int) -> None:
        raw_value = float(raw)

        if player == 2:
            if self.pot2_value is None:
                self.pot2_value = raw_value
            else:
                self.pot2_value = (self.pot2_value * 0.45) + (raw_value * 0.55)

            if raw_value < self.pot2_min:
                self.pot2_min = raw_value
            if raw_value > self.pot2_max:
                self.pot2_max = raw_value
            return

        if self.pot_value is None:
            self.pot_value = raw_value
        else:
            self.pot_value = (self.pot_value * 0.45) + (raw_value * 0.55)

        if raw_value < self.pot_min:
            self.pot_min = raw_value
        if raw_value > self.pot_max:
            self.pot_max = raw_value

    def _pot_ratio(self, player: int = 1) -> float:
        if player == 2:
            raw = self.raw2
            value = self.pot2_value
            pot_min = self.pot2_min
            pot_max = self.pot2_max
            invert = self.args.invert_pot2
        else:
            raw = self.raw
            value = self.pot_value
            pot_min = self.pot_min
            pot_max = self.pot_max
            invert = self.args.invert_pot

        if value is None:
            ratio = float(raw) / 4095.0
        else:
            observed_span = pot_max - pot_min
            if self.args.auto_pot and observed_span >= float(self.args.pot_auto_span):
                ratio = (value - pot_min) / observed_span
            else:
                ratio = value / 4095.0

        ratio = max(0.0, min(1.0, ratio))
        if invert:
            ratio = 1.0 - ratio
        return ratio

    def _respawn_item(self) -> None:
        self.item_x = WIDTH + random.randint(90, 240)
        self.item_y = random.randint(TOP_LIMIT + 40, HEIGHT - GROUND_CLEARANCE - 70)
        self.item_visible = True

    def _collect_item(self) -> None:
        self.boost_until = time.monotonic() + BOOST_DURATION_SECONDS
        self._set_status("B")
        self.item_visible = False
        self.item_respawn_at = time.monotonic() + 4.0

    def _update(self) -> None:
        now = time.monotonic()
        if self.status == "b-status" and now >= self.boost_until:
            self._set_status("A")

        ratio = self._pot_ratio(1)
        ratio2 = self._pot_ratio(2)
        bottom = HEIGHT - GROUND_CLEARANCE
        self.target_y = bottom - ratio * (bottom - TOP_LIMIT)
        self.target2_y = bottom - ratio2 * (bottom - TOP_LIMIT)
        speed = self._speed_multiplier()
        self.sprite_y += (self.target_y - self.sprite_y) * min(0.42, 0.22 * speed)
        self.sprite2_y += (self.target2_y - self.sprite2_y) * min(0.42, 0.22 * speed)
        self.cloud_offset = (self.cloud_offset + (1.6 * speed)) % WIDTH

        if self.item_visible:
            self.item_x -= 3.1 * speed
            if self._item_collides_with_any_player():
                self._collect_item()
            elif self.item_x < -150:
                self.item_visible = False
                self.item_respawn_at = now + 1.5
        elif now >= self.item_respawn_at:
            self._respawn_item()

        self.frame += 1

    def _item_collides_with_any_player(self) -> bool:
        item_cx = self.item_x + 58
        item_cy = self.item_y + 34
        player1_hit = (abs(item_cx - (self.sprite_x + 55)) < 105) and (abs(item_cy - (self.sprite_y + 20)) < 88)
        player2_hit = (abs(item_cx - self.sprite2_x) < 110) and (abs(item_cy - (self.sprite2_y + 10)) < 96)
        return player1_hit or player2_hit

    def _draw(self) -> None:
        c = self.canvas
        c.delete("all")
        self._draw_sky()
        self._draw_cloud_band()
        if self.item_visible:
            self._draw_breakfast_item(int(self.item_x), int(self.item_y), self.frame)
        self._draw_flying_castle(int(self.sprite2_x), int(self.sprite2_y), self.frame)
        self._draw_riders(int(self.sprite_x), int(self.sprite_y), self.frame)
        self._draw_hud()

    def _draw_sky(self) -> None:
        if self.season_mode == "summer":
            self._draw_summer_sky()
            return

        c = self.canvas
        if self.light_mode == "night":
            c.create_rectangle(0, 0, WIDTH, HEIGHT, fill="#0f1d46", width=0)
            c.create_rectangle(0, 0, WIDTH, int(HEIGHT * 0.42), fill="#13285f", width=0)
            c.create_oval(WIDTH - 140, 48, WIDTH - 82, 106, fill="#f6e9a5", outline="#f6e9a5")
            c.create_oval(WIDTH - 120, 42, WIDTH - 60, 102, fill="#13285f", outline="#13285f")
            for i in range(38):
                x = (i * 73 + 31) % WIDTH
                y = 28 + ((i * 47) % 180)
                size = 2 + (i % 2)
                c.create_rectangle(x, y, x + size, y + size, fill="#e9f4ff", width=0)
            for i in range(10):
                x = (i * 121 + int(self.cloud_offset * 0.2)) % (WIDTH + 160) - 80
                y = 54 + (i % 4) * 40
                c.create_rectangle(x, y, x + 34, y + 8, fill="#233d79", width=0)
        else:
            c.create_rectangle(0, 0, WIDTH, HEIGHT, fill="#3987ff", width=0)
            c.create_rectangle(0, 0, WIDTH, int(HEIGHT * 0.35), fill="#3f8eff", width=0)
            for i in range(12):
                x = (i * 97 + int(self.cloud_offset * 0.3)) % (WIDTH + 160) - 80
                y = 34 + (i % 4) * 38
                c.create_rectangle(x, y, x + 34, y + 8, fill="#5aa2ff", width=0)

    def _draw_summer_sky(self) -> None:
        c = self.canvas
        c.create_rectangle(0, 0, WIDTH, HEIGHT, fill="#43a7ff", width=0)
        c.create_rectangle(0, 0, WIDTH, int(HEIGHT * 0.34), fill="#4fb8ff", width=0)
        c.create_rectangle(0, int(HEIGHT * 0.58), WIDTH, HEIGHT, fill="#2aa7d9", width=0)
        c.create_rectangle(0, int(HEIGHT * 0.70), WIDTH, HEIGHT, fill="#f7d66b", width=0)
        c.create_rectangle(0, int(HEIGHT * 0.75), WIDTH, HEIGHT, fill="#eec45b", width=0)

        sun_x = WIDTH - 126
        sun_y = 56
        c.create_rectangle(sun_x, sun_y + 20, sun_x + 84, sun_y + 60, fill="#ffe66d", width=0)
        c.create_rectangle(sun_x + 20, sun_y, sun_x + 64, sun_y + 80, fill="#fff08f", width=0)
        c.create_rectangle(sun_x + 8, sun_y + 8, sun_x + 76, sun_y + 72, fill="#ffe66d", width=0)

        for i in range(6):
            x = (i * 188 - int(self.cloud_offset * 0.16)) % (WIDTH + 160) - 80
            y = 78 + (i % 3) * 48
            c.create_rectangle(x, y, x + 42, y + 8, fill="#9dddff", width=0)
            c.create_rectangle(x + 18, y - 8, x + 64, y, fill="#c8f0ff", width=0)

        wave_y = int(HEIGHT * 0.62)
        for i in range(12):
            x = (i * 100 - int(self.cloud_offset * 1.25)) % (WIDTH + 120) - 60
            c.create_rectangle(x, wave_y, x + 42, wave_y + 6, fill="#e7fbff", width=0)
            c.create_rectangle(x + 48, wave_y + 18, x + 82, wave_y + 24, fill="#d0f6ff", width=0)

        palm_x = 72
        palm_y = int(HEIGHT * 0.68)
        trunk = "#80502a"
        leaf = "#1d9a54"
        leaf_dark = "#0e723e"
        c.create_rectangle(palm_x, palm_y - 72, palm_x + 14, palm_y, fill=trunk, width=0)
        c.create_rectangle(palm_x + 5, palm_y - 92, palm_x + 19, palm_y - 72, fill=trunk, width=0)
        c.create_rectangle(palm_x - 54, palm_y - 104, palm_x + 10, palm_y - 88, fill=leaf, width=0)
        c.create_rectangle(palm_x + 8, palm_y - 112, palm_x + 76, palm_y - 96, fill=leaf, width=0)
        c.create_rectangle(palm_x - 20, palm_y - 132, palm_x + 34, palm_y - 116, fill=leaf_dark, width=0)
        c.create_rectangle(palm_x + 6, palm_y - 90, palm_x + 58, palm_y - 76, fill=leaf_dark, width=0)

    def _draw_cloud_band(self) -> None:
        for layer in range(2):
            y = HEIGHT - 92 + layer * 26
            speed = self.cloud_offset * (0.8 + layer * 0.35)
            for i in range(8):
                x = (i * 190 - int(speed)) % (WIDTH + 220) - 160
                self._pixel_cloud(x, y, 5 + layer)

    def _pixel_cloud(self, x: int, y: int, block: int) -> None:
        if self.light_mode == "night":
            color = "#d3e1ff"
            shade = "#637db7"
        else:
            color = "#ffffff"
            shade = "#bfe6ff"
        pixels = [
            (3, 2, 4, 2, color),
            (1, 3, 8, 2, color),
            (0, 5, 12, 3, color),
            (2, 7, 8, 2, shade),
            (8, 4, 4, 2, color),
            (10, 6, 5, 2, color),
        ]
        for px, py, pw, ph, fill in pixels:
            self.canvas.create_rectangle(
                x + px * block,
                y + py * block,
                x + (px + pw) * block,
                y + (py + ph) * block,
                fill=fill,
                width=0,
            )

    def _rect(self, x: int, y: int, w: int, h: int, color: str, scale: int = SPRITE_SCALE) -> None:
        self.canvas.create_rectangle(
            x,
            y,
            x + w * scale,
            y + h * scale,
            fill=color,
            outline=color,
        )

    def _item_rect(self, x: int, y: int, px: int, py: int, w: int, h: int, color: str, scale: int = 4) -> None:
        self.canvas.create_rectangle(
            x + px * scale,
            y + py * scale,
            x + (px + w) * scale,
            y + (py + h) * scale,
            fill=color,
            outline=color,
        )

    def _draw_breakfast_item(self, x: int, y: int, frame: int) -> None:
        bob = int(math.sin(frame * 0.18) * 5)
        y += bob
        s = 4
        black = "#08090c"
        dark = "#17191f"
        rim = "#343842"
        pan = "#22262f"
        shine = "#606674"
        egg = "#fff7df"
        yolk = "#ffd42f"
        bacon = "#bd4f43"
        bacon_light = "#e48268"
        bacon_dark = "#7f302d"

        self._item_rect(x, y, 0, 13, 17, 3, black, s)
        self._item_rect(x, y, 3, 12, 13, 2, dark, s)
        self._item_rect(x, y, 24, 4, 8, 12, black, s)
        self._item_rect(x, y, 14, 2, 15, 15, black, s)
        self._item_rect(x, y, 15, 3, 13, 13, rim, s)
        self._item_rect(x, y, 16, 4, 11, 11, pan, s)
        self._item_rect(x, y, 18, 5, 7, 2, dark, s)
        self._item_rect(x, y, 18, 7, 6, 2, bacon, s)
        self._item_rect(x, y, 19, 6, 6, 1, bacon_light, s)
        self._item_rect(x, y, 20, 9, 6, 2, bacon_dark, s)
        self._item_rect(x, y, 22, 6, 3, 3, egg, s)
        self._item_rect(x, y, 23, 7, 2, 2, yolk, s)
        self._item_rect(x, y, 17, 10, 4, 3, egg, s)
        self._item_rect(x, y, 18, 11, 2, 2, yolk, s)
        self._item_rect(x, y, 26, 8, 3, 3, egg, s)
        self._item_rect(x, y, 26, 9, 2, 2, yolk, s)
        self._item_rect(x, y, 17, 4, 8, 1, shine, s)
        self.canvas.create_text(
            x + 63,
            y - 12,
            fill="#fff7b0",
            font=("Consolas", 12, "bold"),
            text="B",
        )

    def _draw_riders(self, cx: int, cy: int, frame: int) -> None:
        s = SPRITE_SCALE
        bob = int(math.sin(frame * 0.16) * 3)
        x = cx - 34 * s
        y = cy - 31 * s + bob

        black = "#0b1424"
        red = "#d73b2d"
        red_dark = "#871c18"
        yellow = "#ffd94d"
        skin = "#f0b37b"
        skin_dark = "#b96f4a"
        teal = "#315f5b"
        teal_dark = "#173f3d"
        white = "#e7f6ff"
        navy = "#18233c"
        boot = "#734622"
        hair_brown = "#7b3f20"
        hair_blond = "#ffd235"
        # Cape and wing-like trailing shape.
        self._rect(x + 1 * s, y + 6 * s, 18, 3, black)
        self._rect(x + 3 * s, y + 8 * s, 25, 4, red)
        self._rect(x + 8 * s, y + 12 * s, 24, 4, red)
        self._rect(x + 10 * s, y + 16 * s, 21, 4, red_dark)
        self._rect(x + 5 * s, y + 7 * s, 6, 3, yellow)
        self._rect(x + 5 * s, y + 19 * s, 18, 2, black)
        self._rect(x + 9 * s, y + 21 * s, 18, 2, red_dark)

        # Rear rider dress/body.
        self._rect(x + 31 * s, y + 12 * s, 10, 12, black)
        self._rect(x + 30 * s, y + 13 * s, 12, 18, teal)
        self._rect(x + 32 * s, y + 25 * s, 14, 10, teal_dark)
        self._rect(x + 35 * s, y + 8 * s, 5, 5, hair_brown)
        self._rect(x + 36 * s, y + 9 * s, 4, 5, skin)
        self._rect(x + 42 * s, y + 12 * s, 3, 7, skin)
        self._rect(x + 32 * s, y + 6 * s, 3, 8, skin)
        self._rect(x + 31 * s, y + 5 * s, 2, 6, black)
        self._rect(x + 37 * s, y + 36 * s, 4, 12, black)
        self._rect(x + 35 * s, y + 47 * s, 4, 5, boot)
        self._rect(x + 44 * s, y + 35 * s, 4, 13, black)
        self._rect(x + 47 * s, y + 47 * s, 4, 4, boot)

        # Front rider.
        self._rect(x + 47 * s, y + 9 * s, 8, 8, hair_blond)
        self._rect(x + 48 * s, y + 12 * s, 6, 6, skin)
        self._rect(x + 47 * s, y + 18 * s, 7, 12, white)
        self._rect(x + 52 * s, y + 18 * s, 6, 10, red_dark)
        self._rect(x + 51 * s, y + 30 * s, 4, 16, navy)
        self._rect(x + 56 * s, y + 30 * s, 3, 15, navy)
        self._rect(x + 58 * s, y + 43 * s, 5, 3, boot)
        self._rect(x + 43 * s, y + 17 * s, 7, 3, skin)
        self._rect(x + 55 * s, y + 17 * s, 6, 3, skin)
        self._rect(x + 60 * s, y + 16 * s, 3, 5, skin_dark)

        # Pixel outline accents.
        self._rect(x + 28 * s, y + 12 * s, 2, 18, black)
        self._rect(x + 42 * s, y + 11 * s, 2, 22, black)
        self._rect(x + 46 * s, y + 8 * s, 2, 10, black)
        self._rect(x + 55 * s, y + 10 * s, 2, 20, black)
        self._rect(x + 38 * s, y + 17 * s, 1, 1, "#000000")
        self._rect(x + 52 * s, y + 15 * s, 1, 1, "#000000")

    def _draw_flying_castle(self, cx: int, cy: int, frame: int) -> None:
        s = 4
        bob = int(math.sin(frame * 0.13 + 1.1) * 4)
        x = cx - 25 * s
        y = cy - 29 * s + bob

        black = "#071018"
        outline = "#1b2531"
        stone = "#707d87"
        stone_dark = "#46515b"
        stone_light = "#9aa7ad"
        copper = "#9b6042"
        copper_dark = "#5d3528"
        copper_light = "#c48761"
        teal = "#43c6d8"
        smoke = "#2e363b"
        smoke_light = "#586269"

        self.canvas.create_polygon(
            x + 1 * s,
            y + 33 * s,
            x + 13 * s,
            y + 27 * s,
            x + 14 * s,
            y + 41 * s,
            fill=outline,
            outline=outline,
        )
        self.canvas.create_polygon(
            x + 40 * s,
            y + 31 * s,
            x + 56 * s,
            y + 22 * s,
            x + 48 * s,
            y + 41 * s,
            fill=outline,
            outline=outline,
        )
        self.canvas.create_polygon(
            x + 3 * s,
            y + 31 * s,
            x + 12 * s,
            y + 29 * s,
            x + 12 * s,
            y + 38 * s,
            fill=teal,
            outline=teal,
        )
        self.canvas.create_polygon(
            x + 42 * s,
            y + 31 * s,
            x + 52 * s,
            y + 25 * s,
            x + 47 * s,
            y + 37 * s,
            fill=teal,
            outline=teal,
        )

        # Main moving-castle body.
        self._rect(x + 13 * s, y + 17 * s, 31, 25, black, s)
        self._rect(x + 15 * s, y + 18 * s, 27, 22, copper_dark, s)
        self._rect(x + 17 * s, y + 17 * s, 22, 7, stone, s)
        self._rect(x + 13 * s, y + 22 * s, 31, 7, stone_dark, s)
        self._rect(x + 18 * s, y + 30 * s, 18, 11, copper, s)
        self._rect(x + 21 * s, y + 33 * s, 6, 4, black, s)
        self._rect(x + 30 * s, y + 32 * s, 3, 5, outline, s)
        self._rect(x + 18 * s, y + 40 * s, 21, 3, black, s)
        self._rect(x + 21 * s, y + 23 * s, 4, 2, black, s)
        self._rect(x + 29 * s, y + 22 * s, 4, 2, black, s)
        self._rect(x + 37 * s, y + 24 * s, 3, 2, black, s)

        # Layered stone cap and towers.
        self._rect(x + 16 * s, y + 11 * s, 24, 8, black, s)
        self._rect(x + 17 * s, y + 10 * s, 22, 7, stone, s)
        self._rect(x + 20 * s, y + 8 * s, 17, 4, stone_light, s)
        self._rect(x + 22 * s, y + 7 * s, 5, 3, stone_dark, s)
        self._rect(x + 31 * s, y + 7 * s, 5, 3, stone_dark, s)
        self._rect(x + 12 * s, y + 13 * s, 6, 10, black, s)
        self._rect(x + 13 * s, y + 12 * s, 4, 9, stone, s)
        self._rect(x + 39 * s, y + 12 * s, 6, 11, black, s)
        self._rect(x + 40 * s, y + 11 * s, 4, 10, stone_dark, s)
        self._rect(x + 45 * s, y + 4 * s, 5, 18, black, s)
        self._rect(x + 46 * s, y + 5 * s, 3, 16, copper_dark, s)
        self._rect(x + 47 * s, y + 6 * s, 1, 11, stone, s)

        # Eyes, teeth, legs, and little mechanical details.
        self._rect(x + 18 * s, y + 25 * s, 3, 2, black, s)
        self._rect(x + 29 * s, y + 25 * s, 3, 2, black, s)
        self._rect(x + 21 * s, y + 38 * s, 2, 2, stone_light, s)
        self._rect(x + 25 * s, y + 38 * s, 2, 2, stone_light, s)
        self._rect(x + 29 * s, y + 38 * s, 2, 2, stone_light, s)
        self._rect(x + 12 * s, y + 43 * s, 4, 6, black, s)
        self._rect(x + 37 * s, y + 42 * s, 5, 7, black, s)
        self._rect(x + 16 * s, y + 45 * s, 3, 3, copper_light, s)
        self._rect(x + 34 * s, y + 45 * s, 3, 3, copper_light, s)
        self._rect(x + 7 * s, y + 27 * s, 7, 2, stone_light, s)
        self._rect(x + 42 * s, y + 27 * s, 6, 2, stone_light, s)

        # Smoke puffs above the pipe.
        puff_shift = (frame // 8) % 3
        self._rect(x + (45 + puff_shift) * s, y + 0 * s, 5, 4, smoke, s)
        self._rect(x + (50 - puff_shift) * s, y + 2 * s, 7, 5, smoke_light, s)
        self._rect(x + 42 * s, y + 5 * s, 5, 4, smoke, s)
        self._rect(x + 48 * s, y + 8 * s, 6, 4, smoke, s)

    def _draw_hud(self) -> None:
        c = self.canvas
        bar_x = 28
        bar_y = 28
        bar_w = 230
        bar_h = 14
        ratio = self._pot_ratio(1)
        ratio2 = self._pot_ratio(2)
        pot_min = int(self.pot_min) if self.pot_min <= self.pot_max else 0
        pot_max = int(self.pot_max) if self.pot_min <= self.pot_max else 4095
        pot2_min = int(self.pot2_min) if self.pot2_min <= self.pot2_max else 0
        pot2_max = int(self.pot2_max) if self.pot2_min <= self.pot2_max else 4095
        background_mode = "summer" if self.season_mode == "summer" else self.light_mode
        bar2_y = bar_y + 22
        c.create_rectangle(bar_x - 4, bar_y - 4, bar_x + bar_w + 4, bar2_y + bar_h + 4, fill="#12213f", width=0)
        c.create_rectangle(bar_x, bar_y, bar_x + bar_w, bar_y + bar_h, fill="#244c91", width=0)
        c.create_rectangle(bar_x, bar_y, bar_x + int(bar_w * ratio), bar_y + bar_h, fill="#ffdc4a", width=0)
        c.create_rectangle(bar_x, bar2_y, bar_x + bar_w, bar2_y + bar_h, fill="#244c91", width=0)
        c.create_rectangle(bar_x, bar2_y, bar_x + int(bar_w * ratio2), bar2_y + bar_h, fill="#51e1f2", width=0)
        c.create_text(bar_x + bar_w + 10, bar_y + 7, anchor="w", fill="#ffdc4a", font=("Consolas", 11, "bold"), text="P1")
        c.create_text(bar_x + bar_w + 10, bar2_y + 7, anchor="w", fill="#51e1f2", font=("Consolas", 11, "bold"), text="P2")
        c.create_text(
            bar_x,
            bar_y + 56,
            anchor="w",
            fill="#ffffff",
            font=("Consolas", 14, "bold"),
            text=(
                f"{self.status}   {background_mode}   "
                f"P1={self.ohm:4d} ohm   P2={self.ohm2:4d} ohm   "
                f"CDS raw={self.cds_raw:4d}   {self.cds_voltage_mv:4d} mV   {self.args.port}"
            ),
        )
        c.create_text(
            bar_x,
            bar_y + 76,
            anchor="w",
            fill="#d8ecff",
            font=("Consolas", 11, "bold"),
            text=(
                f"p1 raw {self.raw:4d} range {pot_min:4d}-{pot_max:4d}   "
                f"p2 raw {self.raw2:4d} range {pot2_min:4d}-{pot2_max:4d}   "
                f"light range {int(self.light_min):4d}-{int(self.light_max):4d}"
            ),
        )
        if self.status == "b-status":
            remaining = max(0.0, self.boost_until - time.monotonic())
            c.create_text(
                bar_x,
                bar_y + 96,
                anchor="w",
                fill="#ffe680",
                font=("Consolas", 13, "bold"),
                text=f"speed up {remaining:0.1f}s",
            )
        if not self.args.demo and time.monotonic() - self.last_reading_at > 3.0:
            c.create_text(
                WIDTH - 28,
                34,
                anchor="e",
                fill="#fff4b8",
                font=("Consolas", 13, "bold"),
                text="waiting for UART",
            )


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Potentiometer-controlled 8-bit flying game.")
    parser.add_argument("--port", default="COM5", help="ST-LINK virtual COM port.")
    parser.add_argument("--baud", type=int, default=115200, help="UART baud rate.")
    parser.add_argument("--max-ohm", type=int, default=5000, help="Top of potentiometer range.")
    parser.add_argument("--pot-auto-span", type=int, default=120, help="Minimum observed ADC span for auto movement calibration.")
    parser.add_argument("--auto-pot", action="store_true", default=True, help="Auto-calibrate vertical movement from observed potentiometer range.")
    parser.add_argument("--fixed-pot", dest="auto_pot", action="store_false", help="Use the full 0-4095 ADC range for vertical movement.")
    parser.add_argument("--invert-pot", action="store_true", help="Reverse potentiometer direction for vertical movement.")
    parser.add_argument("--invert-pot2", action="store_true", help="Reverse player 2 potentiometer direction for vertical movement.")
    parser.add_argument("--light-threshold", type=int, default=1900, help="ADC raw threshold for day/night.")
    parser.add_argument("--light-hysteresis", type=int, default=80, help="ADC raw deadband around light threshold.")
    parser.add_argument("--light-auto-span", type=int, default=120, help="Minimum observed ADC span for auto day/night calibration.")
    parser.add_argument("--auto-light", action="store_true", default=True, help="Auto-calibrate day/night threshold from observed CDS range.")
    parser.add_argument("--fixed-light", dest="auto_light", action="store_false", help="Use the fixed --light-threshold value.")
    parser.add_argument(
        "--invert-light",
        dest="invert_light",
        action="store_true",
        default=False,
        help="Treat lower ADC raw values as brighter.",
    )
    parser.add_argument(
        "--normal-light",
        dest="invert_light",
        action="store_false",
        help="Treat higher ADC raw values as brighter. This is the default.",
    )
    parser.add_argument("--demo", action="store_true", help="Use simulated potentiometer data.")
    parser.add_argument("--start-open", action="store_true", help="Show the game window immediately.")
    parser.add_argument("--pc-music", action="store_true", help="Play PC-side chiptune music.")
    parser.add_argument("--no-music", action="store_true", help="Disable PC-side chiptune music.")
    return parser.parse_args()


def main() -> int:
    game = FlyingGame(parse_args())
    game.run()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
