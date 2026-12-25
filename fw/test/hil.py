#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The firmware on a real probe with a real target: python3 hil.py --serial XXXX --uart PORT --control PORT --target stm32wlx

Needs OpenOCD, nothing else outside Python. The target's flash is only read. Its core is stopped for a moment, and
a part of its RAM is written over and put back. The UART is tested inside the probe's chip (++loop): no wire is needed.
"""
import argparse, fcntl, os, random, select, struct, subprocess, sys, tempfile, termios, threading, time

ap = argparse.ArgumentParser()
ap.add_argument('--serial', required=True)
ap.add_argument('--uart', required=True)
ap.add_argument('--control', required=True)
ap.add_argument('--target', required=True, help="OpenOCD's target file without .cfg")
ap.add_argument('--flash', default='0x08000000:0x40000')
ap.add_argument('--ram', default='0x20001000:0x4000')
ap.add_argument('--khz', default='1000,4000,8000,16000')
ap.add_argument('--rounds', type=int, default=20, help='connections in a row')
a = ap.parse_args()
bad = 0


def report(ok, text):
    global bad
    bad += not ok
    print(('ok    ' if ok else 'WRONG ') + text, flush=True)


class Port:
    def __init__(self, path, baud=115200):
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        fcntl.ioctl(self.fd, termios.TIOCEXCL)      # a program that opens every new port would take some of the bytes
        t = termios.tcgetattr(self.fd)
        t[0] = t[1] = t[3] = 0
        t[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        t[4] = t[5] = termios.B115200
        termios.tcsetattr(self.fd, termios.TCSANOW, t)
        if baud != 115200:
            if sys.platform == 'darwin':
                fcntl.ioctl(self.fd, 0x80085402, struct.pack('Q', baud))        # IOSSIOSPEED
            else:
                t[4] = t[5] = getattr(termios, 'B%d' % baud)
                termios.tcsetattr(self.fd, termios.TCSANOW, t)

    def read(self, seconds, until=None):
        got, end = b'', time.time() + seconds
        while time.time() < end and not (until and until(got)):
            if select.select([self.fd], [], [], 0.02)[0]:
                try: got += os.read(self.fd, 4096)
                except BlockingIOError: pass
        return got

    def write(self, data):
        while data:
            select.select([], [self.fd], [], 1)
            try: data = data[os.write(self.fd, data[:1024]):]
            except BlockingIOError: pass

    def ask(self, line, seconds=1.0, last=b'\n'):
        self.write(line.encode() + b'\n')
        return self.read(seconds, lambda g: g.endswith(last)).decode()

    def close(self): os.close(self.fd)


def openocd(khz, *commands):
    r = subprocess.run(['openocd', '-c', 'gdb_port disabled; tcl_port disabled; telnet_port disabled',
                        '-c', 'adapter driver cmsis-dap; adapter serial %s; transport select swd' % a.serial,
                        '-f', 'target/%s.cfg' % a.target, '-c', 'adapter speed %s; init' % khz,
                        *sum((['-c', c] for c in commands), []), '-c', 'shutdown'], capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def rate(size, seconds): return '%.0f kB/s' % (size / 1000 / seconds)


tmp = tempfile.mkdtemp()
path = lambda n: os.path.join(tmp, n)
data = lambda n: open(path(n), 'rb').read()
flash, flash_n = (int(x, 0) for x in a.flash.split(':'))
ram, ram_n = (int(x, 0) for x in a.ram.split(':'))

c = Port(a.control)
c.read(0.2)
print(c.ask('++id'), c.ask('++ver'), c.ask('++state', 0.4, b'\0'), sep='', end='')
report('unknown' in c.ask('++nonsense'), 'an unknown command is refused')

first = None
for khz in a.khz.split(','):
    t = time.time()
    code, out = openocd(khz, 'set t0 [clock milliseconds]; dump_image %s %d %d; echo "took [expr {[clock milliseconds] - $t0}]"' % (path('f'), flash, flash_n))
    took = [l.split()[1] for l in out.splitlines() if l.startswith('took')]
    if code or not took: report(False, 'flash read at %s kHz:\n%s' % (khz, out[-600:])); continue
    d = data('f')
    first = first or d
    report(d == first, 'flash read at %s kHz, %d bytes, %s' % (khz, len(d), rate(len(d), int(took[0]) / 1000)))

pattern = random.randbytes(ram_n)
open(path('p'), 'wb').write(pattern)
for khz in a.khz.split(','):
    code, out = openocd(khz, 'halt', 'dump_image %s %d %d' % (path('keep'), ram, ram_n),
                        'set t0 [clock milliseconds]; load_image %s %d bin; echo "took [expr {[clock milliseconds] - $t0}]"' % (path('p'), ram),
                        'dump_image %s %d %d' % (path('back'), ram, ram_n), 'load_image %s %d bin' % (path('keep'), ram),
                        'dump_image %s %d %d' % (path('kept'), ram, ram_n), 'resume')
    took = [l.split()[1] for l in out.splitlines() if l.startswith('took')]
    report(not code and bool(took) and data('back') == pattern and data('kept') == data('keep'),
           'RAM written, read and put back at %s kHz%s' % (khz, ', ' + rate(ram_n, max(1, int(took[0])) / 1000) if took else ':\n' + out[-600:]))

ok = sum(openocd(4000, 'mdw 0xE000ED00')[0] == 0 for _ in range(a.rounds))
report(ok == a.rounds, '%d of %d connections in a row' % (ok, a.rounds))

for baud in (9600, 115200, 921600, 3000000):
    u = Port(a.uart, baud)
    if baud == 9600: report('uart listening' in c.ask('++state', 0.4, b'\0'), 'an opened UART only listens')
    c.ask('++loop 1')
    u.read(0.1)
    sent = random.randbytes(min(60000, baud // 10))
    writer = threading.Thread(target=u.write, args=(sent,))
    # The debugger reads the flash meanwhile
    reader = threading.Thread(target=openocd, args=(8000, 'dump_image %s %d %d' % (path('g'), flash, flash_n)))
    t = time.time(); reader.start(); writer.start()
    got = u.read(6, lambda g: len(g) >= len(sent))
    took = time.time() - t
    writer.join(); reader.join()
    report(got == sent and data('g') == first and 'uart open' in c.ask('++state', 0.4, b'\0'), 'UART at %d baud, %d of %d bytes back while the debugger reads, %s' % (baud, len(got), len(sent), rate(len(got), took)))
    c.ask('++loop 0'); u.close()

c.write(b'++hang\n')
time.sleep(4)
try: c.close()
except OSError: pass
c = Port(a.control)
c.read(0.2)
report('serial ' + a.serial in c.ask('++id'), 'the watchdog brings a hung probe back')
c.close()
print('all right' if not bad else '%d wrong' % bad)
sys.exit(bad != 0)
