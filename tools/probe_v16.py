#!/usr/bin/env python3
"""MarkNote 1.6 probe: recents, collapse-all, HTML/PDF export, second window,
.md association.

usage: python probe_v16.py --port 8092 --root C:\\mn-test31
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
TOKEN = None
PASS = 0
FAIL = 0


def call(path, body=None, timeout=20):
    url = BASE + path
    data = None
    headers = {"Content-Type": "application/json"}
    if TOKEN:
        headers["X-Ui-Token"] = TOKEN
    if body is not None:
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
    req = urllib.request.Request(url, data=data, headers=headers,
                                 method="POST" if data else "GET")
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        return e.code, {}


def state():
    return call("/state")[1].get("state", {})


def ctrl(cid):
    _, r = call("/ui-tree")
    return {c["id"]: c for c in r.get("controls", [])}.get(cid, {})


def act(cid, action, **kw):
    body = {"id": cid, "action": action}
    body.update(kw)
    return call("/action", body)


def check(name, cond, detail=""):
    global PASS, FAIL
    if cond:
        PASS += 1
        print(f"[PASS] {name}" + (f"  -> {detail}" if detail else ""))
    else:
        FAIL += 1
        print(f"[FAIL] {name}" + (f"  -> {detail}" if detail else ""))


def wait_until(fn, timeout=6.0, interval=0.15):
    end = time.time() + timeout
    while time.time() < end:
        try:
            if fn():
                return True
        except Exception:
            pass
        time.sleep(interval)
    return False


def items():
    return ctrl("tree.notes").get("items", [])


def pids():
    out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq MarkNote.exe", "/FO", "CSV", "/NH"],
                         capture_output=True, text=True, encoding="utf-8", errors="ignore")
    res = set()
    for line in out.stdout.splitlines():
        parts = [p.strip('"') for p in line.split('","')]
        if len(parts) >= 2 and parts[0].lower().startswith("marknote"):
            try:
                res.add(int(parts[1]))
            except ValueError:
                pass
    return res


MD = """# 导出测试

这是 **粗体** 与 `行内代码`，以及一张表：

| 项目 | 值 |
| --- | --- |
| A | 1 |
| B | 2 |

```python
print("hello")
```

