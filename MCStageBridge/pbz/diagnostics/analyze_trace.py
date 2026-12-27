"""Join the read-only PBZ graphics probe to actual queue submissions.

This is intentionally conservative: CPU record order, truncated synchronization,
or an ambiguous list/epoch may not be used to infer a safe G-buffer write.
"""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass, field
import re
from pathlib import Path

TAG = '[MCStageTrace] '
PAIR = re.compile(r'\b(\w+)=([^\s]+)')


@dataclass
class Capture:
    stats: dict = field(default_factory=dict)
    rows: list = field(default_factory=list)
    barriers: list = field(default_factory=list)
    submits: dict = field(default_factory=lambda: defaultdict(list))
    sync: list = field(default_factory=list)
    spans: list = field(default_factory=list)


def key(item):
    return item.get('list'), item.get('epoch')


def read_captures(lines):
    captures = []
    cap = row = None
    for entry in lines:
        if TAG not in entry:
            continue
        line = entry.split(TAG,1)[1].rstrip()
        info = dict(PAIR.findall(line))
        if line.startswith('armed;'):
            cap = Capture()
            captures.append(cap)
            row = None
        if cap is None:
            continue
        if line.startswith('rows='):
            cap.stats.update(info)
        elif line.startswith('row='):
            row = dict(info, attachments=[])
            cap.rows.append(row)
        elif line.startswith('RTV ') and row is not None:
            row['attachments'].append(info)
        elif line.startswith('transition '):
            states = re.search(r'\b(\d+)->(\d+)\b', line)
            if states:
                cap.barriers.append(dict(info,before=int(states[1]),after=int(states[2])))
        elif line.startswith('submit '):
            cap.submits[key(info)].append(info)
        elif line.startswith('sync '):
            cap.sync.append(info)
        elif line.startswith('span '):
            cap.spans.append(info)
    return captures


def one_submit(cap, row):
    if None in key(row):
        return None
    found = cap.submits.get(key(row),[])
    return found[0] if len(found)==1 else None


def ordered_on_queue(cap, events, q):
    known = []
    for e in events:
        s = one_submit(cap,e)
        if s is not None and s.get('queue') == q:
            known.append((int(s['batch']),int(s['index']),int(e['rec']),e))
    return sorted(known,key=lambda r:r[:3])


def blockers(cap):
    issues = []
    for metric in ('overflow','transitionOverflow','submitOverflow','syncOverflow','missed'):
        v = cap.stats.get(metric)
        if v != '0':
            issues.append(f'{metric}={v if v is not None else "not_observed"}')
    if cap.stats.get('queueOverlap') != 'false':
        issues.append('queue_overlap_unknown_or_present')
    parsed = {'rows':len(cap.rows),'transitions':len(cap.barriers),
              'submittedLists':sum(map(len,cap.submits.values())), 'sync':len(cap.sync)}
    for k, actual in parsed.items():
        if str(actual) != cap.stats.get(k):
            issues.append(f'{k}_parsed={actual}_reported={cap.stats.get(k)}')
    return issues


def summarize(cap):
    issues = blockers(cap)
    print('Required evidence incomplete:' if issues else 'Capture integrity counters passed; not sufficient alone to prove safe insertion.')
    for issue in issues:
        print(f'  {issue}')
    tally = Counter((s.get('type','?'),s.get('present','?')) for arr in cap.submits.values() for s in arr)
    print('Recorded queue classes:',dict(tally))
    candidates = [r for r in cap.rows if int(r['colors'])>=5]
    print(f'5+ MRT rows={len(candidates)}, uniquely linked={sum(bool(one_submit(cap,r)) for r in candidates)}')
    for row in candidates:
        submit=one_submit(cap,row)
        fg='unlinked_or_ambiguous' if submit is None else (f"type={submit.get('type','?')} present={submit.get('present','?')} batch={submit['batch']}/{submit['index']}")
        rts = sorted(row['attachments'], key=lambda x:int(x['slot']))
        size = ' '.join(rts[i].get('fmt','?') for i in range(len(rts)))
        readonly = bool(int(row['flags'])&1)
        print(f"row {row['row']}: formats={size} depthReadOnly={readonly} {fg}")
        if submit is None or 'queue' not in submit:
            continue
        depth=row['depth']
        # Resource-specific information only. Do not compare ordinal values across queues.
        drows=(r for r in cap.rows if r['depth']==depth and r['row']!=row['row'] and not int(r['flags'])&1)
        window=ordered_on_queue(cap,drows,submit['queue'])
        near=[(batch,i,e['row'],e['colors']) for batch,i,_,e in window if abs(batch-int(submit['batch']))<=18]
        print(f'  nearby writable views on this queue (batch/index/recordedRow/colors): {near}')


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('log',type=Path)
    args=p.parse_args()
    with args.log.open(encoding='utf-8-sig',errors='replace') as f:
        chunks=read_captures(f)
    if not chunks:
        p.error('no probe captures in log')
    summarize(chunks[-1])


if __name__=='__main__':
    main()
