#!/usr/bin/env python3
"""MarkNote 1.10 text-format probe.

The app must already be running on --port with --root pointing at a disposable
directory. This script writes only inside that directory.

usage: python probe_formats.py --port 8098 --root C:\\mn-formats
"""
import argparse
import glob
import json
import os
import sys
import time
import urllib.error
import urllib.request

BASE = ""
ROOT = ""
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
        try:
            return e.code, json.loads(e.read().decode("utf-8"))
        except Exception:
            return e.code, {}


def state():
    return call("/state")[1].get("state", {})


def controls():
    return {c["id"]: c for c in call("/ui-tree")[1].get("controls", [])}


def act(cid, action, **kw):
    body = {"id": cid, "action": action}
    body.update(kw)
    return call("/action", body)


def labels():
    return controls().get("tree.notes", {}).get("items", [])


def wait_until(fn, timeout=5.0):
    end = time.time() + timeout
    while time.time() < end:
        if fn():
            return True
        time.sleep(0.12)
    return False


def check(name, cond, detail=""):
    global PASS, FAIL
    print(("[PASS] " if cond else "[FAIL] ") + name +
          ("  -> " + str(detail) if detail else ""))
    if cond:
        PASS += 1
    else:
        FAIL += 1


def write(name, text):
    with open(os.path.join(ROOT, name), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def main():
    global BASE, ROOT
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, required=True)
    ap.add_argument("--root", required=True)
    a = ap.parse_args()
    ROOT = os.path.abspath(a.root)
    BASE = "http://127.0.0.1:%d" % a.port
    os.makedirs(ROOT, exist_ok=True)

    # Disposable fixture: one file per family, plus binaries that must stay out.
    for p in glob.glob(os.path.join(ROOT, "*")):
        if os.path.isfile(p):
            os.remove(p)
    trash = os.path.join(ROOT, ".trash")
    if os.path.isdir(trash):
        for p in glob.glob(os.path.join(trash, "*")):
            if os.path.isfile(p):
                os.remove(p)
    write("a.md", "# A\n\nMarkdown 正文。\n")
    write("b.txt", "纯文本正文\n第二行\n")
    write("c.json", '{"k": 1, "name": "MarkNote"}\n')
    write("d.py", 'print("hello")\n')
    write("e.html", "<h1>网页标题</h1><p>正文</p><script>alert(1)</script>\n")
    write("x.pdf", "not a real pdf\n")
    write("x.docx", "not a real docx\n")

    if not wait_until(lambda: call("/ping")[0] == 200, 10):
        print("[FAIL] bridge not reachable")
        return 2

    # Reset to the documented default: Markdown only.
    act("cmd.fmt_reset", "click")
    time.sleep(0.6)
    s = state()
    check("F1 默认只显示 Markdown", int(s.get("formats", "0")) == 15 and s.get("note_count") == 1,
          "formats=%r notes=%r" % (s.get("formats"), s.get("note_count")))
    check("F2 默认树里只有 Markdown 笔记", "a" in labels() and "b.txt" not in labels(),
          labels()[:8])

    # The bridge exposes the same menu commands as stable hidden buttons.
    c = controls()
    need = ["cmd.fmt_md", "cmd.fmt_text", "cmd.fmt_data", "cmd.fmt_web",
            "cmd.fmt_code", "cmd.fmt_doc", "cmd.fmt_all", "cmd.fmt_reset"]
    check("F3 八条格式菜单命令已注册", all(x in c for x in need),
          "missing=%s" % [x for x in need if x not in c])

    act("cmd.fmt_text", "click")
    ok = wait_until(lambda: "b.txt" in labels() and state().get("note_count") == 2)
    check("F4 勾选纯文本后目录出现 .txt", ok,
          "notes=%r items=%s" % (state().get("note_count"), labels()[:10]))

    act("tree.notes", "select", text="b.txt")
    time.sleep(0.4)
    s = state()
    check("F5 打开 .txt 识别为纯文本", s.get("format") == "纯文本" and s.get("current_path", "").endswith("b.txt"),
          "format=%r path=%r" % (s.get("format"), s.get("current_path")))

    act("btn.view_preview", "click")
    time.sleep(0.4)
    c = controls()
    check("F6 纯文本预览保留原文而不是按 Markdown 解析",
          "纯文本正文" in (c.get("preview.content", {}).get("text") or ""),
          (c.get("preview.content", {}).get("text") or "")[:40])

    # Title is still the file name, but non-Markdown extension must survive.
    act("btn.view_edit", "click")
    act("lbl.title", "set_text", text="改名")
    act("cmd.title_commit", "click")
    ok = wait_until(lambda: state().get("current_path", "").endswith("改名.txt"))
    check("F7 改标题保留 .txt 扩展名", ok and os.path.exists(os.path.join(ROOT, "改名.txt")),
          state().get("current_path"))
    check("F8 改名后树里显示带扩展名的条目", "改名.txt" in labels(), labels()[:10])

    # A display filter must not close the currently open document.
    act("cmd.fmt_reset", "click")
    time.sleep(0.5)
    s = state()
    status = controls().get("lbl.status", {}).get("text", "")
    check("F9 隐藏当前格式时仍保留打开的文档并说明原因",
          s.get("current_path", "").endswith("改名.txt") and "当前文档" in status,
          "status=%r path=%r" % (status, s.get("current_path")))

    act("cmd.fmt_data", "click")
    ok = wait_until(lambda: "c.json" in labels() and state().get("note_count") == 2)
    check("F10 数据与配置组显示 .json", ok, labels()[:10])
    act("tree.notes", "select", text="c.json")
    time.sleep(0.4)
    s = state()
    check("F11 JSON 识别与状态栏格式名", s.get("format") == "JSON",
          "format=%r" % s.get("format"))

    act("cmd.fmt_web", "click")
    ok = wait_until(lambda: "e.html" in labels() and state().get("note_count") == 3)
    check("F12 网页与样式组显示 .html", ok, labels()[:12])
    act("tree.notes", "select", text="e.html")
    time.sleep(0.4)
    act("btn.view_render", "click")
    time.sleep(0.8)
    s = state()
    check("F13 HTML 可进入渲染视图", s.get("format") == "HTML" and s.get("view_mode") == "rendered",
          "format=%r mode=%r" % (s.get("format"), s.get("view_mode")))

    act("cmd.fmt_code", "click")
    ok = wait_until(lambda: "d.py" in labels() and state().get("note_count") == 4)
    check("F14 编程代码组显示 .py", ok, labels()[:14])

    act("cmd.fmt_all", "click")
    time.sleep(0.5)
    items = labels()
    check("F15 全部文本格式包含 5 个文本文件，排除 PDF/DOCX",
          state().get("note_count") == 5 and "x.pdf" not in items and "x.docx" not in items,
          "notes=%r items=%s" % (state().get("note_count"), items[:16]))

    # Search must see the newly enabled text family.
    act("cmd.fmt_reset", "click")
    act("cmd.fmt_text", "click")
    act("edit.search", "set_text", text="纯文本正文")
    act("btn.search", "click")
    ok = wait_until(lambda: state().get("search_hits") == 1)
    check("F16 搜索覆盖已启用的 .txt 正文", ok,
          "hits=%r items=%s" % (state().get("search_hits"), labels()[:6]))
    act("edit.search", "set_text", text="")
    act("btn.search", "click")

    act("cmd.fmt_reset", "click")
    time.sleep(0.4)
    check("F17 恢复仅 Markdown 后目录收敛", state().get("note_count") == 1,
          "notes=%r items=%s" % (state().get("note_count"), labels()[:8]))

    print("\nSUMMARY: %d passed, %d failed" % (PASS, FAIL))
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
