#!/usr/bin/env python3
"""Data-safety probe for MarkNote 1.9.3.

Start the app against a throw-away workspace:
  build\\MarkNote.exe --root=C:\\mn-safety --ui-port=8194
  py -3 tools\\probe_safety.py --port 8194 --root C:\\mn-safety
"""
import argparse
import glob
import json
import os
import stat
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
    return call("/state")[1].get("state", {})


def controls():
    return {c["id"]: c for c in call("/ui-tree")[1].get("controls", [])}


def act(cid, action, **kw):
    body = {"id": cid, "action": action}
    body.update(kw)
    return call("/action", body)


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


def read_text(path):
    with open(path, "r", encoding="utf-8-sig", errors="replace") as f:
        return f.read()


def write_text(path, text):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def note_files(root):
    return sorted(glob.glob(os.path.join(root, "*.md")))


def main():
    global BASE
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, required=True)
    ap.add_argument("--root", required=True)
    args = ap.parse_args()
    BASE = f"http://127.0.0.1:{args.port}"
    root = os.path.abspath(args.root)
    os.makedirs(root, exist_ok=True)

    # Repeatable fixture, but only inside the explicitly supplied test root.
    for p in note_files(root):
        os.remove(p)
    trash = os.path.join(root, ".trash")
    if os.path.isdir(trash):
        for p in glob.glob(os.path.join(trash, "*")):
            os.remove(p)

    st = state()
    check("S0 clean workspace", st.get("note_count") == 0, st)
    act("btn.new_note", "click")
    wait_until(lambda: state().get("current_path", "").endswith("未命名笔记.md"))
    first = state().get("current_path", "")
    check("S1 default note created", first.endswith("未命名笔记.md"), first)

    act("edit.markdown", "set_text", text="第一页未保存内容")
    time.sleep(0.1)
    act("btn.new_note", "click")
    wait_until(lambda: state().get("current_path", "").endswith("未命名笔记 2.md"))
    st = state()
    check("S2 new note is empty, not a copy of the previous buffer",
          st.get("chars") == 0 and st.get("dirty") is False,
          f"chars={st.get('chars')} dirty={st.get('dirty')}")
    check("S3 previous unsaved content was saved before Ctrl+N",
          "第一页未保存内容" in read_text(first), read_text(first))

    second = st.get("current_path", "")
    act("edit.markdown", "set_text", text="删除前未保存内容")
    time.sleep(0.1)
    act("btn.delete", "click")
    wait_until(lambda: state().get("current_path", "") == "")
    st = state()
    trash_files = sorted(glob.glob(os.path.join(trash, "*.md")))
    check("S4 deleting current note clears dirty state",
          st.get("chars") == 0 and st.get("dirty") is False,
          f"chars={st.get('chars')} dirty={st.get('dirty')}")
    check("S5 delete saved the latest buffer into .trash",
          any("删除前未保存内容" in read_text(p) for p in trash_files),
          trash_files)
    check("S6 deleted file no longer exists in the workspace",
          not os.path.exists(second), second)

    # Restore a live note for the conflict tests.
    act("tree.notes", "select", text="未命名笔记")
    wait_until(lambda: state().get("current_path", "") == first)
    act("edit.markdown", "set_text", text="LOCAL A")
    time.sleep(0.08)
    write_text(first, "EXTERNAL VERSION\n")
    time.sleep(1.2)
    st = state()
    status = controls().get("lbl.status", {}).get("text", "")
    check("S7 external change blocks autosave instead of overwriting it",
          "EXTERNAL VERSION" in read_text(first) and st.get("dirty") is True,
          f"disk={read_text(first)!r} dirty={st.get('dirty')}")
    check("S8 conflict is explained in the status bar", "冲突" in status, status)

    code, _ = act("cmd.reload_external", "click")
    wait_until(lambda: state().get("dirty") is False)
    st = state()
    editor = controls().get("edit.markdown", {}).get("text", "")
    check("S9 reload external version replaces the editor",
          code == 200 and "EXTERNAL VERSION" in editor and st.get("dirty") is False,
          f"code={code} editor={editor!r} dirty={st.get('dirty')}")

    act("edit.markdown", "set_text", text="LOCAL B")
    time.sleep(0.1)
    write_text(first, "EXTERNAL 2\n")
    time.sleep(0.2)
    code, _ = act("cmd.overwrite_external", "click")
    wait_until(lambda: state().get("dirty") is False)
    check("S10 explicit overwrite writes the editor version",
          code == 200 and "LOCAL B" in read_text(first) and state().get("dirty") is False,
          f"code={code} disk={read_text(first)!r}")

    # Unwritable target: switching/delete must be cancelled, not silently
    # replace the buffer or remove the file.
    act("btn.new_note", "click")
    wait_until(lambda: state().get("current_path", "").endswith("未命名笔记 2.md"))
    locked = state().get("current_path", "")
    act("edit.markdown", "set_text", text="LOCKED UNSAVED")
    time.sleep(1.1)
    os.chmod(locked, stat.S_IREAD)
    try:
        act("edit.markdown", "set_text", text="LOCKED CHANGE")
        time.sleep(0.1)
        act("tree.notes", "select", text="未命名笔记")
        time.sleep(0.7)
        st = state()
        editor = controls().get("edit.markdown", {}).get("text", "")
        check("S11 switching aborts when the current note cannot be saved",
              st.get("current_path") == locked and "LOCKED CHANGE" in editor,
              f"path={st.get('current_path')} editor={editor!r}")

        act("btn.delete", "click")
        time.sleep(0.6)
        check("S12 delete aborts when the current note cannot be saved",
              os.path.exists(locked) and state().get("current_path") == locked,
              f"exists={os.path.exists(locked)} path={state().get('current_path')}")
    finally:
        os.chmod(locked, stat.S_IWRITE | stat.S_IREAD)

    print(f"\n{PASS} passed, {FAIL} failed")
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
