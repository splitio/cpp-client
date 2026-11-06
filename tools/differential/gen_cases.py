#!/usr/bin/env python3
"""Generates random evaluation cases and records what the Python SDK answers for each.

The output is a directory in the shared conformance layout (cases/evaluation/random_<seed>.json, plus a
link to the vectors), so `split_conformance` can run it: the C++ evaluator must give the treatment, label and
config the Python SDK gave. Any case it does not match is a difference between the two SDKs.

    gen_cases.py --python-client DIR --conformance DIR --out DIR [--seeds N] [--first-seed S] [--cases N]

Needs the Python SDK's dependencies (requests, pyyaml, docopt, bloom-filter2) in the interpreter running it.
Cases where the Python SDK itself raises are written to <out>/python_exceptions.json and left out of the run.
"""
import argparse
import json
import os
import random
import sys

KEYS = ['k', 'user-1', 'user-2', 'a', 'b', 'x' * 40, '', ' ', 'Ключ', '日本', 'emoji-\U0001f600', 'k\u00e9y',
        '0', '10', 'true', 'banned', 'emp-1', 'emp-2', 'seg-1']
ATTRS = ['n', 's', 'e', 'v', 'b', 'w', 'd', 'plan', 'age']
STRINGS = ['', 'a', 'b', 'c', 'abc', 'mid', 'a-b', 'zz', 'Premium', 'premium', 'x@split.io', 'user@a.org',
           'name-12', 'name-123', 'name-1234', '10', '10.0', 'true', 'false', ' 5 ', '١٢٣', 'ß', 'İ', '日本語', '\u0663', '\uff11\uff12', '1_000', '\t7\n', '+5', '-5', '\u00b2', '1e3', '0x10']
SEMVERS = ['1.0.0', '1.2.3', '1.2.3-rc.1', '1.2.3-rc.2', '2.0.0', '2.0.0-beta', '2.10.0', '0.0.1', '1.2.3+build',
           '1.2', 'v1.2.3', '01.2.3', '1.2.3-', '', 'not-a-version', '1.2.3-alpha.beta.1',
           '\u0661.\u0662.\u0663', '1.2.\u0663', '1.2.3-\u0661', '1.2.3-\u00b2', '\uff11.\uff12.\uff13', ' 1.2.3', '1_0.2.3']
NUMBERS = [0, 1, -1, 5, 10, 11, 18, 21, 100, 1.5, 10.0, -5.5, 2 ** 31, 2 ** 53, 2 ** 63 - 1, 1700000000000,
           1800000000000, 0.1]
TREATMENTS = ['on', 'off', 'v1', 'v2', 'red', 'blue']
REGEXES = ['^[a-z]+-[0-9]{2,3}$', 'a+', '^$', '.*', '(a|b)+c', '^\\d+$', 'mid', '(?i)premium', '^.{3}$',
           '\\bzz\\b']


def pick_str(rng):
    return rng.choice(STRINGS)


def attribute_value(rng):
    kind = rng.randrange(11)
    if kind == 0:
        return rng.choice(NUMBERS)
    if kind == 1:
        return pick_str(rng)
    if kind == 2:
        return rng.choice([True, False])
    if kind == 3:
        return [pick_str(rng) for _ in range(rng.randrange(0, 4))]
    if kind == 4:
        return rng.choice(SEMVERS)
    if kind == 5:
        return None
    if kind == 6:
        return rng.choice([str(n) for n in NUMBERS])
    if kind == 7:
        return [rng.choice(NUMBERS), pick_str(rng)]
    if kind == 8:
        return {'nested': pick_str(rng)}
    if kind == 9:
        return rng.choice([1700000000000, 1700000000, 1800000000000, 1.7e12])
    return rng.choice(STRINGS + SEMVERS)


def key_selector(rng, attribute):
    return {'trafficType': 'user', 'attribute': attribute}


