"""Serial monitor for the ESP32-C3 plugged into the Android phone. Runs on the phone, in Termux.

Android gives no /dev/ttyACM* without root, so the board's native USB CDC port is read through
termux-usb and pyusb (helpers from espbridge, installed with nrflash).

    python serial_monitor.py            # monitor; reconnects when the board resets
    python serial_monitor.py --once     # stop at the first disconnect

From the Mac:  ssh -t -p 8022 192.168.1.35 python nrflash/serial_monitor.py

Read-only: output from the board is shown, nothing is sent to it. Ctrl-C quits.
The USB port is busy while the monitor runs: stop it before flashing.
"""
import json, os, subprocess, sys, time

DISCONNECTED = 3  # exit code: the board went away (reset, brownout, unplugged)


def say(msg):
    # termux-usb holds the child's stdout until it exits; stderr is passed through live
    print(msg, file=sys.stderr, flush=True)


def launcher(once):
    """Find the board and hand its USB fd to a copy of this script, again after every reset."""
    me = os.path.abspath(__file__)
    waiting = False
    while True:
        try:
            devices = json.loads(subprocess.run(["termux-usb", "-l"], capture_output=True, text=True).stdout or "[]")
        except json.JSONDecodeError:
            devices = []
        if not devices:
            if once:
                sys.exit("No USB device. Is the ESP32 plugged into the phone?")
            if not waiting:
                say("[monitor] waiting for the board...")
                waiting = True
            time.sleep(1)
            continue
        waiting = False
        rc = subprocess.run(["termux-usb", "-r", "-e", f"{sys.executable} {me} --fd", devices[0]]).returncode
        if rc != DISCONNECTED or once:
            sys.exit(rc)
        time.sleep(0.5)


def monitor(fd):
    # Termux's libusb skips scanning /dev/bus/usb (which Android forbids) only when TERMUX_USB_FD
    # is set; termux-usb -e passes the fd as an argument instead, so set it before pyusb loads libusb.
    os.environ["TERMUX_USB_FD"] = str(fd)
    import usb.core
    from espbridge import usb_device as ud

    dev = ud.wrap_fd(fd)
    ep_in, ep_out, data_intf = ud.get_cdc_endpoints(dev)
    ud.claim_device(dev, data_intf, fd_wrapped=True)
    if ud.is_native_cdc(dev):
        # DTR on, RTS off: opens the port without resetting the chip
        ud.open_native_cdc_port(dev, ud.find_cdc_control_interface(dev, data_intf))
    ud.reset_endpoint_toggles(dev, ep_in, ep_out)
    say(f"[monitor] connected: {ud.describe_device(dev)}  (Ctrl-C to quit)")

    out = sys.stderr.buffer  # see say()
    while True:
        try:
            data = dev.read(ep_in, 1024, timeout=200)
        except usb.core.USBTimeoutError:
            continue
        except usb.core.USBError as e:
            say(f"\n[monitor] board disconnected ({e.strerror or e})")
            sys.exit(DISCONNECTED)
        out.write(bytes(data))
        out.flush()


if __name__ == "__main__":
    try:
        if "--fd" in sys.argv:
            monitor(int(sys.argv[-1]))  # termux-usb -e passes the fd as the last argument
        else:
            launcher("--once" in sys.argv)
    except KeyboardInterrupt:
        sys.exit(130)
