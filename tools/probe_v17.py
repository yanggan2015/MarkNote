#!/usr/bin/env python3
"""MarkNote 1.7 probe: move into folder, dual pane, folder expand persistence.

The script owns the app lifecycle for the persistence part: it kills and
relaunches the exe, because "does the tree remember" can only be answered by a
second process.

usage:
  python probe_v17.py --port 8117 --root C:\\mn-v17 --exe build\\MarkNote.exe
"""
import argparse
import json
import os
import subprocess
import sys
import time
import urllib.error
import urllib.request

BASE = ""
PASS = 0
FAIL = 0

ROOT = ""
EXE = ""
PORT = 0


def call(path, body=None, timeout=10):
    data = json.dumps(body, ensure_ascii=False).encode("utf-8") if body is not None else None
    req = urllib.request.Request(BASE + path, data=data,
                                 headers={"Content-Type": "application/json"},
                                 method="POST" if data else "GET")
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read().decode("utf-8") or "{}")
        except Exception:
            return e.code, {}
    except Exception:
        return 0, {}


def state():
    return call("/state")[1].get("state", {})


def ctrl(cid):
    _, r = call("/ui-tree")
    for c in r.get("controls", []):
        if c.get("id") == cid:
            return c
    return {}


def act(cid, action, **kw):
    body = {"id": cid, "action": action}
    body.update(kw)
    return call("/action", body)


def labels():
    return ctrl("tree.notes").get("items", [])


def expanded_flags():
    return ctrl("tree.notes").get("items_expanded", [])


def expand_state(label):
    """0/1 for the exact tree label, None when the row is not visible."""
    names = labels()
    flags = expanded_flags()
    for i, n in enumerate(names):
        if n.strip() == label:
            return flags[i] if i < len(flags) else None
    return None


def wait_until(fn, timeout=8.0):
    end = time.time() + timeout
    while time.time() < end:
        if fn():
            return True
        time.sleep(0.12)
    return False


def check(name, cond, detail=""):
    global PASS, FAIL
    print(("[PASS] " if cond else "[FAIL] ") + name +
          ("  -> " + str(detail) if detail != "" else ""))
    if cond:
        PASS += 1
    else:
        FAIL += 1


def restart_app():
    os.system("taskkill /IM MarkNote.exe /F >nul 2>&1")
    time.sleep(0.9)
    subprocess.Popen([EXE, "--root=" + ROOT, "--ui-port=%d" % PORT],
                     cwd=os.path.dirname(os.path.abspath(EXE)))
    ok = wait_until(lambda: state().get("bridge_port") == PORT, 20)
    if ok:
        wait_until(lambda: len(labels()) > 0, 8)
    return ok


