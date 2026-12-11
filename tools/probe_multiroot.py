#!/usr/bin/env python3
"""Multi-place workspace probe.

Expects the app started like:
  MarkNote.exe --root=C:\\mn-multi\\A --root=C:\\mn-multi\\B --file=C:\\mn-multi-extra\\散落笔记.md --ui-port=8141

Checks: several places in one tree, search across all of them, a lone .md that
lives outside every folder, and "remove from list" keeping the folder on disk.
"""
import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.request

BASE = ""
PASS = 0
FAIL = 0


def call(path, body=None, timeout=10):
    data = json.dumps(body, ensure_ascii=False).encode("utf-8") if body is not None else None
    req = urllib.request.Request(BASE + path, data=data,
                                 headers={"Content-Type": "application/json"},
                                 method="POST" if data else "GET")
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read().decode("utf-8") or "{}")


def state():
    return call("/state")[1].get("state", {})


def items():
    _, r = call("/ui-tree")
    for c in r.get("controls", []):
        if c.get("id") == "tree.notes":
            return c.get("items", [])
    return []


def act(cid, action, **kw):
    body = {"id": cid, "action": action}
    body.update(kw)
    return call("/action", body)


def wait_until(fn, timeout=6.0):
    end = time.time() + timeout
    while time.time() < end:
        if fn():
            return True
        time.sleep(0.12)
    return False


def check(name, cond, detail=""):
    global PASS, FAIL
    print(("[PASS] " if cond else "[FAIL] ") + name + ("  -> " + str(detail) if detail else ""))
    if cond:
        PASS += 1
    else:
        FAIL += 1


def main():
    global BASE
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8141)
    ap.add_argument("--dirA", default=r"C:\mn-multi\A")
    ap.add_argument("--dirB", default=r"C:\mn-multi\B")
    ap.add_argument("--lone", default=r"C:\mn-multi-extra\散落笔记.md")
    a = ap.parse_args()
    BASE = f"http://127.0.0.1:{a.port}"

    s = state()
    check("1. 三个位置同时在线（两个目录 + 一个散落的 .md）",
          s.get("roots") == 3 and s.get("note_count") == 3,
          f"roots={s.get('roots')} notes={s.get('note_count')}")
    it = items()
    check("2. 目录树一层就是各个位置", all(any(k in x for x in it) for k in ("A", "B", "散落笔记")),
          f"items={it[:8]}")

    # search must span every place, not just the first one
    act("edit.search", "set_text", text="B笔记")
    act("btn.search", "click")
    ok = wait_until(lambda: state().get("search_hits", 0) >= 1)
    hit_items = items()
    check("3. 搜索跨位置（命中第二个位置里的笔记）", ok and any("B" in x for x in hit_items),
          f"hits={state().get('search_hits')} items={hit_items[:4]}")

    act("edit.search", "set_text", text="散落")
    act("btn.search", "click")
    ok = wait_until(lambda: state().get("search_hits", 0) >= 1)
    check("4. 搜索能找到工作区之外的单个文件", ok, f"hits={state().get('search_hits')}")

    act("edit.search", "set_text", text="")
    act("btn.search", "click")
    time.sleep(0.4)

    # open the lone file straight from the tree
    act("tree.notes", "select", text="散落笔记")
    ok = wait_until(lambda: state().get("current_path", "").endswith("散落笔记.md"))
    check("5. 选中散落文件即可编辑", ok and state().get("chars", 0) > 0,
          f"path={state().get('current_path')} chars={state().get('chars')}")

    # remove a whole place from the list: files must stay
    act("tree.notes", "select", text="A")
    time.sleep(0.3)
    act("cmd.remove_list", "click")
    time.sleep(0.6)
    s6 = state()
    it6 = items()
    check("6. 移除一个目录位置（磁盘目录保留）",
          s6.get("roots") == 2 and os.path.isdir(a.dirA) and not any(x.strip() == "A" for x in it6),
          f"roots={s6.get('roots')} A_exists={os.path.isdir(a.dirA)}")

    # the remaining places still work
    act("tree.notes", "select", text="散落笔记")
    ok = wait_until(lambda: state().get("chars", 0) > 0)
    check("7. 移除后其余位置不受影响", ok, f"chars={state().get('chars')}")

    print()
    print(f"SUMMARY: {PASS} passed, {FAIL} failed")
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
