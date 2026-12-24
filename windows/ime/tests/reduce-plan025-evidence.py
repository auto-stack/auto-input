#!/usr/bin/env python3
"""Deterministic compact summary / manifest reducer for PLAN-025 evidence.

Given pre-run raw outputs in scratch (--work, --ab, --linux), writes compact
summaries, verbatim small logs, and manifest.json into --out. Never builds or
runs tests; pure read of --work/--ab/--linux and write to --out.
"""
import argparse
import hashlib
import json
import os
import shutil


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest().upper()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--work', required=True)
    ap.add_argument('--ab', required=True)
    ap.add_argument('--linux', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--reviewed-commit', default='')
    ap.add_argument('--review-landing-commit', default='')
    ap.add_argument('--fixture-log', default='r1-final-2.log')
    args = ap.parse_args()
    work, ab, lab, out = (os.path.abspath(x) for x in (args.work, args.ab, args.linux, args.out))
    os.makedirs(out, exist_ok=True)
    for name in os.listdir(out):
        fp = os.path.join(out, name)
        if os.path.isfile(fp):
            os.remove(fp)

    files_meta = {}

    def add_verbatim(dst_name, src_path):
        if not os.path.exists(src_path):
            return
        dst = os.path.join(out, dst_name)
        shutil.copyfile(src_path, dst)
        ssha = sha256(src_path)
        assert sha256(dst) == ssha
        files_meta[dst_name] = {
            'bytes': os.path.getsize(dst),
            'sources': [{'path': src_path, 'sha256': ssha}],
            'byte_identical_to_source': True,
        }

    def add_derived(dst_name, src_paths, obj):
        dst = os.path.join(out, dst_name)
        with open(dst, 'w', encoding='utf-8', newline='\n') as f:
            json.dump(obj, f, ensure_ascii=False, indent=2)
            f.write('\n')
        files_meta[dst_name] = {
            'bytes': os.path.getsize(dst),
            'sources': [{'path': p, 'sha256': sha256(p)} for p in src_paths if os.path.exists(p)],
            'note': 'Deterministic compact summary derived by reduce-plan025-evidence.py from listed sources; original SHA-256s index scratch files before cleanup.',
        }

    ident_path = os.path.join(ab, 'plan025-identity.json')
    ident = json.load(open(ident_path, encoding='utf-8-sig'))
    add_verbatim('plan025-identity.json', ident_path)
    add_verbatim('win-prepare.json', os.path.join(ab, 'prepare.json'))
    add_verbatim('win-fallback.json', os.path.join(ab, 'fallback', 'fallback.json'))
    add_verbatim('win-boundary.json', os.path.join(ab, 'boundary', 'boundary.json'))
    add_verbatim('win-latency-memory.json', os.path.join(ab, 'latency', 'latency-memory.json'))
    add_verbatim('latency-ac03-gate.json', os.path.join(ab, 'latency', 'latency-ac03-gate.json'))
    add_verbatim('win-latency-run-receipt.json', os.path.join(work, 'latency-run-receipt.json'))
    add_verbatim('win-latency-contention-round.json', os.path.join(work, 'latency-r1-contention', 'latency-memory.json'))
    add_verbatim('win-latency-round2-b2spike.json', os.path.join(work, 'latency-r2-cleanb1', 'latency-memory.json'))
    add_verbatim('win-latency-round2-run-receipt.json', os.path.join(work, 'latency-r2-cleanb1', 'run-receipt.json'))
    add_verbatim('chain-receipt.log', os.path.join(work, 'run025-chain.log'))

    mpath = os.path.join(ab, 'replay', 'matrix.json')
    m = json.load(open(mpath, encoding='utf-8-sig'))
    compact_rows = {}
    for sk, st in m['rows'].items():
        compact_rows[sk] = [{
            'id': r['id'], 'status': r['status'], 'text_rank': r['text_rank'], 'rank': r['rank'],
            'pool_index': r['pool_index'], 'target_group': r['target_group'],
            'movable_count': r['movable_count'], 'pool_count': r['pool_count'],
            'raw_scanned': r['raw_scanned'], 'termination': r['termination'],
            'rerankable': r['rerankable'], 'page_preserved': r['page_preserved'],
            'native_first': r['native_first'], 'view_first': r['view_first'],
            'view_rank': r['view_rank'], 'order_changed': r.get('order_changed', False),
            'neural_status': r.get('neural_status', ''), 'score_ms': r.get('score_ms', 0.0),
        } for r in st['pool']]
    add_derived('win-matrix-summary.json', [mpath], {
        'identity_head': m['identity_head'], 'selected_model': m['selected_model'],
        'runner_script_sha256': m['runner_script_sha256'],
        'historical_sentence_check': m['historical_sentence_check'],
        'expected_024_historical': m['expected_024_historical'],
        'historical_matches_024': m['historical_matches_024'],
        'collection_invariance': m['collection_invariance'],
        'state_metrics': m['state_metrics'], 'comparisons': m['comparisons'],
        'grammar_log_evidence': m['grammar_log_evidence'],
        'homophone_extra_table': m['homophone_extra_table'],
        'compact_rows': compact_rows,
    })

    # Protection regressions computed deterministically from matrix + commit rows.
    corpus = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../shared/tests/long-sentences.json'), encoding='utf-8'))
    id_e = {c['id']: c for c in corpus['cases']}

    def pass_native(row, e):
        if not row or e['form'] in ('raw', 'segmented', 'cancel') or e.get('op'):
            return None
        return (1 <= row['text_rank'] <= 5) if e.get('match') == 'text' else bool(row['top5_cover'])

    def pass_view(row, e):
        if not row or e['form'] in ('raw', 'segmented', 'cancel') or e.get('op'):
            return None
        return 1 <= row['view_rank'] <= 5

    def row_map(rows):
        return {r['id']: r for r in rows}

    prot = {}
    for kind in ('cold', 'learned'):
        ids = list(corpus['assertions']['cold_protected_ids']) + (list(corpus['assertions']['learned_only_ids']) if kind == 'learned' else [])
        mp = {g: row_map(m['rows'][f'{g}-{kind}']['pool']) for g in ('a', 'b', 'c', 'd')}
        entry = {}
        for name, bg, tg, fn in (('C_vs_A_native_pool', 'a', 'c', pass_native), ('D_vs_B_native_pool', 'b', 'd', pass_native),
                                 ('C_vs_A_view_slots', 'a', 'c', pass_view), ('D_vs_B_view_slots', 'b', 'd', pass_view)):
            reg = []
            comp = 0
            bpass = 0
            for pid in ids:
                bp = fn(mp[bg].get(pid), id_e[pid])
                if bp is None:
                    continue
                comp += 1
                if bp:
                    bpass += 1
                if bp and not fn(mp[tg].get(pid), id_e[pid]):
                    reg.append(pid)
            entry[name] = {'comparable_pool_ids': comp, 'base_pass_count': bpass, 'new_failures': reg}
        prot[kind] = entry

    add_derived('win-protection-summary.json', [mpath], {'protection_pool_and_view': prot})

    cpath = os.path.join(ab, 'commit', 'commit-matrix.json')
    if os.path.exists(cpath):
        cm_full = json.load(open(cpath, encoding='utf-8-sig'))
        states_s = {}
        for k, st in cm_full['states'].items():
            states_s[k] = {
                'native_commit_success': st['native_commit_success'],
                'native_commit_confirm_sum': st['native_commit_confirm_sum'],
                'top1_policy_success': st['top1_policy_success'],
                'top1_policy_total': st['top1_policy_total'],
                'top1_policy_confirm_sum_on_success': st['top1_policy_confirm_sum_on_success'],
                'top1_policy_selected_failures': st['top1_policy_selected_failures'],
                'max_native_case_seconds': st['max_native_case_seconds'],
                'max_policy_case_seconds': st['max_policy_case_seconds'],
                'policy_cases': [{
                    'id': r['id'], 'success': r['attempts'][0]['success'],
                    'confirmations': r['attempts'][0]['confirmations'],
                    'selected': r['attempts'][0].get('selected'),
                    'neural_status': r['attempts'][0].get('neural_status'),
                } for r in st['top1_policy_rows']],
            }
        add_derived('win-commit-summary.json', [cpath], {'identity_head': cm_full['identity_head'], 'states': states_s})

    # Warm-key summary computed directly from raw per-case boundary logs (traceable via hashes).
    bdir = os.path.join(ab, 'boundary')
    bhash_sources = []
    wk = {}
    for name in sorted(os.listdir(bdir)) if os.path.isdir(bdir) else []:
        if not name.endswith('.log') or name.endswith('.stderr'):
            continue
        parts = name[:-4].split('-')
        if len(parts) < 3 or parts[0] not in ('a', 'b', 'c', 'd'):
            continue
        g = parts[0]
        mode = 'boundary-remote' if parts[1] == 'boundary' and parts[2] == 'remote' else 'boundary'
        fp = os.path.join(bdir, name)
        vals = []
        for line in open(fp, encoding='utf-8-sig', errors='replace'):
            if line.startswith('QUALITY_ROW '):
                r = json.loads(line[12:])
                if 'warm_key_p50_ms' in r:
                    vals.append((r['warm_key_p50_ms'], r['warm_key_p95_ms']))
        if vals:
            bhash_sources.append(fp)
            key = f'{g}-{mode}'
            wk.setdefault(key, []).extend(vals)
    wk_sum = {k: {'samples_rows': len(v), 'max_p50_ms': round(max(x[0] for x in v), 3),
                  'max_p95_ms': round(max(x[1] for x in v), 3)} for k, v in sorted(wk.items())}
    add_derived('win-warm-key-summary.json', bhash_sources, {'per_group': wk_sum})

    selp = os.path.join(work, 'model-selection-result.json')
    if os.path.exists(selp):
        seld = json.load(open(selp, encoding='utf-8-sig'))
        add_derived('model-selection-summary.json', [selp], {
            k: {kk: vv for kk, vv in v.items() if kk not in ('per_case', 'raw_rows')}
            for k, v in seld.items() if isinstance(v, dict)
        })

    ctp = os.path.join(work, 'ct2-offline-summary.json')
    if os.path.exists(ctp):
        ctd = json.load(open(ctp, encoding='utf-8-sig'))
        for cfg in ctd['beam_configs'].values():
            cfg['rows'] = [{k: v for k, v in r.items() if k != 'display_preview'} for r in cfg.get('rows', [])]
        add_derived('ct2-offline-summary.json', [ctp], ctd)

    for fname, p in [
        ('fixture-identity-stale.log', os.path.join(work, args.fixture_log)),
        ('fixture-identity-stale-pass2.log', os.path.join(work, 'final-neural-2.log')),
        ('fixture-ai-foreground.log', os.path.join(work, 'final-ai-foreground.log')),
        ('fixture-regressions.log', os.path.join(work, 'final-regress.log')),
        ('segment-pipe-binding-rerun.log', os.path.join(work, 'segment-pipe-binding-rerun.log')),
        ('fixture-regressions-earlier-clean.log', os.path.join(work, 'r1-regress.log')),
        ('final-privacy-audit.txt', os.path.join(work, 'final-privacy-audit.txt')),
        ('fixture-owner-fault-timeout.log', os.path.join(ab, 'fallback', 'owner-fault-timeout.log')),
        ('fixture-owner-fault-corrupt.log', os.path.join(ab, 'fallback', 'owner-fault-corrupt.log')),
        ('ce-cross-page-counterexample.log', os.path.join(work, 'ce-test-results.log')),
        ('owner-lat-standalone-quiet.log', os.path.join(work, 'r1-owner-lat.log')),
        ('latency-r1-b-run3-shared.log', os.path.join(work, 'latency-r1-contention', 'b-run3-shared.log')),
        ('latency-r1-c-run1-shared.log', os.path.join(work, 'latency-r1-contention', 'c-run1-shared.log')),
        ('final-owner-lat-r2.log', os.path.join(work, 'final-owner-lat-r2.log')),
    ]:
        add_verbatim(fname, p)

    # Allow overriding fixture log via env for flexibility.
    custom_fl = os.environ.get('PLAN025_FIXTURE_LOG')
    if custom_fl and os.path.exists(custom_fl):
        add_verbatim('fixture-identity-stale.log', custom_fl)

    lrp = os.path.join(lab, 'linux-results.json')
    if os.path.exists(lrp):
        lrd = json.load(open(lrp, encoding='utf-8-sig'))
        lr_summary = {k: v for k, v in lrd.items() if k != 'states'}
        compact_lr = {}
        for sk, st in lrd['states'].items():
            compact_lr[sk] = [
                {k: r[k] for k in ('id', 'status', 'text_rank', 'cover_rank', 'view_rank', 'pool_index',
                                   'target_group', 'pool_count', 'movable_count', 'rerankable',
                                   'order_changed', 'page_preserved', 'neural_status', 'score_ms',
                                   'mapped_gram', 'rss_mb', 'peak_rss_mb') if k in r}
                for r in st['rows']
            ]
        lr_summary['compact_rows'] = compact_lr
        add_derived('linux-ab-summary.json', [lrp], lr_summary)
    for name in ('ctest-spec-regex.log', 'ctest-neural-core.log', 'linux-binary-sha256.txt'):
        add_verbatim('linux-' + name, os.path.join(lab, name))

    for fname in sorted(os.listdir(work)):
        if fname.startswith('host-') and fname.endswith('.log'):
            add_verbatim(fname, os.path.join(work, fname))
    hr_path = os.path.join(work, 'win-host-receipt.json')
    if os.path.exists(hr_path):
        hr = json.load(open(hr_path, encoding='utf-8-sig'))
        add_derived('win-host-receipt.json', [hr_path], hr)

    uv_path = os.path.join(work, 'unverified_scope.json')
    unverified = json.load(open(uv_path, encoding='utf-8')) if os.path.exists(uv_path) else []

    manifest = {
        'note': 'PLAN-025 durable folded evidence. Files marked byte_identical_to_source are byte-identical copies; derived summaries are reproducible from committed windows/ime/tests/reduce-plan025-evidence.py given the original sources indexed by SHA-256 here (scratch removed at delete-at-merge).',
        'identities': {
            'plan_revision': 2,
            'base_commit': '324af9c8a9699768021e837b32a57079bb6e219d',
            'final_code_commit': 'ccb02a2f4295babf5d6dadb838a1e15c9b9194e1',
            'latency_runner_commit': 'd0d55e307198902b024477e8e3bdfa634abfbb8c',
            'product_cpp_lua_unchanged_since_ccb02a2': True,
            'reviewed_commit': args.reviewed_commit,
            'review_landing_commit': args.review_landing_commit,
            'reducer_script_sha256': sha256(os.path.abspath(__file__)),
            'selected_model': ident.get('selected_model'),
            'neural_model_sha256': ident.get('neural_model_sha256'),
            'grammar_model_sha256': ident.get('grammar_model_sha256'),
            'ort_lib_sha256': ident.get('ort_lib_sha256'),
            'binary_sha256': ident.get('files', {}),
            'staged_host_ime_dll_sha256': sha256(os.path.join(work, 'win-ime-build', 'autoime_ime.dll')) if os.path.exists(os.path.join(work, 'win-ime-build', 'autoime_ime.dll')) else '',
            'fixture_exe_sha256': sha256(os.path.join(work, 'win-ime-build', 'autoime_fixture.exe')) if os.path.exists(os.path.join(work, 'win-ime-build', 'autoime_fixture.exe')) else '',
            'host_smoke_script_sha256': sha256(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'run-plan025-host.ps1')),
        },
        'unverified_scope': unverified,
        'files': files_meta,
    }
    with open(os.path.join(out, 'manifest.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(manifest, f, ensure_ascii=False, indent=2)
        f.write('\n')
    print('FOLDED', len(files_meta), 'files to', out)


if __name__ == '__main__':
    main()
