#!/usr/bin/env python3
"""Prints one generated case and the flags it touches: explain.py <out>/cases/evaluation/random_N.json <case id>."""
import json
import sys

doc = json.load(open(sys.argv[1], encoding='utf-8'))
case = next((c for c in doc['cases'] if c['id'] == sys.argv[2]), None)
if case is None:
    sys.exit('no case %s in %s' % (sys.argv[2], sys.argv[1]))
print('case  ', json.dumps(case, ensure_ascii=False))
seen = [case['flag']]
while seen:
    name = seen.pop()
    flag = next((f for f in doc['flags'] if f['name'] == name), None)
    if flag is None:
        print('flag', name, 'missing')
        continue
    print('flag  ', name, json.dumps({k: v for k, v in flag.items() if k not in ('conditions',)}, ensure_ascii=False))
    for cond in flag['conditions']:
        print('  cond', cond['conditionType'], cond['label'], json.dumps(cond['partitions']))
        for m in cond['matcherGroup']['matchers']:
            print('     ', json.dumps(m, ensure_ascii=False))
            dep = m.get('dependencyMatcherData')
            if dep:
                seen.append(dep['split'])
    for p in flag.get('prerequisites', []):
        seen.append(p['n'])
print('segments', json.dumps(doc['segments'], ensure_ascii=False))
print('rbs     ', json.dumps(doc['ruleBasedSegments'], ensure_ascii=False))
