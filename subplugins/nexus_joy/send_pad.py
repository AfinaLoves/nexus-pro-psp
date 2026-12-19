"""PC gamepad via UDP or PSPLINK USBHostFS channel 4. pip install pygame, then python send_pad.py PSP_IP|usb"""
import getpass
import hmac
import ipaddress
import os
import socket
import struct
import sys
import time


def packet(key, serial, mask, axes):
    body = struct.pack("<4sII4B", b"NXJ1", serial & 0xFFFFFFFF, mask, *axes)
    return body + hmac.digest(key, body, "sha1")[:12]


def main():
    if len(sys.argv) != 2:
        raise SystemExit("Usage: python send_pad.py PSP_IP|usb")
    usb = sys.argv[1].lower() == "usb"
    target = ("127.0.0.1", 10004) if usb else (str(ipaddress.IPv4Address(sys.argv[1])), 27312)
    secret = getpass.getpass("Session key shown on PSP: ").strip().upper()
    if len(secret) != 16 or any(c not in "0123456789ABCDEF" for c in secret):
        raise SystemExit("Expected 16 hexadecimal digits")
    key = secret.encode("ascii")
    os.environ["SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS"] = "1"
    import pygame
    from pygame._sdl2 import controller
    pygame.display.init()
    controller.init()
    index = next((i for i in range(controller.get_count()) if controller.is_controller(i)), None)
    if index is None:
        raise SystemExit("No SDL game controller. Connect a DualShock or PC controller first.")
    pad = controller.Controller(index)
    # SDL standard button numbers, mapped to PSP masks by physical position.
    mapping = {0:0x4000, 1:0x2000, 2:0x8000, 3:0x1000, 4:1, 6:8,
               9:0x100, 10:0x200, 11:0x10, 12:0x40, 13:0x80, 14:0x20}

    def axis(i):
        v = pad.get_axis(i)
        return 128 if abs(v) < 4000 else (v + 32768) >> 8

    print("Sending to", target, "until Ctrl+C or controller disconnect")
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM if usb else socket.SOCK_DGRAM) as sock:
        sock.settimeout(2)
        if usb:
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        sock.connect(target)
        try:
            while pad.attached():
                pygame.event.pump()
                buttons = sum(mask for i, mask in mapping.items() if pad.get_button(i))
                axes = [axis(i) for i in range(4)]
                sock.sendall(packet(key, time.time_ns() // 1000000, buttons, axes))
                time.sleep(1 / 60)
        except KeyboardInterrupt:
            pass
        finally:
            sock.sendall(packet(key, time.time_ns() // 1000000 + 1, 0, [128] * 4))
            controller.quit()
            pygame.quit()


if __name__ == "__main__":
    main()

