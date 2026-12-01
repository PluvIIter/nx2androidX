"""The touch gamepad's input core (nxnative/dm/android/ov_input.h, ov_swipe.h, ov_touch.h), compiled and run on the host: the source aggregation, turbo and pulses,
the camera swipe, the touch.tsv parser and the zone runtime; and the reader and runtime of the Eden touch app's layouts (ov_eden.h, ov_items_draw.h), docs/TOUCH_GAMEPAD.md.
No device is involved."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
DM = ROOT / 'nxnative/dm'


class OverlayTouchCore(unittest.TestCase):
    def build(self, cc, extra=(), fixture='overlay_touch_fixture.c'):
        d = Path(tempfile.mkdtemp())
        exe = d / 'fixture'
        r = subprocess.run([cc, '-std=c11', '-D_GNU_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror', *extra, f'-I{DM / "android"}', f'-I{DM / "host"}',
                            str(ROOT / 'tests' / fixture), '-lm', '-o', str(exe)], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        return exe

    def test_core(self):
        cc = shutil.which('cc') or shutil.which('clang') or shutil.which('gcc')
        if not cc:
            self.skipTest('a C compiler is needed for the touch core check')
        r = subprocess.run([str(self.build(cc))], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(r.stdout.strip(), 'ok')

    def test_core_with_sanitizers(self):
        cc = shutil.which('clang') or shutil.which('gcc')
        if not cc:
            self.skipTest('a C compiler is needed for the touch core check')
        probe = subprocess.run([cc, '-fsanitize=address,undefined', '-x', 'c', '-', '-o', '/dev/null'], input='int main(void){return 0;}', capture_output=True, text=True)
        if probe.returncode:
            self.skipTest('this compiler has no address / undefined-behaviour sanitizers')
        r = subprocess.run([str(self.build(cc, ('-fsanitize=address,undefined', '-fno-sanitize-recover=undefined')))], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_eden_layouts(self):
        cc = shutil.which('cc') or shutil.which('clang') or shutil.which('gcc')
        if not cc:
            self.skipTest('a C compiler is needed for the Eden layout check')
        r = subprocess.run([str(self.build(cc, fixture='overlay_eden_fixture.c'))], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(r.stdout.strip(), 'ok')

    def test_eden_layouts_with_sanitizers(self):
        cc = shutil.which('clang') or shutil.which('gcc')
        if not cc:
            self.skipTest('a C compiler is needed for the Eden layout check')
        probe = subprocess.run([cc, '-fsanitize=address,undefined', '-x', 'c', '-', '-o', '/dev/null'], input='int main(void){return 0;}', capture_output=True, text=True)
        if probe.returncode:
            self.skipTest('this compiler has no address / undefined-behaviour sanitizers')
        r = subprocess.run([str(self.build(cc, ('-fsanitize=address,undefined', '-fno-sanitize-recover=undefined'), 'overlay_eden_fixture.c'))], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
