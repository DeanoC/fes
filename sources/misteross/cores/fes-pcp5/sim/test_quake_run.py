"""Reject partial, aliased, muted or slow P5 timedemos."""
import unittest
from quake_disk import HZ
from quake_run import checked_score, measured_demo


class QuakeResult(unittest.TestCase):
    def setUp(self):
        self.log = ('Console initialized.\n320x200\nUsing DMA channel 1\nVersion 2 SB startup\n'
                    'Sound sampling rate: 11025\nexecing mode0.cfg\nPlaying demo from demo1.dem.\n'
                    '969 frames  40.0 seconds  24.2 fps\n')
        self.score = checked_score(self.log)
        self.anchors = [('message',i,0) for i in range(4)]
        for i in range(971):
            cycle = 200 + 40*HZ*i//970
            self.anchors.extend([('gate',cycle,i),('message',cycle+1,0)])
        self.pcm = [(n*HZ,n*HZ+HZ//10,1000,4800*501**2,0x13,0x13) for n in (2,3,4)]
        self.end = 40*HZ+500

    def test_complete(self):
        result = measured_demo(self.anchors,self.pcm,self.score,self.end)
        self.assertTrue(result['meets_20_fps_this_run'])
        self.assertEqual(checked_score(self.log.replace('969 frames', 'You got the 969 frames')),self.score)
        self.assertEqual((result['frame_gates'],result['successful_messages']), (971,975))

    def test_missing_or_other_game(self):
        for before, after in (('969 frames','968 frames'),('24.2 fps','35.0 fps'),('demo1.dem','demo2.dem'),
                              ('320x200','640x480'),('Version 2 SB startup','No sound')):
            with self.subTest(before), self.assertRaises(ValueError):
                checked_score(self.log.replace(before,after))

    def test_extra_score(self):
        with self.assertRaises(ValueError):
            checked_score(self.log+'968 frames  3.0 seconds  322.7 fps\n')

    def test_frame_sequence_and_deadline(self):
        with self.assertRaises(ValueError):
            measured_demo(self.anchors[:-2],self.pcm,self.score,self.end)
        missing = self.anchors[:]
        missing[6] = ('gate', self.anchors[6][1], 0)
        with self.assertRaises(ValueError):
            measured_demo(missing,self.pcm,self.score,self.end)
        self.assertFalse(measured_demo(self.anchors,self.pcm,self.score,60*HZ)['meets_20_fps_this_run'])
        with self.assertRaises(ValueError):
            measured_demo(self.anchors,self.pcm,{'fps':16,'seconds':60.0},self.end)

    def test_audio_and_video_within_demo(self):
        for sample in ((1,25,128,4800*500**2,0x13,0x13),
                       (HZ,2*HZ,0,4800*500**2,0x13,0x13),
                       (HZ,2*HZ,240,4800*10**2,0x13,0x13),
                       (HZ,2*HZ,240,4800*500**2,0x13,0x03)):
            with self.subTest(sample), self.assertRaises(ValueError):
                measured_demo(self.anchors,[sample]*3,self.score,self.end)


if __name__=='__main__':
    unittest.main()
