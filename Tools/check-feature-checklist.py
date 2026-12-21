#!/usr/bin/env python3
"""Check that the feature inventory retains the original names and priorities."""
import argparse
from collections import Counter
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
PRIORITY_ROW = re.compile(r'^\| (P[0-3]) \| (.*?) \|$')
CHECKLIST_ROW = re.compile(r'^\| (P[0-3]) \| (.*?) \| (I|P|M|E|\?|B) \| (.+) \|$')
SUMMARY_ROW = re.compile(r'^\| (P[0-3]|All) \| (\d+) \| (\d+) \| (\d+) \| (\d+) \| (\d+) \| (\d+) \| (\d+) \|$')
EXPECTED_PRIORITIES = {'P0': 44, 'P1': 68, 'P2': 97, 'P3': 100}


def load_rows(path, pattern):
    category = None
    rows = []
    for line in path.read_text(encoding='utf-8').splitlines():
        if line.startswith('## '):
            category = line[3:]
        match = pattern.fullmatch(line)
        if match and category:
            rows.append((category, *match.groups()))
    return rows


def validate(priorities, checklist):
    original = load_rows(priorities, PRIORITY_ROW)
    actual = load_rows(checklist, CHECKLIST_ROW)
    errors = []
    old_keys = [(c, p, name) for c, p, name in original]
    new_keys = [(c, p, name) for c, p, name, _, _ in actual]
    for label, keys in [('original', old_keys), ('checklist', new_keys)]:
        duplicates = [key for key, count in Counter(keys).items() if count != 1]
        if duplicates:
            errors.append(f'{label} has duplicates: {duplicates}')
    missing = set(old_keys) - set(new_keys)
    extra = set(new_keys) - set(old_keys)
    if missing:
        errors.append(f'missing or changed category/name/priority: {sorted(missing)}')
    if extra:
        errors.append(f'extra or changed category/name/priority: {sorted(extra)}')
    if len(set(c for c, *_ in original)) != 16 or len(original) != 309:
        errors.append('original must contain 309 rows in 16 categories')
    if Counter(p for _, p, _ in original) != EXPECTED_PRIORITIES:
        errors.append('original priority totals do not match the 309-entry baseline')
    counts = Counter((p, s) for _, p, _, s, _ in actual)
    summaries = {}
    for line in checklist.read_text(encoding='utf-8').splitlines():
        m = SUMMARY_ROW.fullmatch(line)
        if m:
            if m[1] in summaries:
                errors.append(f'duplicate summary for {m[1]}')
            summaries[m[1]] = tuple(map(int, m.groups()[1:]))
    statuses = ('I', 'P', 'M', 'E', '?', 'B')
    for priority in (*EXPECTED_PRIORITIES, 'All'):
        values = tuple(sum(counts[p, status] for p in EXPECTED_PRIORITIES if priority in (p, 'All')) for status in statuses)
        expected = (*values, sum(values))
        if summaries.get(priority) != expected:
            errors.append(f'{priority} summary: {summaries.get(priority)} != {expected}')
    return errors, counts


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--priorities', type=Path, default=ROOT / 'docs/feature-priorities.md')
    parser.add_argument('--checklist', type=Path, default=ROOT / 'docs/feature-checklist.md')
    args = parser.parse_args()
    errors, counts = validate(args.priorities, args.checklist)
    if errors:
        print('\n'.join(errors), file=sys.stderr)
        return 1
    print('309 original category/name/priority pairs verified; no duplicates or omissions.')
    for p in EXPECTED_PRIORITIES:
        print(p, ' '.join(f'{s}={counts[p, s]}' for s in ('I', 'P', 'M', 'E', '?', 'B')))
    return 0


if __name__ == '__main__':
    sys.exit(main())
