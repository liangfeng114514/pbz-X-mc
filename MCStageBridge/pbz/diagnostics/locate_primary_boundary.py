"""Find candidate barriers from the observed PBZ base-pass signature, never authorize writes."""
from collections import Counter
from pathlib import Path
import argparse
from analyze_trace import blockers, read_captures, one_submit, ordered_on_queue, key

MAIN_FORMATS = ['10','24','87','91','87']
ALL_SUBRESOURCES = str(2**32-1)


def is_main(r):
    return (r.get('colors')=='5' and r.get('rawFmt')=='19' and r.get('fmt')=='20'
            and r.get('mips')=='1' and r.get('arraySize')=='1' and r.get('mip')=='0'
            and [x.get('fmt') for x in r['attachments']]==MAIN_FORMATS
            and r.get('flags')=='1' and r.get('depth') not in (None,'0'))


def located(cap):
    emitted=set()
    for r in cap.rows:
        if not is_main(r): continue
        submit=one_submit(cap,r)
        if not submit or submit.get('type')!='0' or submit.get('present')!='false': continue
        q=submit['queue']; b0=int(submit['batch']); i0=int(submit['index'])
        targets={x['res'] for x in r['attachments'][1:4]}
        ordered=ordered_on_queue(cap,[x for x in cap.barriers if x['res'] in targets and x.get('sub')==ALL_SUBRESOURCES and x.get('split')=='0'],q)
        transitions=[x for x in ordered if (x[0],x[1],x[2])>(b0,i0,int(r['rec']))]
        readout=next((x for x in transitions if (x[3]['before'],x[3]['after'])==(4,192)),None)
        if readout is None: continue
        found_by_resource={x[3]['res'] for x in transitions if key(x[3])==key(readout[3]) and (x[3]['before'],x[3]['after'])==(4,192)}
        ready={x[3]['res'] for x in transitions if key(x[3])==key(readout[3]) and (x[3]['before'],x[3]['after'])==(8,4) and x[2]<readout[2]}
        if found_by_resource!=targets or ready!=targets: continue
        identical=(key(readout[3]),r['depth'],tuple(sorted(targets)))
        if identical in emitted: continue
        emitted.add(identical)
        state={}
        for _,_,_,e in ordered_on_queue(cap,[x for x in cap.barriers if x['res']==r['depth']],q):
            point_submit=one_submit(cap,e)
            if (int(point_submit['batch']),int(point_submit['index']),int(e['rec']))>=readout[:3]:break
            if e.get('split')!='0':
                state.clear();continue
            planes = ('0','1') if e['sub']==ALL_SUBRESOURCES else (e['sub'],)
            for plane in planes:state[plane]=e['after']
        yield {'frame':r['frame'],'baseBatch':b0,'readoutBatch':readout[0], 'readoutIndex':readout[1],
               'colorSequence':'8 -> 4 -> 192','depthPlane':state.get('0'),'stencilPlane':state.get('1')}


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('log',type=Path);a=p.parse_args()
    caps=read_captures(a.log.read_text(encoding='utf-8-sig').splitlines())
    if not caps:p.error('no captures')
    cap=caps[-1]; c=list(located(cap))
    print('Candidate barriers: '+str(len(c)))
    print('Capture blockers: '+str(blockers(cap)))
    print('Observed depth/stencil states:',dict(Counter((r['depthPlane'],r['stencilPlane']) for r in c)))
    for r in c:print(r)
    print('Write authorization: NONE (requires validated last producer, first consumer, per-queue fences and an isolated draw list).')


if __name__=='__main__':main()
