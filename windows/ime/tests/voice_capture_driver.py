# PLAN-027 worker-level capture driver (explicit script lane, no compilation).
# Maps one Channel block via raw offsets (avoids c_char-array field proxies),
# marks ONLY that handle inheritable, launches prebuilt autoime_voice.exe
# --capture <handle>, polls observable fields, and records cancel-to-release
# latency, partial preview activity and final text. No audio written to disk.
import argparse, ctypes, ctypes.wintypes as wt, json, os, struct, subprocess, sys, time

kernel32 = ctypes.windll.kernel32
kernel32.CreateFileMappingW.restype = wt.HANDLE
kernel32.CreateFileMappingW.argtypes = [wt.HANDLE, ctypes.c_void_p, wt.DWORD, wt.DWORD, wt.DWORD, wt.LPCWSTR]
kernel32.MapViewOfFile.restype = ctypes.c_void_p
kernel32.MapViewOfFile.argtypes = [wt.HANDLE, wt.DWORD, wt.DWORD, wt.DWORD, ctypes.c_size_t]
kernel32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
kernel32.UnmapViewOfFile.restype = wt.BOOL
kernel32.CloseHandle.argtypes = [wt.HANDLE]
kernel32.CloseHandle.restype = wt.BOOL
kernel32.GetTickCount.restype = wt.DWORD

OFF_STOP = 0
OFF_SAMPLES = 4
OFF_RECORDING = 12
OFF_HEARTBEAT = 16
OFF_TEXT = 20
OFF_DEVICE_HELD = 4116
OFF_SESSION_ID = 4120
OFF_ENABLE_STREAM = 4124
OFF_MODEL_KIND = 4128
OFF_USE_HOTWORDS = 4132
OFF_PREHEAT = 4136
OFF_PARTIAL_SEQ = 4140
OFF_PREHEAT_MS = 4148
OFF_DECODE_MS = 4152
OFF_PARTIAL_TEXT = 4156
OFF_HOTWORDS = 8252
OFF_CANCEL = 8764
OFF_SIM_ACTIVE = 8768
MAP_SIZE = 8772


class SECURITY_ATTRIBUTES(ctypes.Structure):
    _fields_ = [('nLength', wt.DWORD), ('lpSecurityDescriptor', ctypes.c_void_p), ('bInheritHandle', wt.BOOL)]


def wr32(addr, off, value):
    b = struct.pack('<i', int(value) & 0xFFFFFFFF if value >= 0 else value)
    ctypes.memmove(ctypes.c_void_p(addr + off), ctypes.c_char_p(b), 4)


def rd32(addr, off):
    return struct.unpack('<i', ctypes.string_at(ctypes.c_void_p(addr + off), 4))[0]


def rd_bytes(addr, off, size):
    tmp = (ctypes.c_ubyte * size)()
    ctypes.memmove(tmp, ctypes.c_void_p(addr + off), size)
    return bytes(tmp)


