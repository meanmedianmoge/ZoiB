"""Black-box CLI contract. Run python3 test/cli.py after make -C src zoib.
No pedal, JACK server or emulator: a regular file records panel MIDI bytes.
"""
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import wave
import zlib


ZOIB = Path(__file__).resolve().parents[1] / 'out/zoib'


class OfflineTests:
    def test_offline_pkg_info(self):
        # A local ZPK v4 fixture; CLI tests do not require a pedal build.
        path = self.device.with_name('local.zpk')
        build = bytes(range(16))
        data = bytearray(struct.pack('<4I16s4I8sI2H', 0x024b505a, 4, 0, 32, build,
                                     0, 2, 1, 0, b'TEST', 3, 1, 1))
        data += struct.pack('<8s4I', b'service', 0xffffffff, 0xffffffff, 0, 0)
        data += struct.pack('<8sHH8sHH', b'EXPORTED', 2, 1, b'NEEDED', 5, 3)
        data += struct.pack('<9I', 1, 0, 24, 2, 24, 8, 1, 24, 0) + bytes(28)
        struct.pack_into('<I', data, 8, len(data))
        checksum = zlib.adler32(data[:32] + data[36:])
        struct.pack_into('<I', data, 32, checksum)
        path.write_bytes(data)
        output = self.cli('pkg', 'info', path).stdout.decode().splitlines()
        self.assertEqual([line.split() for line in output], [
            ['provides', 'EXPORTED', 'v2', '(1', 'slot)'], ['requires', 'NEEDED', 'v5', '(3', 'slots)'],
            ['name', 'TEST'], ['kind', 'service'], ['file', str(len(data)), 'bytes'],
            ['RAM', '32', 'bytes'], ['CRC32', f'{zlib.crc32(data):08x}'],
            ['Adler32', f'{checksum:08x}'], ['resident', build.hex()], ['fixups', '1'], ['hooks', '0']])
        data[-1] ^= 1
        path.write_bytes(data)
        bad = self.cli('pkg', 'info', path, status=5)
        self.assertFalse(bad.stdout)
        self.assertIn(path.name.encode(), bad.stderr)
        self.assertNotIn(bytes(self.device), bad.stderr)

    def test_package_help_and_alias(self):
        index = self.cli('help', '-a').stdout
        self.assertIn(b'pkg info <file>', index)
        self.assertIn(b'pkg load <file>...', index)
        self.assertNotIn(b'usage:', index)
        self.assertNotIn(b'--channel', index)
        self.assertEqual(self.cli('install', '-h').stdout, self.cli('help', 'pkg', 'load').stdout)
        self.assertEqual(self.cli('install', status=2).stderr, self.cli('pkg', 'load', status=2).stderr)
        for args in [('pkg', 'info'), ('pkg', 'info', 'a', 'b'), ('pkg', 'invalid')]:
            self.cli(*args, status=2)
        self.assertFalse(self.device.exists())

    def test_sd_remove_command(self):
        self.assertIn(b'zoib sd rm [options] <name>', self.cli('help', 'sd', 'rm').stdout)
        for args in ((), ('a', 'b'), ('../a',), ('*.ZIR',), ('dir/a.zir',)):
            with self.subTest(args=args):
                p = self.cli('sd', 'rm', *args, status=2)
                self.assertIn(b'usage: zoib', p.stderr)
        self.assertFalse(self.device.exists())

    def test_sequencer_saved_steps(self):
        args = ('patch', 'help', 'sequencer')
        bad = self.cli(*args, '0=31', '1=7', status=2)
        self.assertIn(b'255 saved steps', bad.stderr)
        self.assertIn(b'type 4 ', self.cli(*args, '0=30', '1=7').stdout)
        self.assertFalse(self.device.exists())

    def test_metrics_command(self):
        self.assertIn(b'zoib metrics [options] [<filter>]', self.cli('help', 'metrics').stdout)
        self.cli('metrics', 'sram', 'powf', status=2)
        self.assertFalse(self.device.exists())

    def test_compile_ir(self):
        source = self.device.with_name('impulse.wav')
        output = self.device.with_name('HALL.ZIR')
        with wave.open(str(source), 'wb') as f:
            f.setparams((1, 2, 48000, 0, 'NONE', ''))
            f.writeframes(b'\xff\x7f' + bytes(9598))
        self.cli('ir', 'compile', source, output)
        data = output.read_bytes()
        self.assertEqual(data[:4], b'ZIR1')
        self.assertEqual(int.from_bytes(data[4:8], 'little'), zlib.crc32(data[8:]))
        self.assertEqual(len(data), 16 + 8 * int.from_bytes(data[8:12], 'little'))
        self.assertEqual(data[16:20], data[20:24])
        self.assertNotEqual(data[16:20], bytes(4))
        self.cli('ir', 'compile', source, output, status=1)
        self.assertEqual(output.read_bytes(), data)
        self.cli('ir', 'compile', source, output.with_suffix('.ZNA'), status=2)
        self.assertFalse(self.device.exists())

    def test_compile_nam(self):
        source = self.device.with_name('capture.nam')
        output = self.device.with_name('AMP.ZNA')
        cycle = [1, 3, 7, 17, 41, 101, 239]
        layer = dict(channels=3, bottleneck=3, input_size=1, condition_size=1,
                     groups_input=1, groups_input_mixin=1,
                     head=dict(out_channels=1, kernel_size=16, bias=True),
                     layer1x1=dict(active=True, groups=1), head1x1=dict(active=False),
                     kernel_sizes=[6]*14 + [15, 15] + [6]*7,
                     dilations=cycle*2 + [1, 13] + cycle,
                     activation=[dict(type='LeakyReLU', negative_slope=0.01)]*23,
                     gating_mode=['none']*23)
        model = dict(architecture='WaveNet', sample_rate=48000,
                     config=dict(head=None, layers=[layer]), weights=[0.01]*1871)
        source.write_text(json.dumps(model))
        self.cli('nam', 'compile', source, output)
        data = output.read_bytes()
        self.assertEqual(len(data), 5844)
        self.assertEqual(data[:4], b'ZNA1')
        self.assertEqual(int.from_bytes(data[4:8], 'little'), zlib.crc32(data[8:]))
        explicit = output.with_name('ZERO.ZNA')
        self.cli('nam', 'compile', '--peak-db', '0', source, explicit)
        self.assertEqual(explicit.read_bytes(), data)
        quiet = output.with_name('QUIET.ZNA')
        result = self.cli('nam', 'compile', '--peak-db', '-12', source, quiet)
        self.assertIn(b'-12 dBFS', result.stderr)
        self.assertIn(b'clip', result.stderr)
        tuned = quiet.read_bytes()
        self.assertEqual(len(tuned), len(data))
        self.assertEqual(int.from_bytes(tuned[4:8], 'little'), zlib.crc32(tuned[8:]))
        self.assertNotEqual(tuned[8:], data[8:])
        failed = self.device.with_name('BAD.ZNA')
        for peak in ('1', '-19', 'nan', '-12dB'):
            self.cli('nam', 'compile', '--peak-db', peak, source, failed, status=2)
            self.assertFalse(failed.exists())
        source.write_text('{}')
        self.assertIn(b'48 kHz', self.cli('nam', 'compile', source, failed, status=4).stderr)
        self.assertFalse(failed.exists())
        self.assertFalse(self.device.exists())


