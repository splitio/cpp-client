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
# Patterns where Python's `re` and PCRE2 may differ: both accept them (the result must agree), or one rejects
# them (the flag must then be rejected by both). Which is which is decided by Python, per pattern.
EDGE_REGEXES = ['(a)\\1', '(?P<n>a)', '\\Z', '\\A', '(?=a)a', '(?<!a)b', '\\w+', '\\W', '\\d{2,}', '[[:alpha:]]', '(?i)x',
                '(?s).', '(?m)^b', '(?x) a b', '^\\s*$', '[^a-z]', '\\u00e9', '\\x61', '\\x{61}', '\u00e9', '\u0130', '(?i)\u00df',
                '(?i)i', '\\d', '\\s', '\\bname\\b', 'a++', 'a*+', '(?>a+)b', '(?#c)a', '.', '^.$', '$', '\\$', '[\\w-]+',
                '[a-\\d]', '\\1', '(a)(?(1)b|c)', '(?i:A)b', '(?-i:A)', '\\N', '\\R', '\\X', '\\p{L}', '\\h', '\\Qa\\E',
                '[', '(', '*a', 'a{2,1}', '\\', '(?<=a+)b', '(?<n>a)', '(?P<n>a)(?P<n>b)', '[z-a]', 'a**', '(?P=n)',
                '[[.a.]]', '(?', '\\g1', '\\k<n>', '(?|a|b)', '(*FAIL)', '\\K', '\\G', '(a|b)*+c', '(a+)+$']


INCLUDE_DIALECT_DIFFERENCES = False


def regex_pool(rng):
    pool = REGEXES if rng.random() < 0.5 else EDGE_REGEXES
    if INCLUDE_DIALECT_DIFFERENCES:
        return pool + list(DIALECT_DIFFERENCES)
    return [p for p in pool if p not in DIALECT_DIFFERENCES]


def pick_str(rng):
    return rng.choice(STRINGS)


# Patterns on which the two SDKs disagree about whether the pattern is valid at all (never about what a valid
# one matches: no value difference has been found). They are not generated unless --dialect-differences is
# given, so a run stays clean; docs/qualification-results.md lists them.
DIALECT_DIFFERENCES = {
    '[[.a.]]': 'Python reads it as a plain character class; PCRE2 rejects POSIX collating elements',
    '\\h': 'PCRE2 horizontal space; Python: bad escape',
    '\\X': 'PCRE2 grapheme cluster; Python: bad escape',
    '\\R': 'PCRE2 newline sequence; Python: bad escape',
    '\\K': 'PCRE2 match reset; Python: bad escape',
    '\\G': 'PCRE2 start-of-match anchor; Python: bad escape',
    '\\Qa\\E': 'PCRE2 literal quoting; Python: bad escape',
    '\\N': 'PCRE2 any character except newline; Python needs \\N{name}',
    '\\x{61}': 'PCRE2 braced hex escape; Python: incomplete escape',
    '(?|a|b)': 'PCRE2 branch reset group; Python: unknown extension',
    '(?<n>a)': 'PCRE2 named group; Python only accepts (?P<n>...)',
    '[[:alpha:]]': 'valid in both but means different things: Python reads the set of [ : a l p h, PCRE2 and Rust the ASCII letters',
    '(*FAIL)': 'PCRE2 backtracking verb; Python: nothing to repeat',
    '\\p{L}': 'Unicode property class (also Rust and JavaScript); Python re: bad escape',
}


# Longer than about 10,000 characters, a backtracking match such as (a|b)+c runs past the C++ SDK's depth limit and
# counts as no match (as in the Rust SDK); Python has no limit. Long values here stay below that.
LONG = ['a' * 10000, 'ab' * 1000 + 'c', 'x' * 100000, ' ' * 5000 + '5', '9' * 400, '1.' + '0' * 400 + '1']
NON_FINITE = [{'$float': 'nan'}, {'$float': 'inf'}, {'$float': '-inf'}]