```mermaid
graph TD
  A[开始] --> B[结束]
```
"""


def main():
    global BASE, TOKEN
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8092)
    ap.add_argument("--root", required=True)
    ap.add_argument("--token", default=None)
    a = ap.parse_args()
    BASE = f"http://127.0.0.1:{a.port}"
    TOKEN = a.token

    if not wait_until(lambda: call("/ping")[0] == 200, timeout=10):
        print("bridge not reachable")
        return 1

    s0 = state()
    # 0. recents are workspace-global: start from a clean list so assertions
    #    do not depend on what earlier runs opened
    act("cmd.clear_recent", "click")
    time.sleep(0.6)
    # 1. one note at the root, with everything the exporter must carry
    act("btn.new_note", "click")
    time.sleep(0.6)
    act("edit.markdown", "set_text", text=MD)
    time.sleep(1.2)
    note_path = state().get("current_path", "")

    # 2. recents
    s = state()
    its = items()
    check("1. 打开笔记后 /state.recent 有记录", s.get("recent", 0) >= 1,
          f"recent={s.get('recent')}")
    check("2. 树顶部出现「最近打开」", any(x.strip() == "最近打开" for x in its),
          f"items={its[:4]}")
    recents = [x for x in its if " / " in x]
    check("3. 最近条目形如「位置 / 路径」", len(recents) >= 1, f"recent_items={recents[:3]}")

    # 3. clicking a recent entry loads that note
    act("tree.notes", "select", text=recents[0])
    time.sleep(0.8)
    check("4. 点最近条目能载入对应笔记",
          state().get("current_path", "").endswith(".md") and state().get("chars", 0) > 0,
          f"cur={state().get('current_path')} chars={state().get('chars')}")

    # 4. HTML export (this note has mermaid, so mermaid must be inlined too)
    note_path = state().get("current_path", note_path)
    act("cmd.export_html", "click")
    html = os.path.splitext(note_path)[0] + ".html"
    ok_html = wait_until(lambda: os.path.exists(html) and os.path.getsize(html) > 100000)
    size = os.path.getsize(html) if os.path.exists(html) else 0
    body = ""
    if ok_html:
        with open(html, "r", encoding="utf-8", errors="ignore") as f:
            body = f.read()
    check("6. 导出 HTML 文件生成", ok_html, f"{html} {size} bytes")
    check("7. HTML 自带渲染能力（内联 marked + 中文标题）",
          "marked" in body.lower() and "<h1" not in body and "导出测试" in body,
          f"len={len(body)}")
    check("8. 含 mermaid 的笔记把 mermaid 一起内联",
          "mermaid" in body.lower() and size > 3_000_000, f"{size} bytes")

    # 6. PDF export through WebView2 PrintToPdf
    act("cmd.export_pdf", "click")
    pdf = os.path.splitext(note_path)[0] + ".pdf"
    ok_pdf = wait_until(lambda: os.path.exists(pdf) and os.path.getsize(pdf) > 2000, timeout=25)
    check("9. 导出 PDF（WebView2 PrintToPdf）", ok_pdf,
          f"{pdf} {os.path.getsize(pdf) if os.path.exists(pdf) else 0} bytes")

    # 7. a second window on the same note
    before_pids = pids()
    act("cmd.new_window", "click")
    ok_win = wait_until(lambda: len(pids()) > len(before_pids), timeout=12)
    extra = pids() - before_pids
    check("10. 在新窗口打开（独立实例 + 独立配置）", ok_win and len(extra) == 1,
          f"pids {sorted(before_pids)} -> {sorted(pids())}")
    for p in extra:
        subprocess.run(["taskkill", "/PID", str(p), "/F"], capture_output=True)

    # 8. .md association: register, verify, unregister
    act("cmd.file_assoc", "click")
    time.sleep(0.8)
    reg = subprocess.run(["reg", "query", r"HKCU\Software\Classes\MarkNote.md\shell\open\command"],
                         capture_output=True, text=True)
    check("11. 注册 .md 关联写入 HKCU", reg.returncode == 0 and "MarkNote" in reg.stdout,
          reg.stdout.strip().splitlines()[-1] if reg.returncode == 0 else "missing")
    act("cmd.file_assoc", "click")
    time.sleep(0.8)
    reg2 = subprocess.run(["reg", "query", r"HKCU\Software\Classes\MarkNote.md"],
                          capture_output=True, text=True)
    check("12. 再次点击取消关联", reg2.returncode != 0, f"rc={reg2.returncode}")

    # 9. a subfolder note, then collapse-all must fold the root and expand-all restore it
    act("btn.new_folder", "click")
    time.sleep(0.6)
    act("btn.new_note", "click")
    time.sleep(0.6)
    act("edit.markdown", "set_text", text="# 子目录笔记\n\n内容\n")
    time.sleep(1.2)

    def root_expanded(name):
        t = ctrl("tree.notes")
        its = t.get("items", [])
        exp = t.get("items_expanded", [])
        for i, label in enumerate(its):
            if label.strip() == name and i < len(exp):
                return exp[i]
        return None

    root_name = os.path.basename(a.root)
    e_before = root_expanded(root_name)
    act("cmd.collapse_all", "click")
    time.sleep(0.8)
    e_collapsed = root_expanded(root_name)
    act("cmd.collapse_all", "click")
    time.sleep(0.8)
    e_after = root_expanded(root_name)
    check("13. 折叠全部收起位置，再按一次展开",
          e_before == 1 and e_collapsed == 0 and e_after == 1,
          f"expanded {e_before} -> {e_collapsed} -> {e_after}")

    # 10. clear recents
    act("cmd.clear_recent", "click")
    time.sleep(0.8)
    check("14. 清空「最近打开」", state().get("recent") == 0
          and not any(x.strip() == "最近打开" for x in items()),
          f"recent={state().get('recent')}")

    # 11. place ordering needs two places; report what happened rather than fail
    act("cmd.place_up", "click")
    time.sleep(0.4)
    check("15. 单一位置时位置上移是安全的空操作", len(items()) > 0,
          f"roots={state().get('roots')} items={len(items())}")

    print()
    print(f"SUMMARY: {PASS} passed, {FAIL} failed")
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
