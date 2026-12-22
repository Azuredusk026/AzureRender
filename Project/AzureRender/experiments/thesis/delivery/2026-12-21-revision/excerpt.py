"""从独立参考文献版 PDF 提取或核对摘要与六章。原文件始终只读。"""
import argparse
from pathlib import Path
import re

import pymupdf


def require(ok, item):
    if not ok:
        raise ValueError(item)


def selected_pages(doc):
    """只认独占一行的页首标题。目录中的章节条目带有引导点和页码。"""
    headings = ["ABSTRACT", "TABLE OF CONTENTS", *(f"CHAPTER {i}" for i in range(1, 7)), "REFERENCES"]
    found = []
    for index, page in enumerate(doc):
        area = page.rect
        area.y1 -= 76  # 排除 Word 导出的页脚。
        lines = page.get_text(clip=area).strip().splitlines()
        if lines:
            first = " ".join(lines[0].split())
            if first in headings or re.fullmatch(r"CHAPTER \d+|APPENDIX [A-Z]", first):
                if first.startswith("APPENDIX "):
                    require(found and found[-1][0] == "REFERENCES", "附录必须排在参考文献之后")
                    break
                found.append((first, index))
    require([name for name, _ in found] == headings, "摘要、目录、六章及参考文献的标题或顺序异常")
    start, contents, *chapters, end = [i for _, i in found]
    abstract = " ".join(doc[i].get_text() for i in range(start, contents))
    require("Keywords:" in abstract, "摘要缺少关键词")
    indexes = [*range(start, contents), *range(chapters[0], end)]
    return indexes, [start, *chapters]


def page_numbers(source, indexes, starts):
    """按摘要的实际罗马页码和第一章的位置分段。章首页计页，页脚可隐藏。"""
    def footer(page):
        # 正文末行的下缘可能落入页脚范围，按字框上缘筛选。
        top = page.rect.y1 - 76
        return " ".join(w[4] for w in page.get_text("words") if w[1] >= top)

    printed = footer(source[starts[0]])
    number = next((i for i in range(1, len(source) + 1)
                   if pymupdf.utils.integerToRoman(i).lower() == printed), None)
    require(number is not None, "无法识别摘要的小写罗马页码")
    first = indexes.index(starts[1])
    rules = [{"startpage": 0, "style": "r", "firstpagenum": number},
             {"startpage": first, "style": "D", "firstpagenum": 1}]
    labels = []
    for target, original in enumerate(indexes):
        expected = (pymupdf.utils.integerToRoman(number + target).lower()
                    if target < first else str(target - first + 1))
        value = footer(source[original])
        require(value == expected or (not value and original in starts[1:]),
                f"原件第 {original + 1} 页的印刷页码与预期 {expected} 不符")
        labels.append(expected)
    return rules, labels


def verify(source, excerpt):
    """核对书签落点、页码标签、文字、字词位置、内容流、图像和透明度组。"""
    indexes, starts = selected_pages(source)
    require(len(excerpt) == len(indexes), "副本页数异常")
    require(not excerpt.is_form_pdf and not excerpt.embfile_count(), "副本含表单或嵌入文件")
    _, labels = page_numbers(source, indexes, starts)
    for target, original in enumerate(indexes):
        a, b = source[original], excerpt[target]
        label = f"副本第 {target + 1} 页与原件第 {original + 1} 页"
        require(not b.get_links() and not list(b.annots()), label + "存在额外链接或批注")
        require(a.rect == b.rect and a.read_contents() == b.read_contents(), label + "内容流不一致")
        require(b.get_label() == labels[target], label + "页码标签不一致")
        require(a.get_text() == b.get_text() and a.get_text("words") == b.get_text("words"),
                label + "文字或位置不一致")
        require(source.xref_get_key(a.xref, "Group") == excerpt.xref_get_key(b.xref, "Group"),
                label + "透明度组不一致")
        scale = pymupdf.Matrix(1.35, 1.35)
        require(a.get_pixmap(matrix=scale).samples == b.get_pixmap(matrix=scale).samples,
                label + "渲染结果不一致")
    require([(level, page) for level, _, page in excerpt.get_toc()] ==
            [(1, indexes.index(i) + 1) for i in starts], "摘要或六章的书签落点异常")
    return len(indexes)


def extract(source):
    indexes, starts = selected_pages(source)
    rules, _ = page_numbers(source, indexes, starts)
    with pymupdf.open() as part:
        for i, original in enumerate(indexes):
            page = source[original]
            require(not list(page.annots()) and not list(page.widgets()) and not page.get_links(),
                    f"原件第 {original + 1} 页含交互内容，请核对导出设置")
            part.insert_pdf(source, from_page=original, to_page=original, final=int(i == len(indexes) - 1))
            # insert_pdf 会跳过 Word 的页面透明度组，导致字缘像素改变。
            kind, group = source.xref_get_key(page.xref, "Group")
            if kind != "null":
                require(kind == "dict" and not re.search(r"\d+\s+\d+\s+R\b", group),
                        f"原件第 {original + 1} 页的透明度组含独立引用，请核对导出设置")
                part.xref_set_key(part[i].xref, "Group", group)
        names = ["Abstract", *(f"Chapter {i}" for i in range(1, 7))]
        part.set_toc([[1, name, indexes.index(p) + 1] for name, p in zip(names, starts, strict=True)])
        part.set_page_labels(rules)
        return part.tobytes(garbage=4, deflate=True)


def run(full, *, output=None, check=None):
    require((output is None) != (check is None), "请选择创建或核对副本")
    if output is not None:
        require(output.suffix.lower() == ".pdf", "输出文件应使用 .pdf 扩展名")
        if output.exists():
            raise FileExistsError(output)
    with pymupdf.open(full) as source:
        if check is not None:
            with pymupdf.open(check) as existing:
                return verify(source, existing)
        contents = extract(source)
        with pymupdf.open(stream=contents, filetype="pdf") as candidate:
            count = verify(source, candidate)
        with output.open("xb") as out:
            out.write(contents)
        return count


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("full", type=Path, help="完整论文 PDF")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--output", type=Path, help="新建范围副本，拒绝覆盖")
    mode.add_argument("--check", type=Path, help="只读核对已有副本")
    args = parser.parse_args()
    print(f"已核对摘要及六章共 {run(**vars(args))} 页。")