def matcher(rng, flag_names, rbs_names, segment_names, allow_dependency):
    attr = rng.choice(ATTRS)
    on_key = rng.random() < 0.2
    choices = ['EQUAL_TO', 'GREATER_THAN_OR_EQUAL_TO', 'LESS_THAN_OR_EQUAL_TO', 'BETWEEN', 'WHITELIST',
               'STARTS_WITH', 'ENDS_WITH', 'CONTAINS_STRING', 'MATCHES_STRING', 'EQUAL_TO_SET', 'PART_OF_SET',
               'CONTAINS_ALL_OF_SET', 'CONTAINS_ANY_OF_SET', 'EQUAL_TO_BOOLEAN', 'EQUAL_TO_SEMVER',
               'GREATER_THAN_OR_EQUAL_TO_SEMVER', 'LESS_THAN_OR_EQUAL_TO_SEMVER', 'BETWEEN_SEMVER',
               'IN_LIST_SEMVER', 'ALL_KEYS', 'IN_SEGMENT']
    if rbs_names:
        choices.append('IN_RULE_BASED_SEGMENT')
    if allow_dependency and flag_names:
        choices.append('IN_SPLIT_TREATMENT')
    kind = rng.choice(choices)
    m = {'keySelector': key_selector(rng, None if on_key or kind in ('ALL_KEYS', 'IN_SEGMENT',
                                                                      'IN_RULE_BASED_SEGMENT',
                                                                      'IN_SPLIT_TREATMENT') else attr),
         'matcherType': kind, 'negate': rng.random() < 0.2}
    if kind in ('EQUAL_TO', 'GREATER_THAN_OR_EQUAL_TO', 'LESS_THAN_OR_EQUAL_TO'):
        data_type = rng.choice(['NUMBER', 'NUMBER', 'DATETIME'])
        value = rng.choice(NUMBERS)
        if data_type == 'DATETIME':
            value = rng.choice([1700000000000, 1800000000000, 1700000060000])
        m['unaryNumericMatcherData'] = {'dataType': data_type, 'value': value}
    elif kind == 'BETWEEN':
        lo, hi = sorted([rng.choice(NUMBERS[:12]), rng.choice(NUMBERS[:12])])
        m['betweenMatcherData'] = {'dataType': rng.choice(['NUMBER', 'DATETIME']), 'start': lo, 'end': hi}
    elif kind in ('WHITELIST', 'STARTS_WITH', 'ENDS_WITH', 'CONTAINS_STRING', 'EQUAL_TO_SET', 'PART_OF_SET',
                  'CONTAINS_ALL_OF_SET', 'CONTAINS_ANY_OF_SET'):
        m['whitelistMatcherData'] = {'whitelist': [pick_str(rng) for _ in range(rng.randrange(1, 4))]}
    elif kind == 'IN_LIST_SEMVER':
        m['whitelistMatcherData'] = {'whitelist': [rng.choice(SEMVERS) for _ in range(rng.randrange(1, 4))]}
    elif kind == 'MATCHES_STRING':
        m['stringMatcherData'] = rng.choice(REGEXES)
    elif kind == 'EQUAL_TO_BOOLEAN':
        m['booleanMatcherData'] = rng.choice([True, False])
    elif kind in ('EQUAL_TO_SEMVER', 'GREATER_THAN_OR_EQUAL_TO_SEMVER', 'LESS_THAN_OR_EQUAL_TO_SEMVER'):
        m['stringMatcherData'] = rng.choice(SEMVERS)
    elif kind == 'BETWEEN_SEMVER':
        m['betweenStringMatcherData'] = {'start': rng.choice(SEMVERS), 'end': rng.choice(SEMVERS)}
    elif kind == 'IN_SEGMENT':
        m['userDefinedSegmentMatcherData'] = {'segmentName': rng.choice(segment_names)}
    elif kind == 'IN_RULE_BASED_SEGMENT':
        m['userDefinedSegmentMatcherData'] = {'segmentName': rng.choice(rbs_names)}
    elif kind == 'IN_SPLIT_TREATMENT':
        m['dependencyMatcherData'] = {'split': rng.choice(flag_names),
                                      'treatments': rng.sample(TREATMENTS, rng.randrange(1, 3))}
    return m


def partitions(rng):
    if rng.random() < 0.5:
        return [{'treatment': rng.choice(TREATMENTS), 'size': 100}]
    first = rng.randrange(0, 101)
    return [{'treatment': 'on', 'size': first}, {'treatment': 'off', 'size': 100 - first}]


def condition(rng, flag_names, rbs_names, segment_names, allow_dependency, rbs=False):
    out = {'conditionType': 'ROLLOUT' if rbs or rng.random() < 0.8 else 'WHITELIST',
           'matcherGroup': {'combiner': 'AND', 'matchers': [
               matcher(rng, flag_names, rbs_names, segment_names, allow_dependency)
               for _ in range(rng.randrange(1, 4))]}}
    if not rbs:
        out['partitions'] = partitions(rng)
        out['label'] = 'cond-%d' % rng.randrange(1000)
    return out


