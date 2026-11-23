"""Tests for the Pico provider.

Run after build.sh. Environment:
  PICO_DATA     the svox-pico oldbinfiles directory (required)
  PROVIDER_DIR  where build.sh wrote provider and provider-host (default: ./dist)
  QEMU_ARM      a command that runs ARM Linux programs, such as qemu-arm.
                When it is unset the ARM parity test is skipped.
"""
from pathlib import Path
import hashlib
import io
import os
import shlex
import signal
import subprocess
import tempfile
import time
import unittest
import wave

BASE = Path(__file__).resolve().parent
PROVIDERS = Path(os.environ.get('PROVIDER_DIR', BASE / 'dist')).resolve()
DATA = Path(os.environ['PICO_DATA']).resolve() if os.environ.get('PICO_DATA') else None
QEMU = shlex.split(os.environ.get('QEMU_ARM', ''))
VOICES = ['en-US', 'en-GB', 'de-DE', 'es-ES', 'fr-FR', 'it-IT']


class ProviderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        assert DATA and DATA.is_dir(), 'Set PICO_DATA to the svox-pico oldbinfiles directory'
        for name in ('provider', 'provider-host'):
            assert (PROVIDERS / name).is_file(), name + ' is missing; run build.sh first'

    def run_provider(self, *args, text=b'Hello. This is the Pico voice test.', arm=False, **extra):
        command = (QEMU if arm else []) + [str(PROVIDERS / ('provider' if arm else 'provider-host')), *map(str, args)]
        return subprocess.run(command, input=text, capture_output=True, timeout=60,
                              env=dict(os.environ, NLS_PICO_DATA=str(DATA), **extra))

    def audio(self, voice='en-US', rate=145, arm=False, **extra):
        result = self.run_provider('synthesize', voice, rate, arm=arm, **extra)
        self.assertEqual(result.returncode, 0, result.stderr)
        with wave.open(io.BytesIO(result.stdout)) as wav:
            self.assertEqual((wav.getnchannels(), wav.getsampwidth(), wav.getframerate()), (1, 2, 16000))
            pcm = wav.readframes(wav.getnframes())
            self.assertTrue(any(pcm))
            self.assertEqual(len(result.stdout), 44 + len(pcm), 'WAV header must include the complete audio')
            return pcm

    def test_real_language_voices_enumerate_and_produce_distinct_audio(self):
        voices = self.run_provider('voices')
        self.assertEqual(voices.returncode, 0, voices.stderr)
        self.assertEqual([row.split('\t')[0] for row in voices.stdout.decode().splitlines()], VOICES)
        hashes = {hashlib.sha256(self.audio(voice)).hexdigest() for voice in VOICES}
        self.assertEqual(len(hashes), 6)

    def test_native_rate_changes_duration(self):
        self.assertGreater(len(self.audio(rate=80)), len(self.audio(rate=450)) * 1.5)

    def test_arm_executable_is_static_hardfloat(self):
        binary = str(PROVIDERS / 'provider')
        self.assertIn('hard-float ABI', subprocess.check_output(['arm-linux-gnueabihf-readelf', '-h', binary], text=True))
        self.assertNotIn('INTERP', subprocess.check_output(['arm-linux-gnueabihf-readelf', '-l', binary], text=True))

    @unittest.skipUnless(QEMU, 'QEMU_ARM is not set')
    def test_arm_audio_matches_host_for_all_languages(self):
        for voice in VOICES:
            self.assertEqual(self.audio(voice), self.audio(voice, arm=True), voice)

    def test_utf8_is_preserved_and_user_markup_cannot_change_engine_commands(self):
        self.audio('fr-FR', text='Bonjour, été français.'.encode())
        self.audio('de-DE', text='Grüße, schöne Straße.'.encode())
        self.assertNotEqual(self.audio('de-DE', text='schon'.encode()), self.audio('de-DE', text='schön'.encode()))
        self.assertEqual(self.audio(text=b"Hello <speed level='20'> friend."),
                         self.audio(text=b"Hello  speed level='20'  friend."))

    def test_invalid_arguments_and_bounded_input_fail_without_audio(self):
        for voice, rate in [('unknown', 145), ('en-US', 79), ('en-US', 451), ('en-US', '1;bad')]:
            result = self.run_provider('synthesize', voice, rate)
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(result.stdout, b'')
        for text in [b'\xff', b'\0', b'\xc0\x80', b'\xed\xa0\x80', b'x' * 4097]:
            result = self.run_provider('synthesize', 'en-US', 145, text=text)
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(result.stdout, b'')
        # Exactly the accepted limit must drain multiple Pico input-buffer loads.
        self.assertGreater(len(self.audio(text=b'hello ' * 680 + b'This is the end.')), len(self.audio()) * 30)

    def test_missing_data_has_an_explicit_diagnostic(self):
        with tempfile.TemporaryDirectory() as directory:
            for arm in [False] + ([True] if QEMU else []):
                result = subprocess.run((QEMU if arm else []) +
                    [str(PROVIDERS / ('provider' if arm else 'provider-host')), 'synthesize', 'en-US', '145'],
                    input=b'Hello.', capture_output=True, timeout=10,
                    env=dict(os.environ, NLS_PICO_DATA=directory))
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(result.stdout, b'')
                self.assertIn(b'en-US_ta.bin', result.stderr)

    def test_sigterm_cancels_without_changing_inherited_process_group(self):
        proc = subprocess.Popen([str(PROVIDERS / 'provider-host'), 'synthesize', 'en-US', '80'],
            stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, start_new_session=True,
            env=dict(os.environ, NLS_PICO_DATA=str(DATA)))
        try:
            proc.stdin.write(b'This is a long cancellation test. ' * 120)
            proc.stdin.close()
            time.sleep(.01)
            os.killpg(proc.pid, signal.SIGTERM)
            self.assertEqual(proc.wait(timeout=2), -signal.SIGTERM)
        finally:
            if proc.poll() is None:
                proc.kill(); proc.wait()
            proc.stderr.close()


if __name__ == '__main__':
    unittest.main()
