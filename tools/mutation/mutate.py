#!/usr/bin/env python3
"""Mutation testing: change the source one small way at a time and check that a test notices.

A mutant is a copy of one source file with one operator changed (== to !=, && to ||, a condition negated,
a constant moved by one, a statement removed). If the unit tests and the conformance suite still pass,
the mutant "survived": nothing checks that line's behaviour. Survivors are the output worth reading;
many are equivalent changes (no behavioural difference), which this tool cannot tell apart.

    mutate.py --target SRC_FILE=TEST_FILE[,TEST_FILE...] ... [--max N] [--seed S] [--jobs J] [--out DIR]

Each --target names a source file and the test files (tests/*.cpp) whose SPLIT_TEST cases run against it;
add `+conformance` to also run the shared conformance suite. Works on private copies of the repository,
one per job, so the checkout and its build directory are never touched.

    tools/mutation/mutate.py --target src/core/matcher.cpp=tests/core_*.cpp+conformance --max 40
"""
import argparse
import concurrent.futures
import glob
import json
import os
import random
import re
import shutil
import subprocess
import sys
import threading
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))


def code_mask(lines):
    """For each line, a list saying which characters are code (not comment, string or char literal)."""
    masks = []
    in_block = False
    for line in lines:
        mask = [True] * len(line)
        i = 0
        while i < len(line):
            two = line[i:i + 2]
            if in_block:
                mask[i] = False
                if two == '*/':
                    mask[i + 1] = False
                    i += 1
                    in_block = False
            elif two == '//':
                for j in range(i, len(line)):
                    mask[j] = False
                break
            elif two == '/*':
                mask[i] = mask[i + 1] = False
                i += 1
                in_block = True
            elif line[i] in '"\'':
                quote = line[i]
                mask[i] = False
                i += 1
                while i < len(line) and line[i] != quote:
                    if line[i] == '\\':
                        mask[i] = False
                        i += 1
                    if i < len(line):
                        mask[i] = False
                    i += 1
                if i < len(line):
                    mask[i] = False
            i += 1
        masks.append(mask)
    return masks


# (name, regex over the code, replacement). Group 0 is replaced.
OPERATORS = [
    ('== -> !=', r'==', '!='),
    ('!= -> ==', r'!=', '=='),
    ('<= -> <', r'<=', '<'),
    ('>= -> >', r'>=', '>'),
    ('< -> <=', r'(?<=[\w\)\]]) < (?=[\w\(])', ' <= '),
    ('> -> >=', r'(?<=[\w\)\]]) > (?=[\w\(])', ' >= '),
    ('&& -> ||', r'&&', '||'),
    ('|| -> &&', r'\|\|', '&&'),
    ('+ -> -', r'(?<=[\w\)\]]) \+ (?=[\w\(])', ' - '),
    ('- -> +', r'(?<=[\w\)\]]) - (?=[\w\(])', ' + '),
    ('true -> false', r'\btrue\b', 'false'),
    ('false -> true', r'\bfalse\b', 'true'),
    ('negation removed', r'(?<![!=<>&|])!(?=[\w\(])', ''),
    ('constant + 1', r'(?<![\w.])([0-9]{1,3})(?![\w.])', lambda m: str(int(m.group(1)) + 1)),
]
STATEMENT = re.compile(r'^\s*(?:\+\+|--)?[\w:.\->\[\]\*]+(?:\(.*\)|\s*(?:\+\+|--|[-+*|&]?=[^=].*))?;\s*$')
SKIP_STATEMENT = re.compile(r'^\s*(?:return|break|continue|throw|using|typedef|goto|case|default|else)\b')


def candidates(path):
    with open(path, encoding='utf-8') as src:
        lines = src.read().split('\n')
    masks = code_mask(lines)
    out = []
    for n, line in enumerate(lines):
        stripped = line.strip()
        if not stripped or stripped.startswith('#') or stripped.startswith('//') or stripped.startswith('*'):
            continue
        code = ''.join(c if m else ' ' for c, m in zip(line, masks[n]))
        for name, pattern, repl in OPERATORS:
            for m in re.finditer(pattern, code):
                new = repl(m) if callable(repl) else repl
                out.append((n, name, line[:m.start()] + new + line[m.end():]))
        if (STATEMENT.match(code) and not SKIP_STATEMENT.match(code) and '(' in code
                and not re.match(r'^\s*(?:[\w:<>,\*&\s]+)\s+\w+\s*[({=]', code.replace(';', ' ;'))):
            out.append((n, 'statement removed', line[:len(line) - len(line.lstrip())] + ';'))
    return lines, out