def make_flag(rng, name, earlier, rbs_names, segment_names):
    flag = {'trafficTypeName': 'user', 'name': name, 'trafficAllocation': rng.choice([100, 100, 100, 50, 1, 0]),
            'trafficAllocationSeed': rng.randrange(-2 ** 31, 2 ** 31), 'seed': rng.randrange(-2 ** 31, 2 ** 31),
            'status': 'ACTIVE' if rng.random() < 0.95 else 'ARCHIVED', 'killed': rng.random() < 0.1,
            'defaultTreatment': rng.choice(['off', 'on', 'control-ish']), 'changeNumber': 1700000000000,
            'algo': rng.choice([1, 2, 2]), 'configurations': {}, 'sets': [], 'impressionsDisabled': False,
            'prerequisites': [],
            'conditions': [condition(rng, earlier, rbs_names, segment_names, True)
                           for _ in range(rng.randrange(1, 4))]}
    if rng.random() < 0.4:
        flag['configurations'] = {'on': '{"a":1}', 'off': None}
    if earlier and rng.random() < 0.2:
        flag['prerequisites'] = [{'n': rng.choice(earlier), 'ts': rng.sample(TREATMENTS, rng.randrange(1, 3))}]
    return flag


def make_rbs(rng, name, segment_names):
    return {'changeNumber': 10, 'name': name, 'status': 'ACTIVE', 'trafficTypeName': 'user',
            'excluded': {'keys': rng.sample(KEYS, rng.randrange(0, 3)),
                         'segments': [{'name': rng.choice(segment_names), 'type': 'standard'}
                                      for _ in range(rng.randrange(0, 2))]},
            'conditions': [condition(rng, [], [], segment_names, False, rbs=True)
                           for _ in range(rng.randrange(0, 3))]}


def make_doc(rng, seed, case_count):
    segment_names = ['seg_a', 'seg_b', 'empty']
    segments = {'seg_a': rng.sample(KEYS, 6), 'seg_b': rng.sample(KEYS, 3), 'empty': []}
    rbs = [make_rbs(rng, 'rbs_%d' % i, segment_names) for i in range(rng.randrange(0, 3))]
    rbs_names = [r['name'] for r in rbs]
    flags, names = [], []
    for i in range(rng.randrange(2, 7)):
        name = 'flag_%d' % i
        flags.append(make_flag(rng, name, list(names), rbs_names, segment_names))
        names.append(name)
    cases = []
    for flag_name in names + ['missing_flag']:
        for j in range(case_count):
            attrs = {a: attribute_value(rng) for a in rng.sample(ATTRS, rng.randrange(0, len(ATTRS) + 1))}
            case = {'id': '%s-%d' % (flag_name, j), 'key': rng.choice(KEYS), 'bucketingKey': None,
                    'flag': flag_name, 'attributes': attrs if rng.random() < 0.9 else None,
                    'expected': None}
            if rng.random() < 0.2:
                case['bucketingKey'] = rng.choice(KEYS)
            cases.append(case)
    return {'schemaVersion': 1, 'kind': 'evaluation', 'description': 'random cases, seed %d' % seed, 'flags': flags,
            'ruleBasedSegments': rbs, 'segments': segments, 'cases': cases}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--python-client', required=True)
    parser.add_argument('--conformance', required=True)
    parser.add_argument('--out', required=True)
    parser.add_argument('--seeds', type=int, default=50)
    parser.add_argument('--first-seed', type=int, default=1)
    parser.add_argument('--cases', type=int, default=8, help='cases per flag')
    args = parser.parse_args()

    sys.path.insert(0, args.python_client)
    sys.path.insert(0, os.path.join(args.conformance, 'runners', 'python'))
    import kinds  # the conformance suite's own Python executor

    out_cases = os.path.join(args.out, 'cases', 'evaluation')
    os.makedirs(out_cases, exist_ok=True)
    vectors = os.path.join(args.out, 'vectors')
    if not os.path.exists(vectors):
        os.symlink(os.path.join(args.conformance, 'vectors'), vectors)
    for stale in os.listdir(out_cases):
        os.remove(os.path.join(out_cases, stale))

    total = skipped = 0
    exceptions = []
    for seed in range(args.first_seed, args.first_seed + args.seeds):
        rng = random.Random(seed)
        doc = make_doc(rng, seed, args.cases)
        recorded = []
        for case_id, _, actual in kinds.run_evaluation(json.loads(json.dumps(doc))):
            case = next(c for c in doc['cases'] if c['id'] == case_id)
            if 'exception' in actual:
                exceptions.append({'seed': seed, 'case': case_id, 'python': actual['exception']})
                skipped += 1
                continue
            case['expected'] = actual
            recorded.append(case)
        doc['cases'] = recorded
        total += len(recorded)
        with open(os.path.join(out_cases, 'random_%05d.json' % seed), 'w', encoding='utf-8') as out:
            json.dump(doc, out, ensure_ascii=False)
    with open(os.path.join(args.out, 'python_exceptions.json'), 'w', encoding='utf-8') as out:
        json.dump(exceptions, out, indent=1, ensure_ascii=False)
    print('seeds %d, cases %d recorded, %d where the Python SDK raised' % (args.seeds, total, skipped))


if __name__ == '__main__':
    main()
