"""Developer tool: a virtual Xbox 360 controller (ViGEmBus + vgamepad) that the
game reads like a real one, driven by command lines appended to a file.

Run once in the background:  python -I tools\\pad.py
Then send commands with tools\\pad.ps1, one or more per call, e.g.
  a | b | x | y | lb | rb | start | back | ls | rs | up | down | left | right
  hold <button> <ms>        hold a button
  stick <l|r> <x> <y> <ms>  push a stick (-1..1) for a time
  trigger <lt|rt> <ms>      pull a trigger
  wait <ms>
Commands in one batch run in order; the result file gets "done <n>".
"""
import os
import sys
import time

import vgamepad as vg

BASE = os.path.join(os.environ["LOCALAPPDATA"], "Satisfactory Access")
CMD = os.path.join(BASE, "pad-cmd.txt")
RESULT = os.path.join(BASE, "pad-result.txt")
B = vg.XUSB_BUTTON
BUTTONS = {
    "a": B.XUSB_GAMEPAD_A, "b": B.XUSB_GAMEPAD_B, "x": B.XUSB_GAMEPAD_X, "y": B.XUSB_GAMEPAD_Y,
    "lb": B.XUSB_GAMEPAD_LEFT_SHOULDER, "rb": B.XUSB_GAMEPAD_RIGHT_SHOULDER,
    "start": B.XUSB_GAMEPAD_START, "back": B.XUSB_GAMEPAD_BACK,
    "ls": B.XUSB_GAMEPAD_LEFT_THUMB, "rs": B.XUSB_GAMEPAD_RIGHT_THUMB,
    "up": B.XUSB_GAMEPAD_DPAD_UP, "down": B.XUSB_GAMEPAD_DPAD_DOWN,
    "left": B.XUSB_GAMEPAD_DPAD_LEFT, "right": B.XUSB_GAMEPAD_DPAD_RIGHT,
}

pad = vg.VX360Gamepad()
pad.update()
time.sleep(1.0)


def tap(button, ms=90):
    pad.press_button(button=BUTTONS[button])
    pad.update()
    time.sleep(ms / 1000)
    pad.release_button(button=BUTTONS[button])
    pad.update()
    time.sleep(0.12)


def run(line):
    parts = line.split()
    if not parts:
        return
    cmd = parts[0].lower()
    if cmd in BUTTONS:
        tap(cmd)
    elif cmd == "hold":
        tap(parts[1].lower(), int(parts[2]))
    elif cmd == "stick":
        x, y, ms = float(parts[2]), float(parts[3]), int(parts[4])
        if parts[1].lower() == "l":
            pad.left_joystick_float(x_value_float=x, y_value_float=y)
        else:
            pad.right_joystick_float(x_value_float=x, y_value_float=y)
        pad.update()
        time.sleep(ms / 1000)
        pad.left_joystick_float(x_value_float=0.0, y_value_float=0.0)
        pad.right_joystick_float(x_value_float=0.0, y_value_float=0.0)
        pad.update()
        time.sleep(0.1)
    elif cmd == "trigger":
        ms = int(parts[2])
        if parts[1].lower() == "lt":
            pad.left_trigger_float(value_float=1.0)
        else:
            pad.right_trigger_float(value_float=1.0)
        pad.update()
        time.sleep(ms / 1000)
        pad.left_trigger_float(value_float=0.0)
        pad.right_trigger_float(value_float=0.0)
        pad.update()
        time.sleep(0.1)
    elif cmd == "wait":
        time.sleep(int(parts[1]) / 1000)
    elif cmd == "quit":
        sys.exit(0)


count = 0
print("virtual pad ready", flush=True)
while True:
    if os.path.exists(CMD):
        try:
            with open(CMD, "r", encoding="utf-8-sig") as f:
                text = f.read()
            os.remove(CMD)
        except OSError:
            time.sleep(0.05)
            continue
        for line in text.replace("|", "\n").splitlines():
            run(line.strip())
            count += 1
        with open(RESULT, "w") as f:
            f.write("done %d" % count)
    time.sleep(0.03)