def attribute_value(rng):
    kind = rng.randrange(14)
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
    if kind == 11:
        return rng.choice(NON_FINITE)
    if kind == 12:
        return [rng.choice(NON_FINITE), pick_str(rng)]
    if kind == 13:
        return rng.choice(LONG)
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
        if rng.random() < 0.03:
            m['whitelistMatcherData']['whitelist'] += ['w%d' % i for i in range(rng.choice([500, 5000]))]
    elif kind == 'IN_LIST_SEMVER':
        m['whitelistMatcherData'] = {'whitelist': [rng.choice(SEMVERS) for _ in range(rng.randrange(1, 4))]}
    elif kind == 'MATCHES_STRING':
        m['stringMatcherData'] = rng.choice(regex_pool(rng))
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
    """One partition (usually the whole range), two, three, a single partition smaller than the range, a zero-size one,
    or sizes that do not add up to 100 (the bucket can then fall past the last partition)."""
    roll = rng.random()
    if roll < 0.35:
        return [{'treatment': rng.choice(TREATMENTS), 'size': 100}]
    if roll < 0.6:
        first = rng.randrange(0, 101)
        return [{'treatment': 'on', 'size': first}, {'treatment': 'off', 'size': 100 - first}]
    if roll < 0.8:
        a = rng.randrange(0, 101)
        b = rng.randrange(0, 101 - a)
        return [{'treatment': 'on', 'size': a}, {'treatment': 'off', 'size': b},
                {'treatment': rng.choice(TREATMENTS), 'size': 100 - a - b}]
    if roll < 0.9:
        return [{'treatment': rng.choice(TREATMENTS), 'size': rng.choice([0, 1, 50, 99])}]
    first = rng.randrange(0, 60)
    return [{'treatment': 'on', 'size': first}, {'treatment': 'off', 'size': rng.randrange(0, 40)}]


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
                           for _ in range(rng.choice([1, 2, 3, 3, 40]) if rng.random() < 0.1 else rng.randrange(1, 4))]}
    if rng.random() < 0.4:
        flag['configurations'] = {'on': '{"a":1}', 'off': None}
    if earlier and rng.random() < 0.2:
        flag['prerequisites'] = [{'n': rng.choice(earlier), 'ts': rng.sample(TREATMENTS, rng.randrange(1, 3))}]
    return flag


def make_rbs(rng, name, segment_names, rbs_names):
    return {'changeNumber': 10, 'name': name, 'status': 'ACTIVE', 'trafficTypeName': 'user',
            'excluded': {'keys': rng.sample(KEYS, rng.randrange(0, 3)),
                         'segments': [{'name': rng.choice(segment_names), 'type': 'standard'}
                                      for _ in range(rng.randrange(0, 2))]},
            'conditions': [condition(rng, [], rbs_names, segment_names, False, rbs=True)
                           for _ in range(rng.randrange(0, 3))]}


def make_doc(rng, seed, case_count):
    """cyclic: flags and rule-based segments may refer to any other (or themselves). big: very large segments."""
    cyclic = rng.random() < 0.25
    big = rng.random() < 0.08
    segment_names = ['seg_a', 'seg_b', 'empty']
    segments = {'seg_a': rng.sample(KEYS, 6), 'seg_b': rng.sample(KEYS, 3), 'empty': []}
    big_keys = ['u%d' % i for i in range(rng.choice([2000, 20000]))]
    if big:
        segment_names.append('seg_big')
        segments['seg_big'] = big_keys + rng.sample(KEYS, 6)
    count = rng.randrange(0, 3)
    rbs_all = ['rbs_%d' % i for i in range(count)]
    rbs = [make_rbs(rng, name, segment_names, rbs_all if cyclic else []) for name in rbs_all]
    rbs_names = [r['name'] for r in rbs]
    names = ['flag_%d' % i for i in range(rng.randrange(2, 7))]
    flags = [make_flag(rng, name, names if cyclic else names[:i], rbs_names, segment_names)
             for i, name in enumerate(names)]
    keys = KEYS + (big_keys[:50] + ['u1999', 'u0'] if big else [])
    cases = []
    for flag_name in names + ['missing_flag']:
        for j in range(case_count):
            attrs = {a: attribute_value(rng) for a in rng.sample(ATTRS, rng.randrange(0, len(ATTRS) + 1))}
            case = {'id': '%s-%d' % (flag_name, j), 'key': rng.choice(keys), 'bucketingKey': None,
                    'flag': flag_name, 'attributes': attrs if rng.random() < 0.9 else None,
                    'expected': None}
            if rng.random() < 0.2:
                case['bucketingKey'] = rng.choice(keys)
            cases.append(case)
    return {'schemaVersion': 1, 'kind': 'evaluation', 'description': 'random cases, seed %d' % seed, 'flags': flags,
            'ruleBasedSegments': rbs, 'segments': segments, 'cases': cases}


