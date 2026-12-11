#!/usr/bin/env python3
"""MarkNote bridge probe: drives the real window through the AI UI bridge.

usage: python probe.py --port 8091 --root C:\\mn-test
"""
import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.request

BASE = ""
TOKEN = None
PASS = 0
FAIL = 0
RESULTS = []


def call(path, body=None, timeout=10):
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
            raw = r.read().decode("utf-8")
            return r.status, json.loads(raw)
    except urllib.error.HTTPError as e:
        raw = e.read().decode("utf-8")
        try:
            return e.code, json.loads(raw)
        except Exception:
            return e.code, {"raw": raw}


def state():
    _, r = call("/state")
    return r.get("state", {})


def tree():
    _, r = call("/ui-tree")
    return {c["id"]: c for c in r.get("controls", [])}


def act(cid, action, **kw):
    body = {"id": cid, "action": action}
    body.update(kw)
    code, r = call("/action", body)
    return code, r


def check(name, cond, detail=""):
    global PASS, FAIL
    tag = "PASS" if cond else "FAIL"
    if cond:
        PASS += 1
    else:
        FAIL += 1
    RESULTS.append((tag, name, detail))
    print(f"[{tag}] {name}" + (f"  -> {detail}" if detail else ""))


def wait_until(fn, timeout=4.0, interval=0.1):
    end = time.time() + timeout
    while time.time() < end:
        if fn():
            return True
        time.sleep(interval)
    return False


