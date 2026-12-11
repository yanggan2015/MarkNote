#!/usr/bin/env python3
"""MarkNote 1.9.1 视图条 / 只读视图回归。

前置：MarkNote.exe --root=<root> --ui-port=<port>
检查四按钮显式切换、只读视图隐藏且禁用格式工具、
重复点击当前视图不会切换、启动工作区不串到旧目录。
"""
import argparse
import json
import os
import sys
import time
import urllib.request
import urllib.error

PORT = 0
ROOT = ""
BASE = ""
passed = 0
failed = 0


def call(path):
    try:
        with urllib.request.urlopen(BASE + path, timeout=4) as r:
            return r.status, json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read().decode("utf-8"))
        except Exception:
            return e.code, {}
    except Exception:
        return 0, {}


def state():
    return call("/state")[1].get("state", {})


def controls():
    return {c["id"]: c for c in call("/ui-tree")[1].get("controls", [])}


def act(cid, action, **kw):
    body = dict(id=cid, action=action)
    body.update(kw)
    req = urllib.request.Request(BASE + "/action", data=json.dumps(body).encode(),
                                 headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=4) as r:
            return r.status, json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read().decode("utf-8"))
        except Exception:
            return e.code, {}


def wait_until(fn, timeout=5.0):
    end = time.time() + timeout
    while time.time() < end:
        try:
            if fn():
                return True
        except Exception:
            pass
        time.sleep(0.1)
    return False


def check(name, ok, detail=""):
    global passed, failed
    if ok:
        passed += 1
        print("[PASS] " + name + ("  -> " + str(detail) if detail else ""))
    else:
        failed += 1
        print("[FAIL] " + name + ("  -> " + str(detail) if detail else ""))


def main():
    global PORT, ROOT, BASE
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, required=True)
    ap.add_argument("--root", required=True)
    a = ap.parse_args()
    PORT = a.port
    ROOT = os.path.abspath(a.root)
    BASE = "http://127.0.0.1:%d" % PORT

    if not wait_until(lambda: state().get("bridge_port") == PORT, 20):
        print("[FAIL] bridge not reachable on %d" % PORT)
        return 2

    # 0. 新 --root 不允许显示旧工作区正文
    s = state()
    cur = s.get("current_path", "")
    check("0. 启动工作区不串旧目录",
          cur == "" or os.path.abspath(cur).lower().startswith(ROOT.lower()),
          "current=%r root=%r" % (cur, ROOT))

    # 1. 四个显式按钮存在、可见、不重叠
    c = controls()
    ids = ["btn.view_edit", "btn.view_split", "btn.view_preview", "btn.view_render"]
    ok = all(i in c and c[i].get("visible") for i in ids)
    rects = [c[i]["rect"] for i in ids] if ok else []
    gap_ok = all(rects[i + 1][0] >= rects[i][2] for i in range(3)) if ok else False
    check("1. 编辑/分栏/纯文本/渲染四个按钮可见且不重叠",
          ok and gap_ok,
          [c[i].get("text") if i in c else None for i in ids] + [rects])

    # 2. 四个按钮各自到达对应视图
    want = [("btn.view_edit", "editor"), ("btn.view_split", "split"),
            ("btn.view_preview", "preview"), ("btn.view_render", "rendered")]
    for cid, mode in want:
        code, _ = act(cid, "click")
        ok = code == 200 and wait_until(lambda: state().get("view_mode") == mode, 4)
        check("2. %s -> %s" % (cid, mode), ok,
              "http=%s mode=%r" % (code, state().get("view_mode")))

    # 3. 渲染视图：格式按钮不可见、禁用，点击不修改源码
    before = state().get("chars")
    act("btn.view_render", "click")
    wait_until(lambda: state().get("view_mode") == "rendered", 3)
    c = controls()
    hidden = (not c.get("btn.fmt_h1", {}).get("visible", True) and
              not c.get("btn.image_menu", {}).get("visible", True) and
              not c.get("btn.fmt_h1", {}).get("enabled", True))
    code, _ = act("btn.fmt_h1", "click")
    time.sleep(0.4)
    after = state().get("chars")
    check("3. 渲染视图格式按钮隐藏/禁用，点击返回 409 且不改正文",
          hidden and code == 409 and before == after,
          "hidden=%r http=%s chars=%r->%r" % (hidden, code, before, after))

    # 4. 纯文本视图同样锁定格式工具
    act("btn.view_preview", "click")
    wait_until(lambda: state().get("view_mode") == "preview", 3)
    c = controls()
    hidden = (not c.get("btn.fmt_h1", {}).get("visible", True) and
              not c.get("btn.image_menu", {}).get("visible", True))
    check("4. 纯文本视图格式按钮隐藏",
          hidden and state().get("view_mode") == "preview",
          "mode=%r hidden=%r" % (state().get("view_mode"), hidden))

    # 5. 编辑/分栏恢复格式工具
    for cid, mode in (("btn.view_edit", "editor"), ("btn.view_split", "split")):
        act(cid, "click")
        wait_until(lambda: state().get("view_mode") == mode, 3)
        c = controls()
        ok = c.get("btn.fmt_h1", {}).get("visible") and c.get("btn.fmt_h1", {}).get("enabled")
        check("5. %s 恢复格式工具" % mode, ok,
              "visible=%r enabled=%r" % (c.get("btn.fmt_h1", {}).get("visible"),
                                         c.get("btn.fmt_h1", {}).get("enabled")))

    # 6. 再次点击当前视图保持幂等
    act("btn.view_split", "click")
    act("btn.view_split", "click")
    check("6. 重复点击当前视图保持 split", state().get("view_mode") == "split",
          state().get("view_mode"))

    print("\nSUMMARY: %d passed, %d failed" % (passed, failed))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