def revive(value):
    """Turns the {"$float": "nan"|"inf"|"-inf"} markers back into floats: JSON has no literal for them."""
    if isinstance(value, dict):
        if set(value) == {'$float'}:
            return float(value['$float'])
        return {k: revive(v) for k, v in value.items()}
    if isinstance(value, list):
        return [revive(v) for v in value]
    return value


def rejected_by_python(doc):
    """Splits out the flags and rule-based segments the Python SDK refuses to load (an invalid regex, for
    one). Returns (doc without them, [(name, message, one-item doc)])."""
    from splitio.models import rule_based_segments, splits
    rejected = []
    for key, loader in (('flags', splits.from_raw), ('ruleBasedSegments', rule_based_segments.from_raw)):
        kept = []
        for item in doc[key]:
            try:
                loader(json.loads(json.dumps(item)))
                kept.append(item)
            except Exception as exc:  # pylint: disable=broad-except
                one = {'schemaVersion': 1, 'kind': 'evaluation', 'segments': {}, 'flags': [], 'ruleBasedSegments': [],
                       'description': 'Python rejects %s %s' % (key, item['name'])}
                one[key] = [item]
                one['cases'] = [{'id': 'rejected-%s' % item['name'], 'key': 'k', 'bucketingKey': None,
                                 'flag': item['name'], 'attributes': None,
                                 'expected': {'exception': '%s: %s' % (type(exc).__name__, exc)}}]
                rejected.append(one)
        doc[key] = kept
    return doc, rejected


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--python-client', required=True)
    parser.add_argument('--conformance', required=True)
    parser.add_argument('--out', required=True)
    parser.add_argument('--seeds', type=int, default=50)
    parser.add_argument('--first-seed', type=int, default=1)
    parser.add_argument('--cases', type=int, default=8, help='cases per flag')
    parser.add_argument('--dialect-differences', action='store_true',
                        help='also generate the regex patterns the SDKs are known to disagree on')
    args = parser.parse_args()
    global INCLUDE_DIALECT_DIFFERENCES
    INCLUDE_DIALECT_DIFFERENCES = args.dialect_differences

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

    def write(name, doc):
        with open(os.path.join(out_cases, name), 'w', encoding='utf-8') as out:
            json.dump(doc, out, ensure_ascii=False)

    total = skipped = rejects = 0
    exceptions = []
    for seed in range(args.first_seed, args.first_seed + args.seeds):
        rng = random.Random(seed)
        doc, rejected = rejected_by_python(make_doc(rng, seed, args.cases))
        for i, one in enumerate(rejected):
            write('random_%05d_reject_%d.json' % (seed, i), one)
        rejects += len(rejected)
        recorded, crashed = [], []
        python_doc = revive(json.loads(json.dumps(doc)))
        for case_id, _, actual in kinds.run_evaluation(python_doc):
            case = next(c for c in doc['cases'] if c['id'] == case_id)
            if 'exception' in actual:
                exceptions.append({'seed': seed, 'case': case_id, 'python': actual['exception']})
                skipped += 1
                crashed.append(case)
                continue
            case['expected'] = actual
            recorded.append(case)
        total += len(recorded)
        # Cases Python itself fails on (a dependency cycle overflows its stack) still go to C++: it need not
        # agree with anything, but it must not crash or hang. They run under robust_*, whose result is ignored.
        if crashed:
            write('robust_%05d.json' % seed, dict(doc, cases=crashed))
        doc['cases'] = recorded
        write('random_%05d.json' % seed, doc)
    with open(os.path.join(args.out, 'python_exceptions.json'), 'w', encoding='utf-8') as out:
        json.dump(exceptions, out, indent=1, ensure_ascii=False)
    print('seeds %d, cases %d recorded, %d where the Python SDK raised, %d definitions it rejects'
          % (args.seeds, total, skipped, rejects))


if __name__ == '__main__':
    main()
