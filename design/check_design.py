"""画面のコードが、デザイン仕様 (design/デザイン仕様.md) に合っているかを調べる

使い方 (リポジトリの直下で):
    python design/check_design.py            一覧を design/generated/design-check.md に書き、件数を表示する
    python design/check_design.py --strict   1 件でもあれば終了コード 1 (全部そろえたあと、ビルドの前に使う)

調べること (許す値は design/tokens.json から読む。ルールの正本は tokens.json と仕様書):
    1. すき間      reduced / withTrimmed* / expanded の数字が、余白のスケール (space) にあるか
    2. 大きさ      removeFrom* / withHeight / withWidth / withSizeKeepingCentre の数字が 4 の倍数か
    3. 角の丸み    fill/drawRoundedRectangle の丸みが、radius の値か (3 以下は細い線・針の丸い端として許す)
    4. 文字        FontOptions に数字を直接書いていないか (FontSize を使う)
    5. 色          Colour (0x...) / Colours:: を直接書いていないか (テーマの色を使う)

数字でなく名前 (トークン・変数・計算) で書いたものは調べない。2 未満の数字 (0.5 など) は線を画素に合わせるためのものなので数えない。
わざと外れた値を使う行は、行の終わりに「// design-ok: 理由」と書くと数えない。
標準ライブラリだけで動く。
"""

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOKENS = ROOT / "design" / "tokens.json"
REPORT = ROOT / "design" / "generated" / "design-check.md"

# 調べるファイル。開発用の道具 (ロゴの調整など) と、生成した DesignTokens.h は外す
SOURCES = [ROOT / "Source" / "UI", ROOT / "Source" / "Theme"]
SKIP_FILES = {"DesignTokens.h"}
SKIP_DIRS = {"Dev", "MetalLogo"}
# 色を直接書いてよいファイル (色そのものを扱う部品)
COLOUR_OK_FILES = {"Palette.h", "ColourWheel.h", "Icons.cpp", "Icons.h", "DeathMetalLookAndFeel.cpp"}

SPACING_CALLS = ["reduced", "withTrimmedTop", "withTrimmedBottom", "withTrimmedLeft", "withTrimmedRight", "expanded"]
SIZE_CALLS = ["removeFromTop", "removeFromBottom", "removeFromLeft", "removeFromRight",
              "withHeight", "withWidth", "withSizeKeepingCentre"]

NUMBER = re.compile(r"^-?\d+(\.\d+)?f?$")


def load_rules():
    tokens = json.loads(TOKENS.read_text(encoding="utf-8"))
    spacing = {v for k, v in tokens["space"].items() if not k.startswith("$")} | {0}
    radius = {v for k, v in tokens["radius"].items() if not k.startswith("$")} | {0}
    return spacing, radius


def number(text):
    text = text.strip()
    if not NUMBER.match(text):
        return None
    return float(text.rstrip("f"))


def call_args(line, start):
    """line[start] が '(' のとき、対応する ')' までの引数を、いちばん外のカンマで分けて返す"""
    depth, args, current = 0, [], ""
    for ch in line[start:]:
        if ch == "(":
            depth += 1
            if depth == 1:
                continue
        elif ch == ")":
            depth -= 1
            if depth == 0:
                args.append(current)
                return args
        elif ch == "," and depth == 1:
            args.append(current)
            current = ""
            continue
        current += ch
    return None   # 次の行に続く呼び出し (調べない)


def calls(line, names):
    for name in names:
        for m in re.finditer(r"\b" + name + r"\s*\(", line):
            args = call_args(line, m.end() - 1)
            if args is not None:
                yield name, args


def fmt(v):
    return str(int(v)) if v == int(v) else str(v)


def nearest(v, allowed):
    lower = [a for a in allowed if a < v]
    upper = [a for a in allowed if a > v]
    picks = ([fmt(max(lower))] if lower else []) + ([fmt(min(upper))] if upper else [])
    return " か ".join(picks)