def main():
    global BASE, ROOT, EXE, PORT
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, required=True)
    ap.add_argument("--root", required=True)
    ap.add_argument("--exe", default=os.path.join(os.path.dirname(__file__), "..", "build", "MarkNote.exe"))
    a = ap.parse_args()
    PORT = a.port
    ROOT = os.path.abspath(a.root)
    EXE = os.path.abspath(a.exe)
    BASE = "http://127.0.0.1:%d" % PORT

    # preconditions created by the caller
    need = [os.path.join(ROOT, "v17A.md"), os.path.join(ROOT, "v17B.md"),
            os.path.join(ROOT, "v17归档"), os.path.join(ROOT, "v17层1", "v17层2"),
            os.path.join(ROOT, "v17层1", "v17层2", "v17深层.md"),
            os.path.join(ROOT, "v17层1", "v17浅.md")]
    if not all(os.path.exists(p) for p in need):
        print("[FAIL] preconditions missing under " + ROOT)
        return 2

    if not wait_until(lambda: state().get("bridge_port") == PORT, 20):
        print("[FAIL] bridge not reachable on %d" % PORT)
        return 2

    # ---- 1. state contract
    s = state()
    check("1. /state 新增 dual / current_path2 / dirty2",
          "dual" in s and s.get("dual") is False and
          s.get("current_path2") == "" and s.get("dirty2") is False,
          "dual=%r path2=%r" % (s.get("dual"), s.get("current_path2")))

    # ---- 2. tree sees the four notes
    ok = wait_until(lambda: "v17深层" in labels() and "v17浅" in labels(), 8)
    check("2. 树里能看到四篇笔记（含子目录）", ok, labels()[:8])

    # ---- 3. move a note into a folder through the same path drag uses
    act("tree.notes", "select", text="v17A")
    act("edit.movedest", "set_text", text="v17归档")
    code, _ = act("cmd.move_into", "click")
    moved = os.path.join(ROOT, "v17归档", "v17A.md")
    ok = wait_until(lambda: os.path.exists(moved) and
                    not os.path.exists(os.path.join(ROOT, "v17A.md")), 8)
    check("3. 移入文件夹：磁盘文件真的搬走", code == 200 and ok,
          "exists=%s old=%s" % (os.path.exists(moved),
                                os.path.exists(os.path.join(ROOT, "v17A.md"))))
    s = state()
    check("4. 移动后当前笔记路径跟着更新", "v17归档" in s.get("current_path", ""),
          s.get("current_path"))
    check("5. 移动后树上仍在（新位置）", "v17A" in labels(), labels()[:8])

    # ---- 4. move back with an absolute destination
    act("tree.notes", "select", text="v17A")
    act("edit.movedest", "set_text", text=ROOT)
    code, _ = act("cmd.move_into", "click")
    ok = wait_until(lambda: os.path.exists(os.path.join(ROOT, "v17A.md")), 8)
    check("6. 绝对路径作为目标也能移动（拖回根目录）", code == 200 and ok,
          "rootA=%s" % os.path.exists(os.path.join(ROOT, "v17A.md")))

    # ---- 5. dual pane
    act("tree.notes", "select", text="v17B")
    code, _ = act("cmd.dual_open", "click")
    ok = wait_until(lambda: state().get("dual") is True, 8)
    s = state()
    check("7. 在副栏打开第二篇（同一窗口）", code == 200 and ok and
          s.get("current_path2", "").endswith("v17B.md"),
          "dual=%r path2=%r" % (s.get("dual"), s.get("current_path2")))
    check("8. 副栏控件可见且已注册", ctrl("edit.markdown2").get("visible") is True,
          ctrl("edit.markdown2").get("visible"))
    txt = ctrl("edit.markdown2").get("text", "")
    check("9. 副栏载入了 B 的正文", "第二篇" in txt, txt[:30])

    # explicit save routing: turn autosave off so dirty2 can be observed
    act("chk.autosave", "uncheck")
    act("edit.markdown2", "set_text", text="# 副栏\n\n第二篇被改写")
    ok = wait_until(lambda: state().get("dirty2") is True, 4)
    check("10. 副栏编辑独立置脏（主栏不受影响）",
          ok and state().get("dirty") is False,
          "dirty=%r dirty2=%r" % (state().get("dirty"), state().get("dirty2")))
    act("edit.markdown2", "focus")
    time.sleep(0.2)
    act("btn.save", "click")
    ok = wait_until(lambda: state().get("dirty2") is False, 5)
    disk = ""
    try:
        with open(os.path.join(ROOT, "v17B.md"), "r", encoding="utf-8") as f:
            disk = f.read()
    except OSError:
        pass
    check("11. Ctrl+S 存的是有焦点的副栏", ok and "第二篇被改写" in disk,
          "dirty2=%r disk=%db" % (state().get("dirty2"), len(disk)))
    act("chk.autosave", "check")

    code, _ = act("cmd.dual", "click")
    ok = wait_until(lambda: state().get("dual") is False, 6)
    check("12. Ctrl+\\ 收起副栏（内容保留在磁盘）", code == 200 and ok and
          ctrl("edit.markdown2").get("visible") is False,
          "dual=%r visible=%r" % (state().get("dual"),
                                  ctrl("edit.markdown2").get("visible")))

    # ---- 6. folder expand state survives a restart
    act("tree.notes", "collapse", text="v17层2")     # normalize: a reused root may carry state
    time.sleep(0.3)
    check("13. 默认展开一层（v17层1 打开，v17层2 收起）",
          expand_state("v17层1") == 1 and expand_state("v17层2") == 0,
          "层1=%r 层2=%r" % (expand_state("v17层1"), expand_state("v17层2")))
    code, _ = act("tree.notes", "expand", text="v17层2")
    ok = wait_until(lambda: expand_state("v17层2") == 1, 5)
    check("14. 展开二层文件夹", code == 200 and ok and "v17深层" in labels(),
          "层2=%r items=%s" % (expand_state("v17层2"), labels()[-3:]))

    ok = restart_app()
    check("15. 重启后 bridge 恢复", ok, "port=%d" % PORT)
    check("16. 重启后二层文件夹仍是展开的（折叠状态持久化）",
          expand_state("v17层2") == 1 and "v17深层" in labels(),
          "层2=%r items=%s" % (expand_state("v17层2"), labels()[-3:]))

    act("tree.notes", "collapse", text="v17层2")
    ok = wait_until(lambda: expand_state("v17层2") == 0, 5)
    check("17. 收起二层文件夹", ok, "层2=%r" % expand_state("v17层2"))
    ok = restart_app()
    check("18. 重启后仍是收起的（不是每次启动都重开）",
          ok and expand_state("v17层2") == 0,
          "ok=%s 层2=%r" % (ok, expand_state("v17层2")))

    print("\nSUMMARY: %d passed, %d failed" % (PASS, FAIL))
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())

