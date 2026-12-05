#!/usr/bin/env python3
"""Independent client/server processes with bounded timeouts."""

import argparse
import os
import pty
import select
import subprocess
import tty
from pathlib import Path


def ready(proc: subprocess.Popen) -> str:
    if proc.stdout is None or not select.select([proc.stdout], [], [], 10)[0]:
        raise RuntimeError("server readiness timeout")
    line = proc.stdout.readline().strip()
    if not line.startswith("READY "):
        raise RuntimeError(f"server not ready: {line}")
    return line.split(maxsplit=1)[1]


def run_tcp(server: Path, client: Path) -> None:
    with subprocess.Popen([str(server), "tcp"], stdout=subprocess.PIPE,
                          text=True) as proc:
        try:
            port = ready(proc)
            subprocess.run([str(client), "tcp", port], check=True, timeout=30)
            output, _ = proc.communicate(timeout=10)
            print(output, end="")
            if proc.returncode != 0 or "TCP_SERVER_DONE writes=2" not in output:
                raise RuntimeError("TCP server count/status mismatch")
        finally:
            if proc.poll() is None:
                proc.kill()
    print("INTEROP_TCP_PASS")


def run_rtu(server: Path, client: Path) -> None:
    # Linux master/slave PTY pair: master opened via inherited descriptor.
    master, slave = pty.openpty()
    tty.setraw(slave)
    path = os.ttyname(slave)
    try:
        # /proc/self/fd/N cannot reopen a PTY master: it would allocate a new PTY.
        # Pass the original open descriptor to the child instead.
        with subprocess.Popen([str(server), "rtu-fd", str(master)],
                              pass_fds=(master,), stdout=subprocess.PIPE,
                              text=True) as proc:
            try:
                ready(proc)
                subprocess.run([str(client), "rtu", path], check=True, timeout=30)
                os.close(slave)
                slave = -1
                output, _ = proc.communicate(timeout=10)
                print(output, end="")
                if proc.returncode != 0 or "RTU_SERVER_DONE writes=2" not in output:
                    raise RuntimeError("RTU server count/status mismatch")
            finally:
                if proc.poll() is None:
                    proc.kill()
    finally:
        os.close(master)
        if slave >= 0:
            os.close(slave)
    print("INTEROP_RTU_PTY_PASS")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("server", type=Path)
    parser.add_argument("client", type=Path)
    args = parser.parse_args()
    run_tcp(args.server.resolve(), args.client.resolve())
    run_rtu(args.server.resolve(), args.client.resolve())


if __name__ == "__main__":
    main()
