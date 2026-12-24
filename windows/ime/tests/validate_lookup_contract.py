import json, os, sys, time

PW_SCOPES = {'password', 'pin', 'readonly', 'disabled'}

# Same set as autoime::IsLookupWhitespace (windows/engine/lookup_contract.cpp).
WHITESPACE = ({*range(0x09, 0x0E), 0x20, 0x85, 0xA0, 0x1680, 0x2028, 0x2029, 0x202F,
               0x205F, 0x3000} | set(range(0x2000, 0x200B)))


def is_blank(text):
    return all(ord(ch) in WHITESPACE for ch in text)


def validate_request(r, meta, allowed_sources=None):
    srcs = set(allowed_sources if allowed_sources is not None else meta['initial_sources'])
    if not isinstance(r, dict):
        return False, 'invalid_request'
    if r.get('version') != meta['interface_version']:
        return False, 'version_mismatch'
    if not isinstance(r.get('request_id'), str) or not r['request_id']:
        return False, 'invalid_request_id'
    t = r.get('text')
    if not isinstance(t, str):
        return False, 'invalid_request'
    if is_blank(t):
        return False, 'empty_input'
    if r.get('source') not in srcs:
        return False, 'unknown_source'
    if len(t.encode('utf-8')) > meta['max_utf8_bytes']:
        return False, 'too_large'
    return True, 'ok'


def _valid_citation_item(it):
    if not isinstance(it, dict):
        return False
    if not it.get('entry_id') or not it.get('category') or not it.get('headword'):
        return False
    s = it.get('source')
    if not isinstance(s, dict):
        return False
    return bool(s.get('source_id') and s.get('resource_id') and s.get('resource_version') and s.get('locator'))


def validate_response_body(raw_or_obj, expected_request_id, meta):
    try:
        obj = json.loads(raw_or_obj) if isinstance(raw_or_obj, str) else raw_or_obj
    except Exception:
        return 'invalid_response', []
    if not isinstance(obj, dict):
        return 'invalid_response', []
    if obj.get('version') != meta['interface_version']:
        return 'version_mismatch', []
    if obj.get('request_id') != expected_request_id or not expected_request_id:
        return 'invalid_response', []
    st = obj.get('status')
    items = obj.get('items')
    if st in ('unauthorized', 'version_mismatch', 'timeout'):
        return st, []
    if st == 'invalid_input':
        return 'invalid_request', []
    if st == 'source_unavailable':
        return 'source_unavailable', []
    if st == 'not_found':
        return ('not_found', []) if items == [] else ('invalid_response', [])
    if st != 'ok' or not isinstance(items, list):
        return 'invalid_response', []
    if len(items) == 0:
        return 'not_found', []
    if len(items) > meta['max_results']:
        return 'invalid_response', []
    if not all(_valid_citation_item(x) for x in items):
        return 'invalid_response', []
    return 'hit', items


def evaluate_selection(case):
    if case['restricted_kind']:
        return False, 'restricted_target'
    if case['action'] == 'direct_shortcut' and is_blank(case['selected']):
        return False, 'empty_selection'
    if len(case['selected'].encode('utf-8')) > 512:
        return False, 'too_large'
    return True, 'ok'


class StaleLookupGate:
    def __init__(self):
        self.active = False
        self.session = 0
        self.request_id = ''
        self.source = ''
        self.query_generation = 0
        self.focus_generation = 0
        self.consumed = False

    def begin(self, session, request_id, source, generation):
        self.active = True
        self.session = session
        self.request_id = request_id
        self.source = source
        self.query_generation = generation
        self.focus_generation = generation
        self.consumed = False
        return False

    def close(self):
        self.active = False
        self.consumed = True
        return False

    def set_generation(self, g):
        self.focus_generation = g
        return False

    def response(self, session, request_id, source, generation):
        if (not self.active or self.consumed or session != self.session or
                request_id != self.request_id or source != self.source or
                generation != self.query_generation or generation != self.focus_generation):
            return False
        self.consumed = True
        return True


def main():
    default_path = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'shared', 'tests', 'quick-lookup-contract.json'))
    mpath = sys.argv[1] if len(sys.argv) > 1 else default_path
    meta = json.load(open(mpath, encoding='utf-8'))
    t0 = time.perf_counter()
    checks = 0
    fails = 0

    def ck(cond, label):
        nonlocal checks, fails
        checks += 1
        if not cond:
            fails += 1
            print('FAIL', label)

    for rc in meta['request_cases']:
        allowed, reason = validate_request(rc['request'], meta)
        ck(allowed == rc['allowed_local'] and reason == rc['reason'], f"req {rc['id']} got {(allowed, reason)} exp {(rc['allowed_local'], rc['reason'])}")

    for sc in meta['selection_cases']:
        allowed, reason = evaluate_selection(sc)
        ck(allowed == sc['allowed'] and reason == sc['reason'], f"sel {sc['id']} got {(allowed, reason)}")

    for rc in meta['response_cases']:
        body = rc['raw_body'] if 'raw_body' in rc else rc['body']
        st, items = validate_response_body(body, rc['request_id'], meta)
        ck(st == rc['expect_status'] and len(items) == rc['expect_items'], f"resp {rc['id']} got {(st, len(items))}")

    for gc in meta['stale_gate_cases']:
        g = StaleLookupGate()
        outs = []
        for ev in gc['events']:
            op = ev['op']
            # expect_apply lists one outcome per event; only `response` can be True.
            if op == 'begin':
                outs.append(g.begin(ev['session'], ev['request_id'], ev['source'], ev['generation']))
            elif op == 'close':
                outs.append(g.close())
            elif op == 'generation':
                outs.append(g.set_generation(ev['generation']))
            elif op == 'response':
                outs.append(g.response(ev['session'], ev['request_id'], ev['source'], ev['generation']))
        ck(outs == gc['expect_apply'], f"stale {gc['id']} got {outs} exp {gc['expect_apply']}")

    for fc in meta['focus_return_cases']:
        got = fc['original_focus_valid'] and fc['foreground_is_lookup_on_close'] and not fc['user_switched_elsewhere']
        ck(got == fc['expect_return_focus'], f"focus {fc['id']}")

    ms = (time.perf_counter() - t0) * 1000.0
    print(f'LOOKUP_FIXTURE_VALIDATION checks={checks} failures={fails} wall_ms={ms:.3f}')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
