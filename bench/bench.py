"""Start, memory and processor time of LitePad, Zed and VS Code with the same files. Windows, Python 3, no packages.

    python bench.py WORK_FOLDER path/to/LitePad.exe path/to/Zed.exe path/to/Code.exe [runs]

Every editor gets a fresh profile in WORK_FOLDER, without extensions, language servers, updates and telemetry; for LitePad
the last session is switched off in HKCU\\Software\\LitePad\\App. One start is not counted, then `runs` starts of each, in turns.
Close all three before. Each runs in a job object, so all of its processes are counted and none is left behind.

window  the first visible window          file   the title of a window names the file
calm    all of its processes used less than 5 % of one core for half a second (the start is over)
memory  private working set of all processes, 3 s after that       cpu  processor time spent until then
"""
import ctypes as C
import json
import os
import statistics
import subprocess
import sys
import time
import winreg
from ctypes import wintypes as W

k32 = C.WinDLL("kernel32", use_last_error=True)
u32 = C.WinDLL("user32", use_last_error=True)
dwm = C.WinDLL("dwmapi")
C.WinDLL("winmm").timeBeginPeriod(1)
for f in ("CreateJobObjectW", "OpenProcess"):
    getattr(k32, f).restype = W.HANDLE


class SI(C.Structure):
    _fields_ = [("cb", W.DWORD), ("r", W.LPWSTR), ("desk", W.LPWSTR), ("title", W.LPWSTR)] + [(n, W.DWORD) for n in "x y w h cx cy fill flags".split()] + \
               [("show", W.WORD), ("n2", W.WORD), ("p2", C.c_void_p), ("i", W.HANDLE), ("o", W.HANDLE), ("e", W.HANDLE)]


class PI(C.Structure):
    _fields_ = [("p", W.HANDLE), ("t", W.HANDLE), ("pid", W.DWORD), ("tid", W.DWORD)]


class Acc(C.Structure):
    _fields_ = [("user", C.c_int64), ("kernel", C.c_int64), ("a", C.c_int64), ("b", C.c_int64), ("faults", W.DWORD), ("total", W.DWORD), ("active", W.DWORD), ("term", W.DWORD)]


class Pids(C.Structure):
    _fields_ = [("n", W.DWORD), ("got", W.DWORD), ("ids", C.c_size_t * 256)]


class Mem(C.Structure):
    _fields_ = [("cb", W.DWORD), ("faults", W.DWORD)] + [(n, C.c_size_t) for n in "peak ws qpp qp qnp qn page peakpage private private_ws shared".split()]


ENUM = C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
JOB = W.HANDLE


def cpu(job):
    a = Acc()
    k32.QueryInformationJobObject(JOB(job), 1, C.byref(a), C.sizeof(a), None)
    return (a.user + a.kernel) / 1e4   # ms


def pids(job):
    p = Pids()
    k32.QueryInformationJobObject(JOB(job), 3, C.byref(p), C.sizeof(p), None)
    return set(p.ids[:p.got])


def windows(ids):
    out = []

    def one(h, _):
        pid = W.DWORD()
        u32.GetWindowThreadProcessId(h, C.byref(pid))
        if pid.value in ids and u32.IsWindowVisible(h):
            cloak, r, t = W.DWORD(), W.RECT(), C.create_unicode_buffer(300)
            dwm.DwmGetWindowAttribute(h, 14, C.byref(cloak), 4)
            u32.GetWindowRect(h, C.byref(r))
            if not cloak.value and r.right - r.left > 200 and r.bottom - r.top > 150:
                u32.InternalGetWindowText(h, t, 300)
                out.append((h, t.value))
        return True
    u32.EnumWindows(ENUM(one), 0)
    return out


def memory(ids):
    ws = private = 0
    for i in ids:
        h = k32.OpenProcess(0x1000, False, i)
        if not h:
            raise OSError("cannot read process %d" % i)
        m = Mem(cb=C.sizeof(Mem))
        if not k32.K32GetProcessMemoryInfo(W.HANDLE(h), C.byref(m), C.sizeof(m)):
            raise C.WinError(C.get_last_error())
        ws, private = ws + m.private_ws, private + m.private
        k32.CloseHandle(W.HANDLE(h))
    return ws / 2**20, private / 2**20