def test_names(files):
    names = []
    for pattern in files:
        for path in glob.glob(os.path.join(ROOT, pattern)):
            with open(path, encoding='utf-8') as src:
                names += re.findall(r'SPLIT_TEST\((\w+)\)', src.read())
    return names


def run(cmd, cwd, timeout):
    try:
        return subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout,
                              text=True, errors='replace')
    except subprocess.TimeoutExpired:
        return None


def baseline_failure(what, result, timeout, tail_lines=40):
    """Why a run on the unmutated code failed: a timeout, or its exit code and the end of its output."""
    if result is None:
        return '%s: timed out after %d s without a mutant' % (what, timeout)
    tail = (result.stdout or '').rstrip('\n').split('\n')[-tail_lines:]
    return '%s: exit code %d without a mutant; last %d lines of output:\n%s' % (
        what, result.returncode, len(tail), '\n'.join(tail))


class Worker:
    def __init__(self, index, work, conformance, cmake_args):
        self.src = os.path.join(work, 'job%d' % index, 'src')
        self.build = os.path.join(work, 'job%d' % index, 'build')
        self.conformance = conformance
        self.cmake_args = cmake_args

    def prepare(self):
        shutil.rmtree(os.path.dirname(self.src), ignore_errors=True)
        os.makedirs(self.src)
        files = subprocess.check_output(['git', 'ls-files', '-z', '--cached', '--others', '--exclude-standard'], cwd=ROOT).split(b'\0')
        for f in files:
            if not f:
                continue
            rel = f.decode()
            if os.path.exists(os.path.join(ROOT, rel)):
                os.makedirs(os.path.dirname(os.path.join(self.src, rel)), exist_ok=True)
                shutil.copy2(os.path.join(ROOT, rel), os.path.join(self.src, rel))
        subprocess.check_call(['cmake', '-S', self.src, '-B', self.build, '-DCMAKE_BUILD_TYPE=Debug',
                               '-DSPLIT_CONFORMANCE_DIR=' + self.conformance] + self.cmake_args,
                              stdout=subprocess.DEVNULL)
        subprocess.check_call(['cmake', '--build', self.build, '-j4', '--target', 'split_tests', 'split_conformance'],
                              stdout=subprocess.DEVNULL)

    def evaluate(self, rel, lines, line_no, mutated_line, names, conformance):
        path = os.path.join(self.src, rel)
        original = '\n'.join(lines)
        mutated = list(lines)
        mutated[line_no] = mutated_line
        with open(path, 'w', encoding='utf-8') as out:
            out.write('\n'.join(mutated))
        try:
            built = run(['cmake', '--build', self.build, '-j4', '--target', 'split_tests', 'split_conformance'],
                        self.build, 600)
            if built is None or built.returncode != 0:
                return 'invalid'
            if names:
                result = run([os.path.join(self.build, 'split_tests'), ','.join(names)], self.build, 180)
                if result is None:
                    return 'killed (timeout)'
                if result.returncode != 0:
                    return 'killed'
            if conformance:
                result = run([os.path.join(self.build, 'split_conformance'), self.conformance], self.build, 180)
                if result is None:
                    return 'killed (timeout)'
                if result.returncode != 0:
                    return 'killed'
            return 'survived'
        finally:
            with open(path, 'w', encoding='utf-8') as out:
                out.write(original)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--target', action='append', required=True)
    parser.add_argument('--max', type=int, default=40, help='mutants per file (sampled)')
    parser.add_argument('--seed', type=int, default=1)
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--out', default=os.path.expanduser('~/.cache/split-mutation'))
    parser.add_argument('--conformance',
                        default=os.environ.get('SPLIT_CONFORMANCE_DIR') or
                        os.path.abspath(os.path.join(ROOT, '..', 'rust-client', 'conformance')),
                        help='conformance suite directory (default: $SPLIT_CONFORMANCE_DIR, else '
                             '../rust-client/conformance beside the checkout)')
    parser.add_argument('--cmake-arg', action='append', default=['-DSPLIT_DEVICE_PROFILE=ON'])
    args = parser.parse_args()
    if not os.path.isdir(args.conformance):
        parser.error('conformance suite not found at %s; pass --conformance' % args.conformance)

    deps = os.path.join(ROOT, 'build', '_deps')
    extra = list(args.cmake_arg)
    for name in ('nlohmann_json', 'pcre2', 'hiredis'):
        if os.path.isdir(os.path.join(deps, name + '-src')):
            extra.append('-DFETCHCONTENT_SOURCE_DIR_%s=%s' % (name.upper(), os.path.join(deps, name + '-src')))

    plan = []
    rng = random.Random(args.seed)
    for target in args.target:
        rel, tests = target.split('=', 1)
        conformance = tests.endswith('+conformance')
        tests = tests.replace('+conformance', '')
        names = test_names([t for t in tests.split(',') if t])
        lines, found = candidates(os.path.join(ROOT, rel))
        rng.shuffle(found)
        for line_no, name, mutated in found[:args.max]:
            plan.append((rel, lines, line_no, name, mutated, names, conformance))
    print('%d mutants in %d files, %d jobs' % (len(plan), len(args.target), args.jobs), flush=True)

    os.makedirs(args.out, exist_ok=True)
    workers = [Worker(i, args.out, args.conformance, extra) for i in range(args.jobs)]
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        list(pool.map(lambda w: w.prepare(), workers))
    # A failing test on the unmutated code would count every mutant as killed.
    baseline_timeout = 180
    for names, conformance in sorted({(tuple(p[5]), p[6]) for p in plan}):
        if names:
            result = run([os.path.join(workers[0].build, 'split_tests'), ','.join(names)], workers[0].build,
                         baseline_timeout)
            if result is None or result.returncode != 0:
                sys.exit(baseline_failure('the selected tests (%s)' % ','.join(names), result, baseline_timeout))
        if conformance:
            result = run([os.path.join(workers[0].build, 'split_conformance'), args.conformance],
                         workers[0].build, baseline_timeout)
            if result is None or result.returncode != 0:
                sys.exit(baseline_failure('the conformance suite', result, baseline_timeout))
    print('built; baseline passes; running', flush=True)

    free = list(workers)
    lock = threading.Lock()
    results = []
    started = time.time()

    def one(item):
        rel, lines, line_no, name, mutated, names, conformance = item
        with lock:
            worker = free.pop()
        try:
            outcome = worker.evaluate(rel, lines, line_no, mutated, names, conformance)
        finally:
            with lock:
                free.append(worker)
        entry = {'file': rel, 'line': line_no + 1, 'operator': name, 'original': lines[line_no].strip(),
                 'mutant': mutated.strip(), 'outcome': outcome}
        with lock:
            results.append(entry)
            done = len(results)
            if outcome == 'survived':
                print('SURVIVED %s:%d [%s]\n    %s\n -> %s' % (rel, line_no + 1, name, entry['original'],
                                                              entry['mutant']), flush=True)
            if done % 10 == 0:
                print('... %d/%d done in %d s' % (done, len(plan), time.time() - started), flush=True)

    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        list(pool.map(one, plan))

    with open(os.path.join(args.out, 'results.json'), 'w', encoding='utf-8') as out:
        json.dump(results, out, indent=1)
    print()
    for rel in sorted({r['file'] for r in results}):
        mine = [r for r in results if r['file'] == rel]
        valid = [r for r in mine if r['outcome'] != 'invalid']
        survived = [r for r in valid if r['outcome'] == 'survived']
        print('%-34s %3d mutants, %3d did not build, %3d killed, %3d survived (%.0f%% killed)' % (
            rel, len(mine), len(mine) - len(valid), len(valid) - len(survived), len(survived),
            100.0 * (len(valid) - len(survived)) / max(1, len(valid))))
    return 0


if __name__ == '__main__':
    sys.exit(main())
