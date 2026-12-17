"""pendant_shell: minimal, robust client for the Limitless Pendant Zephyr shell (USB CDC-ACM).

Stock fw 1.1.5 prompt is 'uart:~$ ' wrapped in ANSI colour codes. Async log lines
('uart:~$ [hh:mm:ss] <inf> ...') can interleave with command output; parsers here
anchor on the command echo so logs are tolerated.
"""
from __future__ import annotations
import fcntl
import os
import re
import time

import serial  # pyserial

DEFAULT_PORT = '/dev/cu.usbmodem101'
ANSI = re.compile(r'\x1b\[[0-9;]*[A-Za-z]')
PROMPT_END = b'uart:~$ \x1b[m'
# devmem echo .. 'Read value 0x..'; '(?:(?!devmem ).)*?' skips any interleaved log lines
DEVMEM_RE = re.compile(rb'devmem (0x[0-9a-fA-F]+)\r\n(?:(?!devmem ).)*?Read value (0x[0-9a-fA-F]+)', re.S)


class ShellError(RuntimeError):
    pass


class PendantShell:
    def __init__(self, port: str = DEFAULT_PORT, timeout: float = 0.02):
        self.port = port
        self.timeout = timeout
        # One client at a time: a second opener corrupts a running dump.
        self._lockf = open('/tmp/pendant-shell-%s.lock' % os.path.basename(port), 'w')
        try:
            fcntl.flock(self._lockf, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise ShellError('%s is in use by another pendant tool (e.g. dump_flash.py); try later' % port)
        self.ser = None
        self.reopen()

    def reopen(self, tries: int = 10):
        if self.ser is not None:
            try:
                self.ser.close()
            except Exception:
                pass
        for i in range(tries):
            try:
                self.ser = serial.Serial(self.port, 115200, timeout=self.timeout)
                self.ser.write(b'\r\n')
                self.drain(0.4)
                return
            except (serial.SerialException, OSError):
                time.sleep(1 + i)
        raise ShellError('cannot open %s' % self.port)

    def close(self):
        self.ser.close()
        self._lockf.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def drain(self, secs: float = 0.2) -> bytes:
        end = time.time() + secs
        buf = b''
        while time.time() < end:
            buf += self.ser.read(65536)
        return buf

    def raw(self, line: str, wait: float = 8.0) -> bytes:
        """Send one command line, return raw bytes up to the next prompt."""
        self.drain(0.03)
        self.ser.write((line + '\r\n').encode())
        self.ser.flush()
        buf = b''
        deadline = time.time() + wait
        while time.time() < deadline:
            buf += self.ser.read(65536)
            if buf.endswith(PROMPT_END) or buf.rstrip().endswith(b'uart:~$'):
                break
        return buf

    def cmd(self, line: str, wait: float = 8.0) -> str:
        """Run a command; return its cleaned text output (echo and prompt removed)."""
        text = ANSI.sub('', self.raw(line, wait).decode('utf-8', 'replace')).replace('\r', '')
        lines = text.split('\n')
        if lines and lines[0].strip().endswith(line.strip()):
            lines = lines[1:]
        while lines and lines[-1].strip() in ('', 'uart:~$'):
            lines.pop()
        return '\n'.join(lines)

    # ---- memory reads -------------------------------------------------
    def read32(self, addr: int) -> int:
        out = self.raw('devmem 0x%x' % addr)
        m = DEVMEM_RE.search(out)
        if not m or int(m.group(1), 16) != addr:
            raise ShellError('devmem read failed at 0x%x: %r' % (addr, out[:200]))
        return int(m.group(2), 16)

    RX_BUDGET = 96  # bytes of queued command text; stock shell_uart RX ring overflows ~128 B

    def read_words(self, addrs: list[int], batch: int = 8, wait: float = 3.0) -> dict[int, int]:
        """Pipelined word reads. Batches are capped by count AND by RX_BUDGET bytes, because
        the stock shell's RX ring buffer drops input ('RX ring buffer full') beyond ~128 B."""
        got: dict[int, int] = {}
        i = 0
        while i < len(addrs):
            chunk = []
            used = 0
            while i < len(addrs) and len(chunk) < batch:
                n = len(b'devmem 0x%x\r\n' % addrs[i])
                if chunk and used + n > self.RX_BUDGET:
                    break
                chunk.append(addrs[i]); used += n; i += 1
            self.drain(0.0)
            self.ser.write(b''.join(b'devmem 0x%x\r\n' % a for a in chunk))
            self.ser.flush()
            buf = b''
            deadline = time.time() + wait
            want = set(chunk)
            while time.time() < deadline:
                buf += self.ser.read(65536)
                found = {int(a, 16) for a, _ in DEVMEM_RE.findall(buf)}
                if want <= found and buf.endswith(PROMPT_END):
                    break
            for a, v in DEVMEM_RE.findall(buf):
                a = int(a, 16)
                if a in want:
                    got[a] = int(v, 16)
        return got

    def read_block(self, start: int, size: int, batch: int = 8, retries: int = 5) -> bytes:
        """Read [start, start+size) as little-endian words, retrying any missed words."""
        assert start % 4 == 0 and size % 4 == 0
        addrs = list(range(start, start + size, 4))
        try:
            got = self.read_words(addrs, batch)
        except (serial.SerialException, OSError):
            self.reopen()
            got = {}
        for _ in range(retries):
            missing = [a for a in addrs if a not in got]
            if not missing:
                break
            time.sleep(0.2)
            self.drain(0.3)
            try:
                got.update(self.read_words(missing, batch))
            except (serial.SerialException, OSError):
                self.reopen()
        missing = [a for a in addrs if a not in got]
        if missing:
            raise ShellError('%d words unreadable, first 0x%x' % (len(missing), missing[0]))
        return b''.join(got[a].to_bytes(4, 'little') for a in addrs)