def run(cmd, name, probe=None):
    env = "".join("%s=%s\0" % v for v in os.environ.items() if not v[0].startswith(("ELECTRON", "VSCODE", "ZED", "NODE", "CLAUDE"))) + "\0"
    job = k32.CreateJobObjectW(None, None)
    si, pi = SI(flags=1, show=4), PI()   # shown without taking the keyboard, where the program respects it
    si.cb = C.sizeof(si)
    t0 = time.perf_counter()
    if not k32.CreateProcessW(None, C.create_unicode_buffer(subprocess.list2cmdline(cmd)), None, None, False, 0x404, C.create_unicode_buffer(env), None, C.byref(si), C.byref(pi)):
        raise C.WinError(C.get_last_error())
    k32.AssignProcessToJobObject(JOB(job), pi.p)
    k32.ResumeThread(pi.t)
    now = lambda: (time.perf_counter() - t0) * 1000
    res = {"window": None, "file": None, "calm": None}
    log, wins = [], []
    try:
        while now() < 40000:
            if res["file"] is None:
                wins = windows(pids(job))
                if wins and res["window"] is None:
                    res["window"] = now()
                if any(name in t for _, t in wins):
                    res["file"] = now()
            t = now()
            log.append((t, cpu(job)))
            while log[0][0] < t - 500:
                log.pop(0)
            if res["window"] and t > 500 and log[-1][0] - log[0][0] > 480 and log[-1][1] - log[0][1] < 25 and (res["file"] or t > 8000):
                res["calm"] = log[0][0]
                break
            time.sleep(.002 if res["file"] is None else .02)
        res["cpu"] = cpu(job)
        time.sleep(3)
        ids = pids(job)
        res["processes"] = len(ids)
        res["memory"], res["private"] = memory(ids)
        c = cpu(job)
        time.sleep(2)
        res["idle"] = (cpu(job) - c) / 20   # % of one core
        if probe:
            res.update(probe(job, windows(ids)))
        res["title"] = [t for _, t in windows(ids)]
        for h, _ in windows(ids):
            u32.PostMessageW(h, 0x10, 0, 0)
        end = time.time() + 3
        while pids(job) and time.time() < end:
            time.sleep(.05)
    finally:
        k32.TerminateJobObject(JOB(job), 1)
        for h in (pi.p, pi.t, job):
            k32.CloseHandle(W.HANDLE(h))
    time.sleep(.4)
    return res


def main():
    work, lite, zed, code = map(os.path.abspath, sys.argv[1:5])
    runs = int(sys.argv[5]) if len(sys.argv) > 5 else 5
    only = sys.argv[6].split(",") if len(sys.argv) > 6 else None
    os.makedirs(work, exist_ok=True)
    line = "static int value_%06d(int a, int b) { return a * %d + b; }  // line %d of the test file, nothing more\n"
    files = {}
    for key, name, count in (("small", "small.cpp", 200), ("4 MB", "medium.cpp", 43000), ("50 MB", "large.log", 0)):
        p = files[key] = os.path.join(work, name)
        if not os.path.exists(p):
            with open(p, "w", newline="\n") as f:
                if count:
                    f.writelines(line % (i, i % 97, i) for i in range(count))
                else:
                    f.writelines("2026-12-28 10:%02d:%02d.%03d INFO  worker-%d request %d done in %d ms, nothing to report\n"
                                 % (i // 60000 % 60, i // 1000 % 60, i % 1000, i % 8, i, i * 7 % 900) for i in range(620000))
    z, v = os.path.join(work, "zed"), os.path.join(work, "code")
    for p, s in ((os.path.join(z, "config", "settings.json"), {"auto_update": False, "restore_on_startup": "none", "disable_ai": True, "enable_language_server": False,
                                                               "telemetry": {"diagnostics": False, "metrics": False}, "auto_install_extensions": {"html": False}}),
                 (os.path.join(v, "User", "settings.json"), {"update.mode": "none", "telemetry.telemetryLevel": "off", "workbench.startupEditor": "none", "window.restoreWindows": "none",
                                                             "extensions.autoCheckUpdates": False, "extensions.autoUpdate": False, "workbench.enableExperiments": False, "chat.disableAIFeatures": True})):
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            json.dump(s, f)
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, r"Software\LitePad\App") as k:
        winreg.SetValueEx(k, "Restore", 0, winreg.REG_DWORD, 0)
    cmds = {"LitePad": [lite], "Zed": [zed, "--user-data-dir", z],
            "VS Code": [code, "--user-data-dir", v, "--extensions-dir", os.path.join(v, "ext"), "--disable-workspace-trust", "--skip-welcome", "--skip-release-notes", "--new-window"]}
    out = {}
    for key, path in files.items():
        if only and key not in only:
            continue
        for i in range(runs + 1):
            for e, c in cmds.items():
                r = run(c + [path], os.path.basename(path))
                print(key, e, "warm-up" if i == 0 else i, {a: round(b, 1) if isinstance(b, float) else b for a, b in r.items()}, flush=True)
                if i:
                    out.setdefault(key, {}).setdefault(e, []).append(r)
    with open(os.path.join(work, "result.json"), "w") as f:
        json.dump(out, f, indent=1)
    cols = ("window", "file", "calm", "cpu", "memory", "private", "processes", "idle")
    for key, es in out.items():
        print("\n%s\n%-9s" % (key, "") + "".join("%11s" % c for c in cols))
        for e, rs in es.items():
            print("%-9s" % e + "".join("%11s" % ("-" if any(r[c] is None for r in rs) else "%.1f" % statistics.median(r[c] for r in rs)) for c in cols))


if __name__ == "__main__":
    main()