def check_file(path, spacing, radius):
    found = []
    text = path.read_text(encoding="utf-8-sig")
    for no, raw in enumerate(text.splitlines(), 1):
        if "design-ok" in raw:
            continue
        line = raw.split("//")[0]   # コメントは見ない (URL などの "//" は画面のコードには出ない)
        if not line.strip():
            continue

        for name, args in calls(line, SPACING_CALLS):
            for a in args:
                v = number(a)
                if v is not None and abs(v) >= 2 and abs(v) not in spacing:
                    found.append(("すき間", no, f"`{name} ({fmt(v)})` → {nearest(abs(v), sorted(spacing))}", raw.strip()))

        for name, args in calls(line, SIZE_CALLS):
            for a in args:
                v = number(a)
                if v is not None and abs(v) >= 2 and abs(v) % 4 != 0:
                    found.append(("大きさ", no, f"`{name} ({fmt(v)})` は 4 の倍数でない", raw.strip()))

        for name, args in calls(line, ["fillRoundedRectangle", "drawRoundedRectangle"]):
            # fill (…, 丸み) / draw (…, 丸み, 線の太さ)。四角を1つの引数で渡したときと 4 つで渡したときがある
            idx = -1 if name.startswith("fill") else -2
            if len(args) < 2 or len(args) < -idx + 1:
                continue
            v = number(args[idx])
            if v is not None and v > 3 and v not in radius:
                found.append(("角の丸み", no, f"`{name}` の丸み {fmt(v)} → {nearest(v, sorted(radius - {0}))}", raw.strip()))

        if re.search(r"FontOptions\s*\(\s*\d", line) or re.search(r"FontOptions\s*\([^)]*\"[^\"]*\"\s*,\s*\d", line):
            found.append(("文字", no, "文字の大きさを数字で書いている (`DesignTokens::FontSize` を使う)", raw.strip()))

        if path.name not in COLOUR_OK_FILES:
            for m in re.finditer(r"Colour\s*\(\s*0x[0-9a-fA-F]+\s*\)|Colours::(?!transparent)\w+", line):
                found.append(("色", no, f"`{m.group(0)}` を直接書いている (テーマの色を使う)", raw.strip()))
    return found


def main():
    # Windows のコンソールでも日本語を出せるように (generate_tokens.py と同じ)
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")

    spacing, radius = load_rules()
    results = {}
    for folder in SOURCES:
        for path in sorted(folder.rglob("*")):
            if path.suffix not in (".h", ".cpp") or path.name in SKIP_FILES:
                continue
            if any(part in SKIP_DIRS for part in path.relative_to(folder).parts[:-1]):
                continue
            found = check_file(path, spacing, radius)
            if found:
                results[path.relative_to(ROOT).as_posix()] = found

    kinds = ["すき間", "大きさ", "角の丸み", "文字", "色"]
    totals = {k: sum(1 for f in results.values() for x in f if x[0] == k) for k in kinds}
    total = sum(totals.values())

    out = ["<!-- このファイルは design/check_design.py が作ります。直接編集しないでください -->",
           "# デザイン仕様との食い違い", "",
           "ルールは `design/デザイン仕様.md`。許す値は `design/tokens.json` から読んでいます。",
           f"余白のスケール: {', '.join(fmt(v) for v in sorted(spacing))} / 角の丸み: {', '.join(fmt(v) for v in sorted(radius))}（3 以下は細い線の端として許す） / 大きさ: 4 の倍数",
           "", "| 種類 | 件数 |", "| --- | --- |"]
    out += [f"| {k} | {totals[k]} |" for k in kinds]
    out += [f"| **合計** | **{total}** |", ""]

    out += ["## ファイルごとの件数", "", "| ファイル | " + " | ".join(kinds) + " | 合計 |",
            "| --- |" + " --- |" * (len(kinds) + 1)]
    for file, found in sorted(results.items(), key=lambda kv: -len(kv[1])):
        counts = [sum(1 for x in found if x[0] == k) for k in kinds]
        out.append(f"| `{file}` | " + " | ".join(str(c) if c else "" for c in counts) + f" | {len(found)} |")
    out.append("")

    for file, found in sorted(results.items()):
        out += [f"## `{file}`", ""]
        for kind, no, what, code in found:
            code = code.replace("|", "\\|")
            out.append(f"- {no} 行目 [{kind}] {what}  \n  `{code[:140]}`")
        out.append("")

    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text("\n".join(out), encoding="utf-8")

    print(f"作成: {REPORT.relative_to(ROOT)}")
    print("食い違い: " + "、".join(f"{k} {totals[k]}" for k in kinds) + f"（合計 {total}）")
    if "--strict" in sys.argv and total > 0:
        sys.exit(1)


if __name__ == "__main__":
    main()
