import ctypes, subprocess, time
from ctypes import wintypes as W
u = ctypes.windll.user32
u.WindowFromPoint.argtypes, u.WindowFromPoint.restype, u.GetAncestor.restype, u.FindWindowW.restype, u.GetForegroundWindow.restype = [W.POINT], W.HWND, W.HWND, W.HWND, W.HWND
NAMES = ["MIXER", "PLUG0", "PLUG1", "OTHER"]
hs = lambda: {n: u.FindWindowW("FrontTry", n) for n in NAMES}
def order():
    out = []
    @ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
    def each(h, _):
        for n, x in H.items():
            if x == h: out.append(n + ("*" if u.GetWindowLongW(h, -20) & 8 else ""))
        return True
    u.EnumWindows(each, 0); return " ".join(out)
def click(x, y): u.SetCursorPos(x, y); time.sleep(.05); u.mouse_event(2,0,0,0,0); u.mouse_event(4,0,0,0,0); time.sleep(.4)
def seen(n):
    r = W.RECT(); u.GetWindowRect(H[n], ctypes.byref(r)); p = W.POINT(r.right - 20, r.bottom - 20)
    return u.GetAncestor(u.WindowFromPoint(p), 2) == H[n]
def hide_term():
    @ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
    def each(h, _):
        k = ctypes.create_unicode_buffer(99); u.GetClassNameW(h, k, 99)
        if "CASCADIA" in k.value or "Console" in k.value: u.ShowWindow(h, 6)
        return True
    u.EnumWindows(each, 0)
WAYS = "bringtotop toggle setfg alt+setfg attach minrestore topmost top hide-topmost-show hide-show".split()
for kind in ("topmost", "owned", "plain"):
    for where in ("other", "mixer"):
        for w, way in enumerate(WAYS):
            hide_term()
            a = subprocess.Popen(["try\\front.exe", kind]); time.sleep(.7)
            b = subprocess.Popen(["try\\front.exe", "other"]) if where == "other" else None; time.sleep(.7)
            H = hs(); H = {k: v for k, v in H.items() if v}
            start = order(); click(900, 600); clicked = order()
            res = []
            for k in (0, 1, 0):
                u.PostMessageW(H["MIXER"], 0x8000 + w, k, 0); time.sleep(.4)
                res.append(f"{'SEEN' if seen('PLUG%d' % k) else 'no'}[{order()}]"); click(900, 600)
            print(f"{kind:8} click {where:6} {way:18} start[{start}] clicked[{clicked}] " + " ".join(res), flush=True)
            a.kill(); b and b.kill(); time.sleep(.2)
