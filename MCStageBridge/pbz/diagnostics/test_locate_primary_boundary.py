import unittest
from analyze_trace import Capture, blockers
from locate_primary_boundary import located


def sample():
    c=Capture()
    same={'queue':'rhi','type':'0','present':'false','index':'0'}
    c.submits[('depth-list','1')].append(dict(same,batch='1'))
    c.submits[('base-list','2')].append(dict(same,batch='12'))
    c.submits[('color-list','2')].append(dict(same,batch='16'))
    c.rows.append(dict(row='0',frame='22', colors='5', rawFmt='19',fmt='20', mips='1',arraySize='1',mip='0', flags='1',depth='depth',
                       attachments=[dict(fmt=v,res=str(i)) for i,v in enumerate(('10','24','87','91','87'))],
                       list='base-list',epoch='2',rec='10'))
    c.barriers.extend([dict(list='depth-list',epoch='1',rec='1',res='depth',sub='4294967295',split='0',before=192,after=16),
                       dict(list='depth-list',epoch='1',rec='2',res='depth',sub='0',split='0',before=16,after=224)])
    for i in range(1,4):
        c.barriers.append(dict(list='color-list',epoch='2',rec=str(20+i),res=str(i),sub='4294967295',split='0',before=8,after=4))
        c.barriers.append(dict(list='color-list',epoch='2',rec=str(30+i),res=str(i),sub='4294967295',split='0',before=4,after=192))
    return c


class BoundaryTest(unittest.TestCase):
    def test_exact_colors_and_planes(self):
        data=list(located(sample()))
        self.assertEqual(len(data),1)
        self.assertEqual((data[0]['depthPlane'],data[0]['stencilPlane']),(224,16))
        self.assertEqual(data[0]['readoutBatch'],16)

    def test_reject_water_signature_and_missing_prerequisite(self):
        c=sample(); c.rows[0]['colors']='6'
        self.assertFalse(list(located(c)))
        c=sample(); c.barriers[2]['split']='1'
        self.assertFalse(list(located(c)))

    def test_does_not_infer_missing_plane_or_authorize_writes(self):
        c=sample(); del c.barriers[:2]
        found=list(located(c))
        self.assertIsNone(found[0]['depthPlane'])
        self.assertIn('queue_overlap_unknown_or_present',blockers(c))


if __name__=='__main__':unittest.main()
