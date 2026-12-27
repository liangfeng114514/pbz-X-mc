import unittest
from analyze_trace import read_captures, one_submit, ordered_on_queue, blockers


FIXTURE='''armed; known descriptors=100
rows=2 overflow=0 transitions=1 transitionOverflow=0 submittedLists=3 submitOverflow=0 sync=1 syncOverflow=0 missed=0 queueOverlap=false
row=0 frame=2 path=0 colors=5 calls=1 depth=100 fmt=20 flags=1 1024x576 samples=1 name='' list=20 epoch=4 rec=90
RTV slot=0 res=11 fmt=10 1024x576 samples=1 name=''
row=1 frame=2 path=0 colors=0 calls=1 depth=100 fmt=20 flags=0 1024x576 samples=1 name='' list=30 epoch=5 rec=110
transition res=100 16->32 at recordFrame=2 list=20 epoch=4 rec=89
submit batch=1 index=0 frame=2 list=20 epoch=3 queue=2 type=0 present=true
submit batch=2 index=0 frame=2 list=30 epoch=5 queue=3 type=0 present=false
submit batch=3 index=2 frame=3 list=20 epoch=4 queue=3 type=0 present=false
sync batch=6 frame=2 queue=3 type=0 kind=0 fence=5 value=14'''


def read(raw):
    return read_captures('[prefix] [MCStageTrace] '+line for line in raw.splitlines())[-1]


class TraceTest(unittest.TestCase):
    def test_join_exact_rerecord_generation_and_submission_order(self):
        cap=read(FIXTURE)
        self.assertFalse(blockers(cap))
        self.assertEqual(one_submit(cap,cap.rows[0])['present'],'false')
        order=ordered_on_queue(cap,cap.rows+cap.barriers,'3')
        self.assertEqual([(a,b,c) for a,b,c,_ in order],[(2,0,110),(3,2,89),(3,2,90)])

    def test_never_guess_if_same_recorded_identity_submitted_multiple_times(self):
        cap=read(FIXTURE+'\nsubmit batch=8 index=0 frame=3 list=20 epoch=4 queue=4 type=0 present=false')
        self.assertIsNone(one_submit(cap,cap.rows[0]))
        self.assertIn('submittedLists_parsed=4_reported=3',blockers(cap))

    def test_report_incomplete_sync_even_when_rows_are_valid(self):
        cap=read(FIXTURE.replace('syncOverflow=0 missed=0','syncOverflow=153 missed=73'))
        self.assertEqual(blockers(cap),['syncOverflow=153','missed=73'])

    def test_select_latest_capture_as_independent_section(self):
        newer='armed; known descriptors=100\nrows=0 overflow=0'
        cap=read(FIXTURE+'\n'+newer)
        self.assertFalse(cap.rows)
        self.assertIn('syncOverflow=not_observed',blockers(cap))


if __name__=='__main__':
    unittest.main()