class CommandTestCase(unittest.TestCase):
    executable = ZOIB

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.device = Path(tmp.name) / 'midi'

    def cli(self, *args, status=0):
        p = subprocess.run([self.executable, *args], env=dict(os.environ, ZOIB_DEV=str(self.device)),
                           stdin=subprocess.DEVNULL, capture_output=True, timeout=3)
        self.assertEqual(p.returncode, status, (args, p.stdout, p.stderr))
        return p


class Commands(OfflineTests, CommandTestCase):
    def help(self, *args):
        p = self.cli(*args)
        self.assertFalse(p.stderr, args)
        self.assertTrue(p.stdout, args)
        self.assertNotIn(b'\n\n\n', p.stdout, args)
        return p.stdout

    def test_help_paths(self):
        all_commands = self.help('help', '--all')
        self.assertEqual(self.help('--help-all'), all_commands)
        self.assertEqual(self.help('help', '-a'), all_commands)
        paths = {()}
        for line in self.help('manual').splitlines():
            if line.startswith(b'* `zoib '):
                path = tuple(line.decode().split('`')[1].partition(' [options]')[0].split()[1:])
                paths.update((path, path[:1]))
                self.assertIn(b'  ' + b' '.join(word.encode() for word in path) + b' ', all_commands)
        self.assertIn(('panel', 'display'), paths)
        for path in sorted(paths):
            with self.subTest(path=path):
                expected = self.help('help', *path)
                for flag in ('help', '-h', '--help'):
                    self.assertEqual(self.help(*path, flag), expected)
                if len(path) == 2:
                    self.assertEqual(self.help(path[0], 'help', path[1]), expected)
        for group in ('panel', 'midi', 'sd', 'nam', 'ir', 'live'):
            self.assertEqual(self.help(group), self.help(group, '-h'))
        self.assertEqual(self.help('patch', 'help', 'connect'), self.help('help', 'patch', 'connect'))
        self.assertEqual(self.help('patch', 'help', 'oscillator', 'fm-in=on'),
                         self.help('help', 'patch', 'oscillator', 'fm-in=on'))

    def test_error_precedence(self):
        self.assertIn(b'unknown or misplaced option: --all',
                      self.cli('--help-all', '--all', status=2).stderr)
        self.assertEqual(self.cli('--help-all', 'help', 'live', 'list', status=2).stderr,
                         self.help('live', 'list', '-h'))
        self.assertEqual(self.cli('midi', 'list', '3', 'help', status=2).stderr,
                         self.help('midi', 'list', '-h'))

    def test_command_registration(self):
        # A family missing from the root registry would also be missing from
        # both --all and the manual. Compare against an independent inventory.
        source = ZOIB.parents[1] / 'src/host/zoib'
        families = {p.stem[4:] for p in source.glob('cmd_*.c')}
        public = {line.split()[2] for line in self.help('manual').decode().splitlines()
                  if line.startswith('* `zoib ')}
        self.assertEqual(families, public | {'help', 'manual'})

    def test_help_scope(self):
        display = self.help('panel', 'display', '-h')
        for word in (b'--format', b'braille', b'snapshot', b'default', b'y4m', b'stream', b'10 fps'):
            self.assertIn(word, display)
        for verb in ('display', 'state', 'turn', 'stomp', 'bypass'):
            self.assertNotIn(b'keys:', self.help('panel', verb, '-h'))
        for verb in ('press', 'up', 'down'):
            self.assertIn(b'keys:', self.help('panel', verb, '-h'))
        self.assertTrue(self.help('reset', '-h').startswith(b'usage: zoib reset [options]\n'))

    def test_option_layout(self):
        listing = self.help('help', '--all')
        self.assertNotIn(b'Global options:', listing)
        self.assertIn(b'Developer commands:', listing)
        display = self.help('panel', 'display', '-h')
        self.assertEqual(display.splitlines()[0], b'usage: zoib panel display [options]')
        self.assertIn(b'Options:', display)
        self.assertLess(display.index(b'--format'), display.index(b'Global options:'))
        self.assertEqual(display.count(b'--format'), 1)
        live = self.help('help', 'live', 'run')
        self.assertEqual(live.splitlines()[0], b'usage: zoib live run [options] <fid>')
        for output in (display, live, self.help('help')):
            self.assertEqual(output.count(b'Global options:'), 1)
            self.assertEqual(output.count(b'--channel '), 1)
            self.assertIn(b'--help', output)
        self.assertIn(b'Arguments:', live)
        self.assertIn(b'<fid>', live)
        for flag in (b'--backend ', b'--name ', b'--option ', b'--knob '):
            self.assertEqual(live.count(flag), 1)
        self.assertNotIn(b'--format', live)
        self.assertNotIn(b'--backend', display)

    def test_short_options(self):
        self.assertEqual(self.help('panel', 'display', '-f', 'y4m', '-h'),
                         self.help('panel', 'display', '--format=y4m', '--help'))
        self.assertEqual(self.help('live', 'run', '-b', 'jack', '-n', 'test', '-o', '0=1',
                                   '--option=0=2', '2', '-k', '1=2', '--knob=1=3', '-h'),
                         self.help('live', 'run', '-h'))
        for line in ('panel -f y4m display', 'panel display -f', 'panel display -f bogus',
                     'panel display -fy4m', 'panel display -f y4m --format braille',
                     'live run -b jack --backend jack 2', 'live run -k 1=65536 2',
                     'live run -n a --name=b 2', 'panel turn -c 1 --channel 2 3',
                     'sd ls -t 1', 'ping -d a --dev b'):
            with self.subTest(line=line):
                self.assertIn(b'usage: zoib', self.cli(*line.split(), status=2).stderr)
        capture = self.device.with_name('short')
        capture.touch()
        self.cli('-d', capture, 'panel', '-c', '2', 'turn', '-3', '-t', '0.5')
        self.assertEqual(capture.read_bytes(), bytes([0xb1, 63, 61]))

    def test_manual(self):
        manual = self.help('manual')
        listing = self.help('help', '--all')
        self.assertNotIn(b'zoib manual', listing + manual)
        for line in listing.splitlines():
            if line.startswith(b'  ') and not line.startswith(b'   '):
                syntax = line.strip().partition(b'  ')[0]
                self.assertEqual(manual.replace(b' [options]', b'').count(b'* `zoib ' + syntax + b'`'), 1, line)
        shell = self.help('patch', '--help')
        for verb in (b'get [options] <file>', b'put [options] <file>'):
            self.assertIn(verb.split()[0], shell)
            self.assertIn(b'`zoib patch ' + verb + b'`', manual)
        self.assertIn(b'zoib help patch commands', shell)
        self.assertLess(manual.index(b'zoib panel display'), manual.index(b'keys:'))
        self.assertEqual(manual.count(b'keys:'), 1)
        editor = self.help('help', 'patch', 'commands')
        self.assertIn(b'connect SOURCE TARGET', editor)
        for text in (manual, shell, listing):
            self.assertNotIn(b'session commands', text.lower())
            self.assertNotIn(b'--if-revision', text)
            self.assertNotIn(b'connect SOURCE TARGET', text)
            self.assertNotIn(b'audio start', text)
        self.assertIn(b'`-f, --format y4m`: stream, 10 fps', manual)
        self.assertIn(b'`-c, --channel <n>`: Panel MIDI channel, 1..16 (default: 1)', manual)
        self.assertIn(b'`-o, --option <index>=<n>`: Module option (repeatable)', manual)

    def test_manual_guidance(self):
        manual = self.help('manual')
        self.assertNotIn(b'<!-- TODO', manual)
        self.assertIn(b'## GETTING STARTED', manual)
        self.assertIn(b'## EXIT STATUS', manual)
        for command, text in (
                (('reset',), b'unsaved edits'),
                (('panel', 'display'), b'zoib panel display -f y4m | ffplay'),
                (('live', 'run'), b'zoib live run 192 -o 0=1 -k 1=32768'),
                (('patch',), b'grid for get and put')):
            with self.subTest(command=command):
                self.assertIn(text, self.help(*command, '-h'))
                self.assertIn(text, manual)
        self.assertIn(b'grid for get and put', self.help('patch', 'help', 'session'))
        self.assertNotIn(b'grid for writes', self.help('patch', 'help', 'errors'))

    def test_manual_refresh(self):
        page = self.device.with_name('zoib.md')
        tool = ZOIB.parents[1] / 'src/build/manual.py'
        command = [sys.executable, tool, ZOIB, page]
        prefix = b'prologue\n<!-- BEGIN zoib manual -->\n'
        suffix = b'<!-- END zoib manual -->\nepilogue\n'
        page.write_bytes(prefix + b'stale\n' + suffix)
        subprocess.run(command, check=True)
        self.assertEqual(page.read_bytes(), prefix + b'\n' + self.help('manual') + b'\n' + suffix)
        before = page.stat()
        subprocess.run(command, check=True)
        self.assertTrue(os.path.samestat(before, page.stat()))
        for invalid in (prefix, prefix + prefix + suffix, suffix + prefix):
            page.write_bytes(invalid)
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
            self.assertEqual(page.read_bytes(), invalid)

    def test_invalid_is_offline(self):
        for line in ('panel y4m', 'panel display y4m', 'panel display --format',
                     'panel display --format=jpg', 'panel display --format y4m --format=braille',
                     'panel --format braille display', 'panel state --format y4m',
                     'panel display --for y4m', 'panel turn -65', 'panel turn 64',
                     'panel press shift shift', 'panel press push encoder', 'panel down 40',
                     'panel bypass what', 'panel stomp center', 'panel turn -- -h',
                     'ping -vh', 'ping -v --verbose', '--dev nowhere ping --dev nowhere',
                     'ping --tries=0', '--channel 1 panel state --channel=2',
                     'ping --timeout=nan', 'sd ls --timeout 1', 'sd stat toolongname.zna',
                     'sd put some/file longextension.name', 'sd get name', 'midi list what',
                     'help status junk', 'help panel unknown', 'help patch get junk',
                     'nam compile in.nam invalid', 'live list extra', 'live run 2 --knob 1=65536',
                     'live run 2 --na foo', 'live run --backend fake 2', 'live run 2 --name a --name b'):
            with self.subTest(line=line):
                p = self.cli(*line.split(), status=2)
                self.assertFalse(p.stdout)
                self.assertIn(b'usage: zoib', p.stderr)
                self.assertNotIn(bytes(self.device), p.stderr)
                self.assertLessEqual(p.stderr.count(b'error:'), 1)

    def test_operand_contract_before_transport(self):
        for line in ('install', 'patch put', 'patch get a b', 'sd put name x y',
                     'sd put dir/too_long_name', 'sd stat file --timeout .501',
                     'sd get name file --timeout .501', 'sd put f --timeout .501',
                     'panel press', 'panel up 1 2', 'panel down', 'panel stomp left right',
                     'live run -1', 'live run 1 2', 'midi list raw jack', 'nam compile in'):
            with self.subTest(line=line):
                p = self.cli(*line.split(), status=2)
                self.assertIn(b'usage: zoib', p.stderr)
                self.assertNotIn(bytes(self.device), p.stderr)
        for line in ('sd put dir/file.zna', 'sd put dir/too_long_name file.zna',
                     'sd stat name', 'patch', 'patch put file', 'install a b', 'pkg load a b'):
            with self.subTest(line=line):
                p = self.cli(*line.split(), status=1)
                self.assertIn(bytes(self.device), p.stderr)
                self.assertNotIn(b'usage:', p.stderr)

    def test_typed_panel_operands(self):
        for line, expected in [('down shift', [61, 43]), ('up push', [62, 127]),
                               ('stomp middle', [61, 125, 62, 125]),
                               ('bypass toggle', [60, 64]), ('bypass engage', [60, 127]),
                               ('bypass bypass', [60, 0])]:
            with self.subTest(line=line):
                self.device.write_bytes(b'')
                self.cli('panel', *line.split())
                packets = b''.join(bytes([0xb0, cc, value]) for cc, value in zip(expected[::2], expected[1::2]))
                self.assertEqual(self.device.read_bytes(), packets)

    def test_order_and_repeatable_options(self):
        expected = self.help('panel', 'display', '-h')
        self.assertEqual(self.help('panel', '-v', 'display', '--format=y4m', '--dev=here', '-h'), expected)
        self.assertEqual(self.help('live', 'run', '--option=0=1', '2', '--knob', '1=2',
                                   '--option', '0=2', '-v', '--knob=1=3', '--help'),
                         self.help('live', 'run', '-h'))
        capture = self.device.with_name('capture')
        for line in ('-v --channel=2 panel turn -3', 'panel --channel 2 turn -v -3',
                     'panel turn -3 --channel 2 -v', 'panel turn -v --channel=2 -- -3'):
            capture.write_bytes(b'')
            p = self.cli('--dev', capture, *line.split())
            self.assertEqual(capture.read_bytes(), bytes([0xb1, 63, 61]))
            self.assertEqual(p.stderr, b'> b1 3f 3d\n')
            self.assertFalse(p.stdout)
        capture.write_bytes(b'')
        self.cli('panel', 'press', 'shift', '--dev', capture, '3', '--channel', '16')
        self.assertEqual(capture.read_bytes(), bytes([0xbf, 61, 43, 0xbf, 61, 3, 0xbf, 62, 3, 0xbf, 62, 43]))

    def test_diagnostics_and_literals(self):
        for args in (('-v', 'ping'), ('ping', '-v'), ('patch', 'get', '--', '--help'),
                     ('patch', 'get', '--', 'help'), ('panel', 'turn', '--', '-3')):
            p = self.cli(*args, status=1)
            self.assertFalse(p.stdout)
            self.assertEqual(len(p.stderr.splitlines()), 1)
            self.assertIn(bytes(self.device), p.stderr)
        self.device.touch()
        p = self.cli('ping', status=1)
        self.assertEqual(len(p.stderr.splitlines()), 1)
        self.assertIn(b'MIDI read', p.stderr)


if __name__ == '__main__':
    unittest.main()
