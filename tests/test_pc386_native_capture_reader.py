# SPDX-License-Identifier: MIT
"""Exercise the target reader with a fixture shaped like the pc386 DDR slots."""
import mmap
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import time
import unittest
import zlib


SOURCE = Path(__file__).resolve().parents[1] / 'scripts/pc386_native_capture_reader.c'
SLOT_BYTES = 2 * 1024 * 1024
TRAILER = SLOT_BYTES - 64
AUDIO_BASE = 0x605000
AUDIO_HEAD = AUDIO_BASE + 64 * 1024


@unittest.skipUnless(shutil.which('cc'), 'C compiler unavailable')
class TestPc386NativeCaptureReader(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        scratch = tempfile.TemporaryDirectory()
        cls.addClassCleanup(scratch.cleanup)
        cls.reader = Path(scratch.name) / 'reader'
        subprocess.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
                        str(SOURCE), '-o', str(cls.reader)], check=True)

    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.fixture = Path(scratch.name) / 'window'
        self.file = self.fixture.open('w+b')
        self.addCleanup(self.file.close)
        self.file.truncate(3 * SLOT_BYTES)
        self.view = mmap.mmap(self.file.fileno(), 0)
        self.addCleanup(self.view.close)

    def enable_audio(self):
        self.view.resize(AUDIO_HEAD + 4096)

    def publish(self, slot, seq, *, width=2, height=2, magic=b'FVC1', corrupt=False):
        base = slot * SLOT_BYTES
        struct.pack_into('<I', self.view, base + TRAILER, 0)
        self.view[base:base + 8] = b'abcdefgh'
        self.view[base + 3200:base + 3208] = b'ijklmnop'
        crc = zlib.crc32(b'abcdefghijklmnop')
        struct.pack_into('<HHQ4sI', self.view, base + TRAILER + 4,
                         width, height, 61440000 * seq, magic, crc ^ corrupt)
        struct.pack_into('<I', self.view, base + TRAILER, seq)

    def capture(self):
        return subprocess.Popen([self.reader, '--single', '--memory-file', self.fixture],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    def publish_audio(self, seq, *, corrupt=False):
        slot = AUDIO_BASE + ((seq - 1) % 64) * 1024
        pcm = struct.pack('<256h', *range(-128, 128))
        struct.pack_into('<I', self.view, slot, 0)
        self.view[slot + 64:slot + 576] = pcm
        struct.pack_into('<4sQIII', self.view, slot + 4, b'PCM1', seq * 327680,
                         0, 48000, zlib.crc32(pcm) ^ corrupt)
        struct.pack_into('<I', self.view, slot, seq)
        struct.pack_into('<I4s', self.view, AUDIO_HEAD, seq, b'PCM1')

    def test_only_fresh_valid_frame_and_packed_active_rows(self):
        self.publish(0, 100)  # DDR can retain an earlier session's token.
        with self.capture() as child:
            try:
                for seq in range(1, 21):
                    if child.poll() is not None:
                        break
                    self.publish(1, seq * 1000, width=801)
                    self.publish(2, seq * 1000, magic=b'OLD!')
                    self.publish(0, seq + 100)
                    time.sleep(0.01)
                output, error = child.communicate(timeout=3)
            finally:
                if child.poll() is None:
                    child.kill()
                    child.communicate()
        self.assertEqual(child.returncode, 0, error)
        magic, width, height, seq, pts = struct.unpack('<4sHHQQ', output[:24])
        self.assertEqual((magic, width, height), (b'FVC1', 2, 2))
        self.assertGreater(seq, 100)
        self.assertEqual(pts, 1_000_000_000 * seq)
        self.assertEqual(output[24:], b'abcdefghijklmnop')

    def test_refuses_a_stale_capture_window(self):
        self.publish(0, 4)
        with self.capture() as child:
            output, error = child.communicate(timeout=5)
        self.assertNotEqual(child.returncode, 0)
        self.assertEqual(output, b'')
        self.assertIn(b'no fresh complete frame', error)

    def test_refuses_a_published_frame_with_incomplete_pixels(self):
        with self.capture() as child:
            try:
                for seq in range(1, 21):
                    self.publish(0, seq, corrupt=True)
                    time.sleep(0.01)
                output, error = child.communicate(timeout=3)
            finally:
                if child.poll() is None:
                    child.kill()
                    child.communicate()
        self.assertNotEqual(child.returncode, 0)
        self.assertEqual(output, b'')
        self.assertIn(b'no fresh complete frame', error)

    def test_interleaves_pcm_with_video_in_one_stream(self):
        self.enable_audio()
        command = [self.reader, '--audio', '--seconds', '1', '--memory-file', self.fixture]
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as child:
            try:
                for seq in range(1, 8):
                    self.publish_audio(seq)
                    self.publish(0, seq)
                    time.sleep(0.01)
                output, error = child.communicate(timeout=3)
            finally:
                if child.poll() is None:
                    child.kill()
                    child.communicate()
        self.assertEqual(child.returncode, 0, error)
        records = []
        while output:
            kind, width, height, seq, pts = struct.unpack('<4sHHQQ', output[:24])
            size = width * height * 4 if kind == b'FVC1' else width * 2
            data, output = output[24:24 + size], output[24 + size:]
            records.append(kind)
            if kind == b'FAC1':
                self.assertEqual((width, height), (256, 0))
                self.assertEqual(pts, seq * 256 * 1_000_000_000 // 48_000)
                self.assertEqual(struct.unpack('<256h', data), tuple(range(-128, 128)))
            else:
                self.assertEqual(kind, b'FVC1')
                self.assertEqual(data, b'abcdefghijklmnop')
        self.assertIn(b'FVC1', records)
        self.assertIn(b'FAC1', records)

    def test_refuses_unreadable_audio_advertised_before_end(self):
        self.enable_audio()
        command = [self.reader, '--audio', '--seconds', '1', '--memory-file', self.fixture]
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as child:
            try:
                for seq in range(1, 8):
                    self.publish_audio(seq, corrupt=seq >= 6)
                    self.publish(0, seq)
                    time.sleep(0.01)
                _, error = child.communicate(timeout=3)
            finally:
                if child.poll() is None:
                    child.kill()
                    child.communicate()
        self.assertNotEqual(child.returncode, 0)
        self.assertIn(b'incomplete audio ring', error)