def run_capture(args):
    sa = SECURITY_ATTRIBUTES(ctypes.sizeof(SECURITY_ATTRIBUTES), None, True)
    hmap = kernel32.CreateFileMappingW(wt.HANDLE(-1), ctypes.byref(sa), 0x04,
                                      0, MAP_SIZE, None)
    if not hmap:
        raise OSError('CreateFileMappingW failed')
    addr = kernel32.MapViewOfFile(hmap, 0x0002, 0, 0, MAP_SIZE)
    if not addr:
        kernel32.CloseHandle(hmap)
        raise OSError('MapViewOfFile failed')
    try:
        ctypes.memset(ctypes.c_void_p(addr), 0, MAP_SIZE)
        wr32(addr, OFF_SESSION_ID, 1001)
        wr32(addr, OFF_ENABLE_STREAM, 1 if args.stream else 0)
        wr32(addr, OFF_MODEL_KIND, args.model_kind)
        wr32(addr, OFF_USE_HOTWORDS, 1 if args.hotwords else 0)
        wr32(addr, OFF_PREHEAT, 1 if args.preheat else 0)
        wr32(addr, OFF_HEARTBEAT, int(kernel32.GetTickCount()))
        hw_bytes = args.hotwords.encode('utf-8')[:480]
        if hw_bytes:
            hw_block = hw_bytes + b'\x00' * (512 - len(hw_bytes))
            ctypes.memmove(ctypes.c_void_p(addr + OFF_HOTWORDS), ctypes.c_char_p(hw_block), 512)

        env = os.environ.copy()
        if args.sim_wav:
            env['AUTOIME_VOICE_SIM_WAV'] = args.sim_wav
            env['AUTOIME_VOICE_SIM_STEP_MS'] = str(args.step_ms)
        else:
            env.pop('AUTOIME_VOICE_SIM_WAV', None)

        exe = os.path.join(args.cwd, 'autoime_voice.exe')
        cmd = [exe, '--capture', str(int(hmap))]
        t_start = time.perf_counter()
        proc = subprocess.Popen(cmd, cwd=args.cwd, env=env, close_fds=False,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        out_info = {
            'mode': 'sim_wav' if args.sim_wav else 'real_winmm',
            'cancel_at_ms': None, 'released_ms': None, 'exit_ms': None,
            'exit_code': None, 'final_text': '', 'max_partial_seq': 0,
            'partial_sample': '', 'recording_seen': False,
            'hotwords_wiped_in_channel': None,
        }
        cancelled = False
        t_cancel = None
        release_at = None
        deadline = t_start + args.timeout_s
        while time.perf_counter() < deadline:
            rc = proc.poll()
            wr32(addr, OFF_HEARTBEAT, int(kernel32.GetTickCount()))
            rec = rd32(addr, OFF_RECORDING)
            dev_held = rd32(addr, OFF_DEVICE_HELD)
            pseq = rd32(addr, OFF_PARTIAL_SEQ)
            if rec:
                out_info['recording_seen'] = True
                if out_info['hotwords_wiped_in_channel'] is None:
                    out_info['hotwords_wiped_in_channel'] = all(
                        b == 0 for b in rd_bytes(addr, OFF_HOTWORDS, 512))
            if pseq > out_info['max_partial_seq'] and pseq > 0:
                out_info['max_partial_seq'] = int(pseq)
                if not out_info['partial_sample']:
                    raw_p = rd_bytes(addr, OFF_PARTIAL_TEXT, 512).split(b'\x00', 1)[0]
                    out_info['partial_sample'] = raw_p.decode('utf-8', 'replace')
            if args.cancel_when_recording and not cancelled and rec:
                cancelled = True
                t_cancel = time.perf_counter()
                out_info['cancel_at_ms'] = round((t_cancel - t_start) * 1000, 3)
                wr32(addr, OFF_CANCEL, 1)
                wr32(addr, OFF_STOP, 1)
            if cancelled and release_at is None and (not rec) and (not dev_held):
                release_at = time.perf_counter()
                out_info['released_ms'] = round((release_at - t_cancel) * 1000, 3)
            if rc is not None:
                out_info['exit_ms'] = round((time.perf_counter() - t_start) * 1000, 3)
                break
            time.sleep(0.005)

        timed_out = proc.poll() is None
        if timed_out:
            proc.kill()
        out_b, err_b = proc.communicate(timeout=10)
        out_info['exit_code'] = int(proc.returncode)
        out_info['timed_out'] = bool(timed_out)
        out_info['device_held_end'] = int(rd32(addr, OFF_DEVICE_HELD))
        out_info['recording_end'] = int(rd32(addr, OFF_RECORDING))
        out_info['samples'] = int(rd32(addr, OFF_SAMPLES))
        out_info['worker_decode_ms'] = int(rd32(addr, OFF_DECODE_MS))
        out_info['worker_preheat_ms'] = int(rd32(addr, OFF_PREHEAT_MS))
        out_info['sim_active'] = int(rd32(addr, OFF_SIM_ACTIVE))
        raw_txt = rd_bytes(addr, OFF_TEXT, 4096).split(b'\x00', 1)[0]
        if proc.returncode == 0:
            out_info['final_text'] = raw_txt.decode('utf-8', 'replace')
        else:
            out_info['text_nonempty_on_error'] = len(raw_txt) > 0
        out_info['stderr_metrics'] = err_b.decode('utf-8', 'replace').strip()[-400:]
        return out_info
    finally:
        kernel32.UnmapViewOfFile(ctypes.c_void_p(addr))
        kernel32.CloseHandle(hmap)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--cwd', required=True)
    ap.add_argument('--sim-wav', default='')
    ap.add_argument('--step-ms', type=int, default=4)
    ap.add_argument('--model-kind', type=int, default=0)
    ap.add_argument('--hotwords', default='')
    ap.add_argument('--stream', action='store_true')
    ap.add_argument('--preheat', action='store_true')
    ap.add_argument('--cancel-when-recording', action='store_true')
    ap.add_argument('--timeout-s', type=float, default=20.0)
    args = ap.parse_args()
    info = run_capture(args)
    json.dump(info, sys.stdout, ensure_ascii=False)
    sys.stdout.write('\n')
    return 0


if __name__ == '__main__':
    sys.exit(main())
