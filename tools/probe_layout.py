#!/usr/bin/env python3
"""Layout review probe: measures the 1.8 information architecture against the
product goals (content share, chrome height, sidebar control, zoom, dual pane).

usage: python probe_layout.py --port 8131
"""
import argparse
import json
import sys
import time
import urllib.error
import urllib.request

BASE = ""
PASS = 0
FAIL = 0


def call(path, body=None, timeout=10):
    url = BASE + path
    data = None
    headers = {"Content-Type": "application/json"}
    if body is not None:
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
    req = urllib.request.Request(url, data=data, headers=headers,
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


def tree():
    return {c["id"]: c for c in call("/ui-tree")[1].get("controls", [])}


def act(cid, action, **kw):
    body = {"id": cid, "action": action}
    body.update(kw)
    return call("/action", body)


def check(name, cond, detail=""):
    global PASS, FAIL
    if cond:
        PASS += 1
        print(f"[PASS] {name}  -> {detail}")
    else:
        FAIL += 1
        print(f"[FAIL] {name}  -> {detail}")


def rect(ctl):
    if not ctl:
        return [0, 0, 0, 0]
    r = ctl.get("rect") or [0, 0, 0, 0]
    return r


def wait_until(fn, timeout=6):
    end = time.time() + timeout
    while time.time() < end:
        try:
            if fn():
                return True
        except Exception:
            pass
        time.sleep(0.15)
    return False


def main():
    global BASE
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, required=True)
    a = ap.parse_args()
    BASE = f"http://127.0.0.1:{a.port}"

    st = state()
    if st.get("dual"):
        act("cmd.dual", "click")
        time.sleep(0.3)
    # normalize to editor view: the window restores the last session's mode
    for _ in range(4):
        if state().get("view_mode") == "editor":
            break
        act("btn.mode", "click")
        time.sleep(0.3)

    check("L1. 默认目录宽度 240 / 字号 11",
          st.get("sidebar_w") == 240 and st.get("font_pt") == 11,
          f"sidebar_w={st.get('sidebar_w')} font_pt={st.get('font_pt')}")

    c = tree()
    ed = rect(c.get("edit.markdown"))
    main_rect = call("/ui-tree")[1].get("main_rect", [0, 0, 0, 0])
    W = main_rect[2] - main_rect[0]
    title_r = rect(c.get("lbl.title"))
    path_r = rect(c.get("lbl.path"))
    search_r = rect(c.get("edit.search"))
    tree_r = rect(c.get("tree.notes"))
    open_r = rect(c.get("btn.open"))
    check("L2. 标题在右栏顶端，搜索框紧贴按钮排",
          abs(title_r[1] - path_r[1]) <= 6
          and abs(rect(c.get("btn.view_edit"))[1] - open_r[1]) <= 6
          and title_r[1] - open_r[1] >= 20
          and ed[1] - title_r[1] >= 20
          and title_r[0] >= ed[0] - 2
          and path_r[2] >= ed[2] - 30
          and search_r[1] >= open_r[1]
          and search_r[1] < tree_r[1]
          and search_r[1] - open_r[1] <= 60,
          f"open.y={open_r[1]} title={title_r} search={search_r} "
          f"tree.y={tree_r[1]} path.right={path_r[2]} editor={ed}")
    share = (ed[2] - ed[0]) / W if W else 0
    check("L3. 默认编辑区占宽 >= 76%", share >= 0.76,
          f"editor={ed[2]-ed[0]}px window={W}px share={share:.0%}")

    # hiding the sidebar gives the full width back
    act("btn.sidebar", "click")
    time.sleep(0.4)
    ed2 = rect(tree().get("edit.markdown"))
    act("btn.sidebar", "click")
    time.sleep(0.3)
    check("L4. 收目录后编辑区左移贴边", ed2[0] < ed[0] - 100,
          f"editor.x {ed[0]} -> {ed2[0]}")

    # width presets
    act("cmd.side_wide", "click")
    time.sleep(0.35)
    wide = state().get("sidebar_w")
    edw = rect(tree().get("edit.markdown"))
    act("cmd.side_narrow", "click")
    time.sleep(0.35)
    narrow = state().get("sidebar_w")
    edn = rect(tree().get("edit.markdown"))
    act("cmd.side_reset", "click")
    time.sleep(0.35)
    ww, wn = edw[2] - edw[0], edn[2] - edn[0]
    check("L5. 目录宽度 宽/窄/标准 三联命令",
          wide == 320 and narrow == 190 and state().get("sidebar_w") == 240
          and ww < wn,
          f"wide={wide} narrow={narrow} reset={state().get('sidebar_w')} "
          f"editor {ww} -> {wn}")

    # zoom
    act("cmd.zoom_in", "click")
    act("cmd.zoom_in", "click")
    time.sleep(0.3)
    st2 = state()
    act("cmd.zoom_out", "click")
    act("cmd.zoom_out", "click")
    time.sleep(0.3)
    check("L6. Ctrl+滚轮字号缩放 11->13->11",
          st2.get("font_pt") == 13 and state().get("font_pt") == 11,
          f"after zoom in={st2.get('font_pt')} back={state().get('font_pt')}")

    c = tree()
    check("L7. 工具栏减法：改名/删除/引用/链接 移出常驻，⋯ 与 图片▾ 常驻",
          not c.get("btn.rename", {}).get("visible")
          and not c.get("btn.delete", {}).get("visible")
          and c.get("btn.more", {}).get("visible")
          and c.get("btn.image_menu", {}).get("visible"),
          f"rename={c.get('btn.rename',{}).get('visible')} "
          f"delete={c.get('btn.delete',{}).get('visible')} "
          f"more={c.get('btn.more',{}).get('visible')} "
          f"image={c.get('btn.image_menu',{}).get('visible')}")

    # dual pane headers
    items = call("/ui-tree")[1].get("controls", [])
    _, tr = call("/state")
    # pick any note from tree
    _, tr2 = act("tree.notes", "select", text="README")
    time.sleep(0.4)
    act("cmd.dual_open", "click")
    time.sleep(0.6)
    st3 = state()
    c3 = tree()
    p1 = c3.get("lbl.pane1", {})
    p2 = c3.get("lbl.pane2", {})
    e1 = rect(c3.get("edit.markdown"))
    e2 = rect(c3.get("edit.markdown2"))
    check("L8. 双栏有 22px 栏头（主/副 + 文件名）",
          st3.get("dual") is True and p1.get("visible") and p2.get("visible")
          and "主 ·" in (p1.get("text") or "") and "副 ·" in (p2.get("text") or ""),
          f"dual={st3.get('dual')} pane1={p1.get('text')!r} pane2={p2.get('text')!r}")
    check("L9. 双栏两编辑区等宽且栏头占 22px",
          abs((e1[2]-e1[0]) - (e2[2]-e2[0])) <= 2 and e1[1] == e2[1]
          and e1[1] - ed[1] == 22,
          f"w1={e1[2]-e1[0]} w2={e2[2]-e2[0]} editor.dy={e1[1]-ed[1]}")

    # split ratio: 1:1 then 3:2, and the gutter is a real split
    act("cmd.dual", "click")
    time.sleep(0.3)
    for _ in range(4):
        if state().get("view_mode") == "split":
            break
        act("btn.mode", "click")
        time.sleep(0.3)
    act("cmd.split_half", "click")
    time.sleep(0.4)
    c4 = tree()
    e4 = rect(c4.get("edit.markdown"))
    p4 = rect(c4.get("preview.rendered"))
    w1, w2 = e4[2] - e4[0], p4[2] - p4[0]
    ok_half = state().get("split_pct") == 50 and abs(w1 - w2) <= 3
    act("cmd.split_edit", "click")
    time.sleep(0.4)
    c5 = tree()
    e5 = rect(c5.get("edit.markdown"))
    p5 = rect(c5.get("preview.rendered"))
    w3, w4 = e5[2] - e5[0], p5[2] - p5[0]
    check("L10. 分栏比例 1:1 / 3:2 可切换（分隔条可拖）",
          ok_half and state().get("split_pct") == 60 and w3 > w4 + 60,
          f"1:1 -> {w1}/{w2}，3:2 -> {w3}/{w4}")
    for _ in range(4):
        if state().get("view_mode") == "editor":
            break
        act("btn.mode", "click")
        time.sleep(0.3)

    print(f"\nSUMMARY: {PASS} passed, {FAIL} failed")
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