def main():
    global BASE, TOKEN
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8086)
    ap.add_argument("--root", default="")
    ap.add_argument("--token", default=None)
    a = ap.parse_args()
    BASE = f"http://127.0.0.1:{a.port}"
    TOKEN = a.token

    # 1. ping / capabilities
    ok = wait_until(lambda: call("/ping")[0] == 200, timeout=10)
    check("0. /ping 就绪", ok)
    if not ok:
        print("bridge not reachable")
        return 1

    code, cap = call("/capabilities")
    need = {"click", "set_text", "get_text", "clear", "check", "select", "focus"}
    check("1. /capabilities 协议与动作", code == 200 and cap.get("protocol") == "1.1"
          and need.issubset(set(cap.get("actions", []))),
          f"protocol={cap.get('protocol')} actions={len(cap.get('actions', []))}")

    # 2. ui-tree
    t = tree()
    required = ["btn.new_note", "btn.new_folder", "btn.save", "btn.mode",
                "edit.markdown", "edit.search", "tree.notes", "chk.autosave",
                "lbl.title", "lbl.status"]
    missing = [i for i in required if i not in t]
    check("2. /ui-tree 控件齐全", not missing, f"count={len(t)} missing={missing}")
    check("2b. tree.notes 为 tree 角色", t.get("tree.notes", {}).get("role") == "tree",
          t.get("tree.notes", {}).get("role", "?"))

    s0 = state()
    check("3. /state 初始状态", "note_count" in s0,
          f"notes={s0.get('note_count')} folders={s0.get('folder_count')} dirty={s0.get('dirty')}")

    # 4. new note
    code, r = act("btn.new_note", "click")
    ok = wait_until(lambda: state().get("note_count") == s0.get("note_count", 0) + 1)
    s1 = state()
    check("4. 点击 btn.new_note 新建笔记", code == 200 and ok,
          f"notes={s1.get('note_count')} path={s1.get('current_path')}")

    # 5. set_text -> dirty -> autosave
    md = ("# 会议纪要\n\n- 议题一：登录改造\n- 议题二：灰度发布\n\n"
          "**重点**：明天 10:00 评审，`app.exe` 需要一起过。\n\n"
          "> 引用一句：先把能用的做出来。\n\n"
          "```\nint main(void) { return 0; }\n```\n\n"
          "1. 确认排期\n2. 确认责任人\n\n---\n\n链接示例：[文档](https://example.com)\n")
    code, r = act("edit.markdown", "set_text", text=md)
    s2 = state()
    check("5. set_text 注入正文后 dirty=true", code == 200 and s2.get("dirty") is True,
          f"dirty={s2.get('dirty')} chars={s2.get('chars')} lines={s2.get('lines')}")

    saved = wait_until(lambda: state().get("dirty") is False, timeout=5)
    check("6. 700ms 自动保存生效", saved, f"dirty={state().get('dirty')}")

    cur = state().get("current_path", "")
    full = os.path.join(a.root, cur) if a.root and cur else None
    disk_ok = False
    if full and os.path.exists(full):
        with open(full, "rb") as f:
            data = f.read()
        disk_ok = (data.decode("utf-8") == md) and (b"\r\n" not in data)
    check("7. 磁盘文件为 UTF-8 / LF 且内容一致", disk_ok, full or "path unknown")

    code, r = act("edit.markdown", "get_text")
    got = r.get("result", {}).get("text", "").replace("\r\n", "\n")
    check("8. get_text 回读一致", got == md, f"{len(got)} chars")

    # 9. new folder
    s3 = state()
    code, r = act("btn.new_folder", "click")
    ok = wait_until(lambda: state().get("folder_count") == s3.get("folder_count", 0) + 1)
    check("9. 点击 btn.new_folder 新建文件夹", code == 200 and ok,
          f"folders={state().get('folder_count')}")

    # 10. tree select (by text)
    t = tree()
    items = t["tree.notes"].get("items", [])
    check("10. 目录树包含新笔记与文件夹节点",
          any("未命名笔记" in x for x in items) and any("新建文件夹" in x for x in items),
          f"items={items[:6]}")

    code, r = act("tree.notes", "select", text="未命名笔记")
    ok = wait_until(lambda: "未命名笔记" in state().get("current_path", ""))
    check("11. tree.notes select(text) 切换笔记", code == 200 and ok,
          state().get("current_path", ""))

    # 12. autosave checkbox off -> no write
    code, r = act("chk.autosave", "uncheck")
    ok = wait_until(lambda: state().get("autosave") is False)
    check("12. chk.autosave uncheck", code == 200 and ok, f"autosave={state().get('autosave')}")

    marker = md + "\n不会自动落盘的一行\n"
    act("edit.markdown", "set_text", text=marker)
    time.sleep(1.6)
    s4 = state()
    disk_same = True
    if full and os.path.exists(full):
        with open(full, "rb") as f:
            disk_same = f.read().decode("utf-8") == md
    check("13. 关闭自动保存后不写盘且 dirty 保持", s4.get("dirty") is True and disk_same,
          f"dirty={s4.get('dirty')} disk_unchanged={disk_same}")

    # 14. manual save
    code, r = act("btn.save", "click")
    ok = wait_until(lambda: state().get("dirty") is False)
    check("14. btn.save 手动保存", code == 200 and ok, "")

    act("chk.autosave", "check")
    wait_until(lambda: state().get("autosave") is True)

    # 15. view mode cycle: 编辑 -> 分栏 -> 预览 -> 渲染 -> 编辑
    for _ in range(5):          # persisted view mode may differ between runs
        if state().get("view_mode") == "editor":
            break
        act("btn.mode", "click")
        time.sleep(0.3)
    modes = []
    for _ in range(4):
        act("btn.mode", "click")
        modes.append(state().get("view_mode"))
    check("15. btn.mode 四视图循环 编辑/分栏/预览/渲染",
          modes == ["split", "preview", "rendered", "editor"], f"{modes}")

    # 16. search
    act("edit.search", "set_text", text="会议")
    code, r = act("btn.search", "click")
    ok = wait_until(lambda: state().get("search_hits", 0) >= 1)
    t = tree()
    check("16. 搜索命中并把树切到结果视图", code == 200 and ok,
          f"hits={state().get('search_hits')} items={t['tree.notes'].get('items', [])[:3]}")

    act("edit.search", "clear")
    act("btn.search", "click")
    ok = wait_until(lambda: state().get("search_hits") == 0)
    check("17. 清空搜索恢复树", ok, f"hits={state().get('search_hits')}")

    # 18. delete -> trash
    s5 = state()
    code, r = act("btn.delete", "click")
    ok = wait_until(lambda: state().get("trash_count", 0) == s5.get("trash_count", 0) + 1)
    trash = os.path.join(a.root, ".trash")
    check("18. btn.delete 删除到 .trash", code == 200 and ok,
          f"trash={state().get('trash_count')} files={len(os.listdir(trash)) if os.path.isdir(trash) else 'n/a'}")

    # 19. error handling
    code, r = act("tree.notes", "set_value", value=1)
    check("19. 不支持的动作返回 400", code == 400 and r.get("ok") is False, f"http={code}")
    code, r = act("btn.nope", "click")
    check("20. 未知 id 返回 404", code == 404, f"http={code}")

    # 21. logs
    code, logs = call("/logs?since=0")
    check("21. /logs 有事件", code == 200 and len(logs.get("entries", [])) > 0,
          f"entries={len(logs.get('entries', []))} last={logs.get('entries', [{}])[-1].get('text', '')}")

    # 22. new note inherits the selected folder (归类)
    act("tree.notes", "select", text="新建文件夹")
    act("btn.new_note", "click")
    ok = wait_until(lambda: state().get("current_path", "").endswith("未命名笔记.md"))
    p22 = state().get("current_path", "")
    check("22. 选中文件夹后新建笔记自动归类",
          "新建文件夹" in p22 and p22.endswith("未命名笔记.md"), p22)

    # 23. the native preview renders markdown (only in 预览 mode by design)
    md2 = "# 预览测试\n\n正文里有 **粗体** 和 `代码`。\n\n- 一\n- 二\n"
    act("edit.markdown", "set_text", text=md2)
    wait_until(lambda: state().get("dirty") is False, timeout=5)
    for _ in range(5):
        if state().get("view_mode") == "preview":
            break
        act("btn.mode", "click")
        time.sleep(0.35)
    _, r = act("preview.content", "get_text")
    pv = r.get("result", {}).get("text", "")
    check("23. 原生预览渲染（去掉标记、保留文字）",
          "**" not in pv and "预览测试" in pv and "粗体" in pv, f"{len(pv)} chars")
    for _ in range(5):
        if state().get("view_mode") == "editor":
            break
        act("btn.mode", "click")
        time.sleep(0.35)

    # 24. big note stress
    big = "# 大文件\n\n" + ("这是一行用于压力测试的正文，共若干十字。\n" * 3000)
    t0 = time.time()
    code, r = act("edit.markdown", "set_text", text=big)
    t1 = time.time()
    ok = wait_until(lambda: state().get("dirty") is False, timeout=10)
    t2 = time.time()
    s_big = state()
    check("24. 60KB 级笔记写入 + 自动保存", code == 200 and ok and s_big.get("chars", 0) > 50000,
          f"chars={s_big.get('chars')} set={t1-t0:.2f}s save={t2-t1:.2f}s")

    # 26. collapse the sidebar: editor must take over the freed width
    def ctrl(cid):
        _, t = call("/ui-tree")
        for c in t.get("controls", []):
            if c.get("id") == cid:
                return c
        return {}

    ed0 = ctrl("edit.markdown").get("rect", [0, 0, 0, 0])
    act("btn.sidebar", "click")
    time.sleep(0.4)
    s1 = state()
    ed1 = ctrl("edit.markdown").get("rect", [0, 0, 0, 0])
    tr1 = ctrl("tree.notes")
    check("26. 折叠目录树后编辑区左扩",
          s1.get("sidebar") is False and tr1.get("visible") is False
          and ed1[0] < ed0[0] and (ed1[2] - ed1[0]) > (ed0[2] - ed0[0]),
          f"editor {ed0[2]-ed0[0]}px -> {ed1[2]-ed1[0]}px, sidebar={s1.get('sidebar')}")

    # 27. expand again: layout restores
    act("btn.sidebar", "click")
    time.sleep(0.4)
    s2 = state()
    ed2 = ctrl("edit.markdown").get("rect", [0, 0, 0, 0])
    check("27. 展开目录树后布局复原",
          s2.get("sidebar") is True and ctrl("tree.notes").get("visible") is True
          and abs(ed2[0] - ed0[0]) <= 2,
          f"editor x={ed2[0]} (was {ed0[0]})")

    # 28. new controls are wired into the bridge contract
    op = ctrl("btn.open")
    sb = ctrl("btn.sidebar")
    check("28. 打开目录 / 折叠目录 控件已注册",
          "click" in op.get("actions", []) and "click" in sb.get("actions", [])
          and "focus" in state() and "sidebar" in state(),
          f"btn.open={op.get('text')} btn.sidebar={sb.get('text')}")
    # 29. atomic save leaves no temp files behind
    body = ("# 原子写\n\n" + "内容行。\n" * 40)
    act("edit.markdown", "set_text", text=body)
    wait_until(lambda: state().get("dirty") is False, timeout=6)
    leftovers = [f for f in os.listdir(a.root) if f.endswith("~new") or f.endswith(".tmp")]
    check("29. 原子保存无临时文件残留", not leftovers, f"leftovers={leftovers}")

    # 30. external edit is picked up automatically (no data loss)
    cur = state().get("current_path")
    tgt = os.path.join(a.root, cur.replace("\\", os.sep))
    with open(tgt, "w", encoding="utf-8", newline="\n") as f:
        f.write("# 外部修改\n\n" + "外部写入的内容。\n" * 20)
    def reloaded():
        _, rr = act("edit.markdown", "get_text")
        return "外部修改" in rr.get("result", {}).get("text", "")
    ok = wait_until(reloaded, timeout=8)
    check("30. 外部修改后自动重载", ok, f"chars={state().get('chars')}")
    # 31. rendered view: Ctrl+E path through the render button
    act("btn.render", "click")
    ok = wait_until(lambda: state().get("view_mode") == "rendered", timeout=6)
    check("31. 渲染视图可切换（btn.render）", ok,
          f"view_mode={state().get('view_mode')}")
    # 32. rendered host is a live control and the editor is hidden in that mode
    rend = ctrl("preview.rendered")
    ed = ctrl("edit.markdown")
    check("32. 渲染宿主已注册 / 编辑区隐藏",
          bool(rend) and rend.get("visible") is True and ed.get("visible") is False,
          f"rendered={bool(rend)} editor_visible={ed.get('visible')}")
    # 33. back to plain source editing
    act("btn.render", "click")
    ok = wait_until(lambda: state().get("view_mode") == "editor", timeout=6)
    check("33. 回到 Markdown 原文", ok and ctrl("edit.markdown").get("visible") is True,
          f"view_mode={state().get('view_mode')}")
    # 34. image pipeline controls exist and breadcrumb joins with a separator
    img = ctrl("btn.image")
    pst = ctrl("btn.paste_image")
    path_txt = ctrl("lbl.path").get("text", "")
    sep_ok = ("/" in path_txt) or ("\\" in path_txt) or (os.sep in path_txt)
    check("34. 图片入口 / 路径面包屑（位置 / 相对路径）",
          bool(img) and bool(pst) and sep_ok and " / " in path_txt,
          f"image={bool(img)} paste={bool(pst)} path={path_txt}")
    # 35. insert commands (the rendered right-click menu) append real markdown
    act("btn.render", "click")
    wait_until(lambda: state().get("view_mode") == "rendered", timeout=6)
    before = state().get("chars")
    _, r35 = act("cmd.ins_h2", "click")
    ok = wait_until(lambda: state().get("view_mode") == "split", timeout=6)
    _, rt = act("edit.markdown", "get_text")
    t35 = rt.get("result", {}).get("text", "")
    check("35. 渲染视图插入标题 -> 切回分栏", ok and "## 二级标题" in t35,
          f"view={state().get('view_mode')} chars {before}->{state().get('chars')}")

    # 36. mermaid / code templates go in as valid fenced blocks
    act("cmd.ins_code", "click")
    time.sleep(0.4)
    act("cmd.ins_mermaid", "click")
    time.sleep(0.4)
    _, rt2 = act("edit.markdown", "get_text")
    t36 = rt2.get("result", {}).get("text", "")
    check("36. 插入代码块 / Mermaid 模板",
          "```c" in t36 and "```mermaid" in t36 and "int main" in t36,
          f"chars={len(t36)}")

    # 37. every insert command is reachable from the bridge
    cmds = ["cmd.ins_h1", "cmd.ins_h2", "cmd.ins_h3", "cmd.ins_code", "cmd.ins_mermaid",
            "cmd.ins_table", "cmd.ins_tasks", "cmd.ins_list", "cmd.ins_quote",
            "cmd.ins_link", "cmd.ins_hr", "cmd.ins_datetime"]
    missing = [c for c in cmds if not ctrl(c)]
    check("37. 12 个插入命令全部注册", not missing, f"missing={missing}")

    # 38. "remove from list" on a note: gone from the tree, still on disk
    act("tree.notes", "select", text="未命名笔记")
    time.sleep(0.4)
    note_path = state().get("current_path", "")
    act("cmd.remove_list", "click")
    time.sleep(0.5)
    st38 = state()
    items38 = ctrl("tree.notes").get("items", [])
    check("38. 从列表移除笔记（文件仍在磁盘）",
          st38.get("hidden") == 1 and note_path and os.path.exists(note_path)
          and not any("未命名笔记" in x for x in items38),
          f"hidden={st38.get('hidden')} exists={os.path.exists(note_path)}")

    # 39. ...and it comes back with restore
    act("cmd.restore_hidden", "click")
    time.sleep(0.5)
    st39 = state()
    items39 = ctrl("tree.notes").get("items", [])
    check("39. 恢复被移除的条目",
          st39.get("hidden") == 0 and any("未命名笔记" in x for x in items39),
          f"hidden={st39.get('hidden')} items={items39[:4]}")

    # 40. a whole folder can be removed from the list the same way
    act("tree.notes", "select", text="新建文件夹")
    time.sleep(0.3)
    act("cmd.remove_list", "click")
    time.sleep(0.5)
    st40 = state()
    items40 = ctrl("tree.notes").get("items", [])
    check("40. 从列表移除文件夹（不删目录）",
          st40.get("hidden") == 1 and not any(x.strip() == "新建文件夹" for x in items40),
          f"hidden={st40.get('hidden')} items={items40[:4]}")
    act("cmd.restore_hidden", "click")
    time.sleep(0.4)

    # 41. multi-root contract is exposed through /state and the tree
    st41 = state()
    check("41. 多位置工作区字段（roots/hidden）",
          isinstance(st41.get("roots"), int) and isinstance(st41.get("hidden"), int),
          f"roots={st41.get('roots')} hidden={st41.get('hidden')}")

    # 42. selecting a note again still loads it (list removal did not break it)
    act("tree.notes", "select", text="未命名笔记")
    time.sleep(0.6)
    check("42. 重新选中笔记能载入正文",
          state().get("chars", 0) > 0, f"chars={state().get('chars')}")

    for _ in range(2):
        act("btn.delete", "click")
        time.sleep(0.3)

    print()
    print(f"SUMMARY: {PASS} passed, {FAIL} failed")
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
