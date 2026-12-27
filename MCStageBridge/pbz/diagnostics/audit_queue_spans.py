"""Audit PBZ F6 queue-call coverage; does not establish GPU ordering or write safety."""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
from pathlib import Path

from analyze_trace import blockers, read_captures
from locate_primary_boundary import located


def number(row, field):
    try:
        n = int(row[field])
        return n if n >= 0 else None
    except (KeyError, ValueError, TypeError):
        return None


def audit(cap):
    issues = blockers(cap)
    if 'spans' not in cap.stats:
        return dict(issues=issues + ['per_queue_spans_not_observed'], queues={}, candidate_windows=[])
    if number(cap.stats, 'spans') != len(cap.spans):
        issues.append('span_count_mismatch')
    for k in ('pending', 'spanOverflow'):
        if number(cap.stats, k) != 0:
            issues.append(k + '_nonzero_or_unknown')
    if cap.stats.get('trackedAtStart') != 'false':
        issues.append('wrapped_calls_active_at_capture_start_or_unknown')

    calls = {}
    endpoints = set()
    queues = defaultdict(list)
    for row in cap.spans:
        fields = tuple(number(row, k) for k in ('batch','queue','type','kind','begin','end','count','competing','frame'))
        if any(x is None for x in fields):
            issues.append('malformed_span')
            continue
        batch, queue, queue_type, kind, begin, end, count, competing, frame = fields
        if not batch or not queue or not begin or kind not in (0,1,2) or row.get('present') not in ('true','false'):
            issues.append(f'invalid_span:{batch}')
            continue
        if batch in calls:
            issues.append(f'duplicate_span:{batch}')
            continue
        if not end:
            issues.append(f'incomplete_span:{batch}')
        elif end <= begin:
            issues.append(f'reversed_span:{batch}')
        for point in (begin, end):
            if not point:
                continue
            if point in endpoints:
                issues.append(f'duplicate_call_endpoint:{point}')
            endpoints.add(point)
        span = dict(batch=batch, queue=queue, type=queue_type, kind=kind, begin=begin, end=end,
                    count=count, competing=competing, frame=frame, present=row['present'])
        calls[batch] = span
        queues[queue].append(span)

    submissions = defaultdict(list)
    syncs = defaultdict(list)
    for rows in cap.submits.values():
        for row in rows:
            submissions[number(row, 'batch')].append(row)
    for row in cap.sync:
        syncs[number(row, 'batch')].append(row)
    if set(submissions).union(syncs).difference(calls):
        issues.append('recorded_batch_without_span')
    for k, span in calls.items():
        lists, sync = submissions[k], syncs[k]
        def same_meta(row):
            return all(number(row, m) == span[m] for m in ('queue','type','frame'))
        if span['kind'] == 0:
            idx = [number(row, 'index') for row in lists]
            if (len(lists) != span['count'] or set(idx) != set(range(len(lists))) or sync or
                    any(not same_meta(row) or row.get('present') != span['present'] for row in lists)):
                issues.append(f'execute_span_mismatch:{k}')
        elif (len(sync) != 1 or lists or span['count'] != 0 or not same_meta(sync[0]) or
              number(sync[0], 'kind') != span['kind']-1 or sync[0].get('hr') != '0'):
            issues.append(f'sync_span_mismatch:{k}')

    # Intersect independently per queue. Global start sequence cannot order GPU work.
    overlap_pairs = {}
    for queue, spans in queues.items():
        active, pairs = [], []
        for span in sorted(spans,key=lambda s:s['begin']):
            active = [a for a in active if not a['end'] or a['end'] > span['begin']]
            if span['competing'] != len(active):
                issues.append(f'overlap_count_mismatch:{span["batch"]}')
            pairs.extend((a['batch'],span['batch']) for a in active)
            active.append(span)
        overlap_pairs[queue] = pairs
    window_rows = []
    for candidate in located(cap):
        first = calls.get(candidate['baseBatch'])
        last = calls.get(candidate['readoutBatch'])
        if first is None or last is None or first['queue'] != last['queue'] or not last['end']:
            window_rows.append(dict(candidate, trace_window='unknown'))
            continue
        # An interval that overlaps the window taints it even when its begin is outside it.
        def intersects(s):
            return s['begin'] < last['end'] and (not s['end'] or s['end'] > first['begin'])
        overlap = [pair for pair in overlap_pairs[first['queue']] if all(intersects(calls[b]) for b in pair)]
        groups = Counter(number(b,'group') for b in cap.barriers if any(
            number(s,'batch') == last['batch'] and number(s,'index') == candidate['readoutIndex']
            for s in cap.submits.get((b.get('list'),b.get('epoch')),[])))
        window_rows.append(dict(candidate,queue=first['queue'],overlapping_calls=overlap,readout_barrier_groups=dict(groups)))
    return dict(issues=sorted(set(issues)), queues={q:dict(calls=len(s), kinds=dict(Counter(x['kind'] for x in s)),
                                                             same_queue_overlaps=overlap_pairs[q]) for q,s in queues.items()},
                candidate_windows=window_rows)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('log',type=Path)
    a=p.parse_args()
    with a.log.open(encoding='utf-8-sig') as log:
        captures=read_captures(log)
    if not captures:
        p.error('no probe capture found')
    report=audit(captures[-1])
    for k,v in report.items(): print(k,v)
    print('Write authorization: NONE. CPU intervals and legacy transitions do not prove actual resource use on the GPU.')


if __name__=='__main__':
    main()
