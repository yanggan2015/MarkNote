#!/usr/bin/env python3
"""Title = file name probe: Ctrl+N lands in the title, Enter renames the .md.

Start MarkNote first, e.g.:
  build\\MarkNote.exe --root=C:\\mn-title-probe --ui-port=8162
  py -3 tools\\probe_title.py --port 8162 --root C:\\mn-title-probe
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
    data = None
    headers = {"Content-Type": "application/json"}
    if body is not None:
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
    req = urllib.request.Request(BASE + path, data=data, headers=headers,
                                 method="POST" if data else "GET")
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        return e.code, {"raw": e.read().decode("utf-8", "replace")}


def state():
    _, r = call("/state")
    return r.get("state", {})


def controls():
    _, r = call("/ui-tree")
    return {c["id"]: c for c in r.get("controls", [])}


def act(cid, action, **kw):
    body = {"id": cid, "action": action}
    body.update(kw)
    code, r = call("/action", body)
    return code, r


def wait_until(fn, timeout=6.0):
    end = time.time() + timeout
    while time.time() < end:
        try:
            if fn():
                return True
        except Exception:
            pass
        time.sleep(0.12)
    return False


def check(name, ok, detail=""):
    global PASS, FAIL
    if ok:
        PASS += 1
        print(f"  PASS  {name}")
    else:
        FAIL += 1
        print(f"  FAIL  {name}  {detail}")


def stem(path):
    name = os.path.basename(path or "")
    return name[:-3] if name.lower().endswith(".md") else name


def main():
    global BASE
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8162)
    ap.add_argument("--root", default=r"C:\mn-title-probe")
    a = ap.parse_args()
    BASE = f"http://127.0.0.1:{a.port}"

    if not wait_until(lambda: call("/ping")[0] == 200, timeout=10):
        print("bridge not reachable")
        return 1

    # 1. the title is an editable field, not a read-only label
    c = controls().get("lbl.title", {})
    check("1. 标题控件是可编辑 textbox", c.get("role") == "textbox"
          and c.get("class") == "Edit" and "set_text" in c.get("actions", []),
          f"role={c.get('role')} class={c.get('class')}")

    # 2. new note starts from a default name and focuses/selects the title
    before = state().get("note_count", 0)
    act("btn.new_note", "click")
    ok = wait_until(lambda: state().get("note_count", 0) == before + 1
                    and state().get("current_path", "").endswith("未命名笔记.md"))
    s = state()
    check("2. Ctrl+N 的默认文档名是 未命名笔记.md", ok, s.get("current_path", ""))
    check("3. 标题框显示默认名", controls().get("lbl.title", {}).get("text") == "未命名笔记",
          f"title={controls().get('lbl.title', {}).get('text')}")

    # 4. typing a title and committing renames the file
    old = state().get("current_path", "")
    act("lbl.title", "set_text", text="标题甲")
    act("cmd.title_commit", "click")
    ok = wait_until(lambda: state().get("current_path", "").endswith("标题甲.md"))
    new = state().get("current_path", "")
    check("4. 改标题即改文件名", ok and os.path.exists(new) and not os.path.exists(old),
          f"{old} -> {new}")
    items = controls().get("tree.notes", {}).get("items", [])
    check("5. 目录树立即显示新标题", ok and any("标题甲" in x for x in items),
          f"items={items[:6]}")

    # 6. duplicate names are suffixed instead of overwriting
    act("btn.new_note", "click")
    wait_until(lambda: state().get("current_path", "").endswith("未命名笔记.md"))
    act("lbl.title", "set_text", text="标题甲")
    act("cmd.title_commit", "click")
    ok = wait_until(lambda: state().get("current_path", "").endswith("标题甲 2.md"))
    check("6. 同名标题自动加序号，不覆盖", ok, state().get("current_path", ""))

    # 7. Windows illegal characters are replaced, file still creatable
    act("lbl.title", "set_text", text='非法/名:字*?"<>|')
    act("cmd.title_commit", "click")
    ok = wait_until(lambda: "非法" in stem(state().get("current_path", "")))
    base = stem(state().get("current_path", ""))
    bad = set('\\/:*?"<>|')
    check("7. 非法文件名字符被安全替换", ok and not (set(base) & bad)
          and os.path.exists(state().get("current_path", "")),
          f"name={base}")

    # 8. blank title falls back to the default name
    act("btn.new_note", "click")
    wait_until(lambda: state().get("current_path", "").endswith("未命名笔记.md"))
    act("lbl.title", "set_text", text="")
    act("cmd.title_commit", "click")
    ok = wait_until(lambda: stem(state().get("current_path", "")).startswith("未命名笔记"))
    check("8. 清空标题回落到默认名", ok, stem(state().get("current_path", "")))

    # 9. Windows reserved device names are made safe before MoveFile
    act("btn.new_note", "click")
    wait_until(lambda: state().get("current_path", "").endswith("未命名笔记.md"))
    act("lbl.title", "set_text", text="CON")
    act("cmd.title_commit", "click")
    ok = wait_until(lambda: stem(state().get("current_path", "")) == "CON-")
    check("9. Windows 保留名 CON 自动变 CON-", ok,
          stem(state().get("current_path", "")))

    # 10. dual pane: title edits the active pane, not always the primary one
    act("tree.notes", "select", text="标题甲")
    time.sleep(0.4)
    act("cmd.dual", "click")
    ok = wait_until(lambda: state().get("dual") is True
                    and bool(state().get("current_path2")))
    s = state()
    p1 = s.get("current_path", "")
    p2 = s.get("current_path2", "")
    check("10. 双栏打开两篇不同文档", ok and p1 and p2 and p1.lower() != p2.lower(),
          f"{p1} | {p2}")
    act("edit.markdown2", "focus")
    time.sleep(0.35)
    focused_title = controls().get("lbl.title", {}).get("text")
    check("11. 焦点在副栏时标题框显示副栏文档", focused_title == stem(p2),
          f"title={focused_title} expected={stem(p2)}")
    act("lbl.title", "set_text", text="副栏标题")
    act("cmd.title_commit", "click")
    ok = wait_until(lambda: state().get("current_path2", "").endswith("副栏标题.md"))
    s = state()
    check("12. 改副栏标题只重命名副栏", ok and s.get("current_path") == p1
          and s.get("current_path2", "").endswith("副栏标题.md"),
          f"primary={s.get('current_path')} secondary={s.get('current_path2')}")

    print(f"\n{TOTAL} checks: {PASS} passed, {FAIL} failed")
    return 0 if FAIL == 0 else 1


TOTAL = 12
if __name__ == "__main__":
    sys.exit(main())
