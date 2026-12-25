"""核对 Word 内容、交叉引用、图表和 PDF 页面，补充阅读器书签与页码。"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import unicodedata
import xml.etree.ElementTree as ET
import zipfile

import pymupdf as pdf


def require(value, message):
    if not value:
        raise ValueError(message)


def txt(element):
    return ''.join(t.text or '' for t in element.findall('.//{*}t'))


def clean(value):
    return ''.join(unicodedata.normalize('NFKC', value).split())


def read(path):
    return json.loads(path.read_bytes())


def digest(content):
    return hashlib.sha256(content).hexdigest()


def scrub(s):
    return re.sub(r'\W', '', clean(s).casefold())


def word(docx, plan, figures):
    with zipfile.ZipFile(docx) as z:
        require(z.testzip() is None, '损坏的 Word 文件')
        require(not any(n.endswith(('.bin', '.vba')) or 'comments' in n for n in z.namelist()), '宏或批注')
        document = ET.fromstring(z.read('word/document.xml'))
        require(not any(document.findall('.//{*}'+tag) for tag in ('ins', 'del', 'moveTo', 'moveFrom')),
                '未接受的修订')
        ps = document.findall('./{*}body/{*}p')
        tables = document.findall('./{*}body/{*}tbl')
        bookmarks = {next(v for k, v in a.attrib.items() if k.endswith('}name')): i
                     for i, p in enumerate(ps) for a in p.findall('.//{*}bookmarkStart')}
        require(len(bookmarks) == 105 and len(ps) == 571 and len(tables) == 24, '文档结构')
        refs = [i for i, p in enumerate(ps) if p.findall('.//{*}hyperlink')]
        require(refs == list(range(529, 563)), '文献条数')
        chapter_text = ' '.join(' '.join(txt(p).split()) for p in ps[181:528]+ps[563:])
        for i in refs:
            reference = txt(ps[i])
            name = re.split(r',|\. \(', reference)[0]
            year = re.search(r'\((\d{4}|n\.d\.(?:-[a-g])?)', reference).group(1)
            found = re.search(re.escape(name)+r'.{0,104}?'+re.escape(year)+r'(?![\d-])', chapter_text)
            require(found, f'文献 {i} 未在正文找到作者年份组合，{name} {year}')
        fields = []
        planned = read(plan/'planned.json')
        for i, (p, expected) in enumerate(zip(ps, planned, strict=True)):
            fld = p.find('.//{*}instrText')
            if fld is None:
                require(clean(txt(p)) == clean(expected), f'段落 {i}')
            else:
                cmd, key, flag = fld.text.split()
                require(cmd == 'PAGEREF' and flag == '\\h' and key in bookmarks, f'域 {i}')
                target = txt(ps[bookmarks[key]])
                parts = [x.text or '' for x in p.findall('.//{*}t')]
                entry, number = ''.join(parts[:-1]), parts[-1]
                require(clean(entry).lower() == clean(target).lower(), f'标题 {key}')
                fields.append((key, ' '.join(entry.split()), number))
        require(len(fields) == len(set(x[0] for x in fields)) == 105, '交叉引用数量')
        seen = 0
        values = read(plan/'tables.json')
        require({int(i) for i in values} == {2, *range(5, 24)}, '遗漏的数据表')
        for key, expect in values.items():
            table = tables[int(key)]
            actual = [[txt(c) for c in row.findall('./{*}tc')] for row in table.findall('./{*}tr')]
            require(len(actual) == len(expect), '表行数 '+key)
            for i, (left, right) in enumerate(zip(actual, expect, strict=True)):
                for j, (x, y) in enumerate(zip(left, right, strict=True)):
                    require(clean(x) == clean(y), f'表 {key} 第 {i+1} 行第 {j+1} 列，{x} / {y}')
                    seen += 1
        words = ' '.join(txt(p) for p in ps)
        all_text = ' '.join(z.read(n).decode('utf8') for n in z.namelist()
                            if n.endswith(('.xml', '.rels')))
        stale = re.compile(r'Pixel[\s_\-]*[67]|Mali[\s\-]*G710|[Tt]ensor G[12]|'
                           r'Review copy|Character chart pending|Error!|#REF!|错误!|'
                           r'15\.31%|11\.59%|13\.11%|16\.29%|592\.82|…', re.I)
        for s in (words, txt(document), all_text):
            match = stale.search(s)
            require(match is None, '残留内容 '+str(match))
        require([i for i, p in enumerate(ps) if 'Mali-G78' in txt(p)] == [233, 531],
                '文献之外的硬件描述')
        for needle in ('Xiaomi14', 'Turnip', 'RTX4060', 'K11MCH1', '7.90%', '1.61%'):
            require(needle in clean(words), '缺少 '+needle)
        media = [n for n in z.namelist() if n.startswith('word/media/')]
        drawings = document.findall('.//{*}docPr')
        require(len(media) == len(drawings) == 15 and all(p.get('descr') for p in drawings), '插图数量或替代文字')
        for i in range(2, 16):
            file = f'image{i}.png'
            require(digest(z.read('word/media/'+file)) == digest((figures/file).read_bytes()), '图像 '+file)
        abstract = len(txt(ps[26]).split())
        body = sum(len(txt(p).split()) for p in ps[181:528])
        prose = sum(len(txt(p).split()) for p in ps[181:528] if not
                    re.match(r'^(Figure|Table) \d+\.\d+\. |^CHAPTER \d|^\d+\.\d+ ', txt(p)))
        require(abstract <= 200 and 10000 <= prose <= body <= 30000, '字数范围')
        report = dict(abstractWords=abstract, chapterParagraphWords=body, proseWords=prose,
                      tables=len(tables), refreshedTables=len(values), checkedCells=seen, images=len(media),
                      checkedImages=14, references=len(refs), crossReferences=len(fields), paragraphs=len(ps))
        return fields, report


def inspect_pdf(doc, fields, final):
    links = [(i, x) for i, page in enumerate(doc)
             for x in sorted(page.get_links(), key=lambda link: link['from'].y0) if x['kind'] == pdf.LINK_GOTO]
    require(len(links) == len(fields), 'PDF 交叉引用数量')
    pages = {entry[0]: x['page'] for entry, (_, x) in zip(fields, links, strict=True)}
    chapter = pages['chapter1']
    require(pages['abstract'] < pages['contents'] < pages['symbols'] < chapter, '前置页顺序')
    labels = ['Cover']+[pdf.utils.integerToRoman(i).lower() for i in range(1, chapter)]
    labels += [str(i+1) for i in range(len(doc)-chapter)]
    titles = []
    img = set()
    for i, p in enumerate(doc):
        require(abs(p.rect.width-595) < 2 and abs(p.rect.height-842) < 2, '纸张尺寸')
        words = p.get_text('words')
        require(words and all(0 <= w[0] < w[2] <= p.rect.width and 0 <= w[1] < w[3] <= p.rect.height
                              for w in words), f'页面边界 {i+1}')
        footer = ''.join(w[4] for w in words if w[1] >= p.rect.height-76)
        require(footer == labels[i] or (not footer and (i in [0, 1] or i in
                [pages['chapter'+str(c)] for c in range(1, 7)])), f'页脚 {i+1}，{footer}')
        if final:
            require(p.get_label() == labels[i], f'页码标签 {i+1}，{p.get_label()}')
        for image in p.get_image_info():
            require(p.rect.contains(image['bbox']), f'图像边界 {i+1}')
            img.add(i)
    require(sum(len(p.get_image_info()) for p in doc) == 15, 'PDF 插图数量')
    for (key, title, number), (i, link) in zip(fields, links, strict=True):
        target = link['page']
        require(target in range(len(doc)) and labels[target] == number, '页码 '+key)
        require(scrub(title) in scrub(doc[target].get_text()), '跳转目标 '+key)
        require(pages['contents'] <= i <= pages['figures'], '索引来源 '+key)
        if title.startswith('Figure '):
            require(target in img, '图文分页 '+key)
            continue
        if title.startswith('Table ') and key != 'contents':
            continue
        level = 2 if re.match(r'^\d+\.\d+ ', title) else 1
        titles.append([level, title, target+1])
    require(len(titles) == 68, '章节数量')
    if final:
        require(doc.get_toc() == titles, 'PDF 书签')
    return titles, chapter


def verify(folder, plan, figures, author=False):
    sources = list(folder.glob('*_Thesis.docx'))
    require(len(sources) == 1, '应有一份完整论文')
    file = sources[0]
    full = file.with_suffix('.pdf')
    fields, summary = word(file, plan, figures)
    with pdf.open(full) as doc:
        titles, start = inspect_pdf(doc, fields, not author)
        if author:
            require(not doc.get_toc() and not doc.get_page_labels(), '已有书签或标签')
            doc.set_toc(titles)
            doc.set_page_labels([dict(startpage=0, prefix='Cover'), dict(startpage=1, style='r', firstpagenum=1),
                                 dict(startpage=start, style='D', firstpagenum=1)])
            content = doc.tobytes(garbage=3, deflate=True)
            with pdf.open(stream=content, filetype='pdf') as out:
                inspect_pdf(out, fields, True)
                for i, (a, b) in enumerate(zip(doc, out, strict=True)):
                    require(a.get_text('words') == b.get_text('words') and a.read_contents() == b.read_contents()
                            and a.get_pixmap().samples == b.get_pixmap().samples, f'页面内容变化 {i+1}')
                    require([(q['kind'], q.get('uri'), q.get('page')) for q in a.get_links()] ==
                            [(q['kind'], q.get('uri'), q.get('page')) for q in b.get_links()], '链接变化')
        summary.update(pdfPages=len(doc), bookmarks=len(titles), chapter1Page=start+1,
                       externalLinkAreas=sum(x['kind'] == pdf.LINK_URI for p in doc for x in p.get_links()))
    if author:
        raw = plan/'word-export.pdf'
        require(not raw.exists(), '原始导出已存在')
        with raw.open('xb') as fp:
            fp.write(full.read_bytes())
        full.write_bytes(content)
    summary.update(wordSha256=digest(file.read_bytes()), pdfSha256=digest(full.read_bytes()))
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--plan', type=Path, required=True)
    parser.add_argument('--figures', type=Path, required=True)
    parser.add_argument('--add-navigation', action='store_true')
    args = parser.parse_args()
    print(json.dumps(verify(args.folder, args.plan, args.figures, args.add_navigation), indent=2))
