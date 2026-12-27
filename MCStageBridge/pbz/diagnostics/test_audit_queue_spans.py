import unittest

from audit_queue_spans import audit
from test_analyze_trace import read, FIXTURE


TRACE='''armed; known descriptors=100
rows=0 overflow=0 transitions=0 transitionOverflow=0 submittedLists=1 submitOverflow=0 sync=2 syncOverflow=0 missed=0 queueOverlap=false pending=0 spans=3 spanOverflow=0 trackedAtStart=false
submit batch=1 index=0 frame=1 list=20 epoch=1 queue=1 type=0 present=false
sync batch=2 frame=1 queue=2 type=2 kind=0 fence=3 value=4 hr=0
sync batch=3 frame=1 queue=1 type=0 kind=1 fence=3 value=4 hr=0
span batch=1 frame=1 queue=1 type=0 kind=0 begin=1 end=3 count=1 competing=0 present=false
span batch=2 frame=1 queue=2 type=2 kind=1 begin=2 end=5 count=0 competing=0 present=false
span batch=3 frame=1 queue=1 type=0 kind=2 begin=4 end=6 count=0 competing=0 present=false'''


class QueueSpanTest(unittest.TestCase):
    def test_cross_queue_overlap_not_same_queue_order_failure(self):
        data=audit(read(TRACE))
        self.assertFalse(data['issues'])
        self.assertEqual(data['queues'][1]['same_queue_overlaps'],[])
        self.assertEqual(data['queues'][2]['calls'],1)

    def test_parallel_calls_on_same_queue_are_identified(self):
        raw=TRACE.replace('queueOverlap=false','queueOverlap=true').replace('begin=1 end=3','begin=1 end=7').replace('end=6 count=0 competing=0','end=6 count=0 competing=1')
        data=audit(read(raw))
        self.assertEqual(data['queues'][1]['same_queue_overlaps'],[(1,3)])
        self.assertIn('queue_overlap_unknown_or_present',data['issues'])
        self.assertFalse(data['queues'][2]['same_queue_overlaps'])

    def test_missing_and_unfinished_calls_are_not_inferred(self):
        raw='\n'.join(TRACE.splitlines()[:-1]).replace('begin=1 end=3','begin=1 end=0')
        issues=audit(read(raw))['issues']
        self.assertIn('incomplete_span:1',issues)
        self.assertIn('span_count_mismatch',issues)
        self.assertIn('recorded_batch_without_span',issues)

    def test_legacy_capture_keeps_incomplete_status(self):
        self.assertIn('per_queue_spans_not_observed',audit(read(FIXTURE))['issues'])


if __name__=='__main__':
    unittest.main()
