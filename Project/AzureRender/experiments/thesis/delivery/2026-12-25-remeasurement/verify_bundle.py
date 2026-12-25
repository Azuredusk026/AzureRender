"""核对论文交付清单、原始数据和本地压缩包，可选解压离线复算输入。"""
from argparse import ArgumentParser
from hashlib import file_digest
import json
from pathlib import Path, PurePosixPath
import shutil
from zipfile import ZipFile


def require(ok, message):
    if not ok:
        raise ValueError(message)


def local(folder, name):
    path = PurePosixPath(name)
    require(name == str(path) and not path.is_absolute() and '..' not in path.parts and
            all(not s.endswith(('.', ' ')) for s in path.parts) and ':' not in name and
            '\\' not in name and name.strip(), '路径 '+name)
    item = folder.joinpath(*path.parts)
    require(item.resolve().is_relative_to(folder.resolve()) and not item.is_symlink(), '路径越界')
    return item


def archive(source, target=None):
    with ZipFile(source) as z:
        names = z.namelist()
        require(len({v.casefold() for v in names}) == len(names), '压缩包内同名文件')
        checksums = json.loads(z.read('sha256.json'))
        require(set(names)==set(checksums)|{'sha256.json'}, '压缩包内容清单')
        for name, digest in checksums.items():
            item = local(target or source.parent, name)
            require(item.suffix.lower() not in {'.jks','.keystore','.apk','.so','.dll','.exe','.glb','.fbx',
                                                '.obj','.dds','.zip','.azcache'}, '未授权的文件 '+name)
            with z.open(name) as fp:
                require(file_digest(fp, 'sha256').hexdigest() == digest, name)
            if target is not None:
                require(item.suffix.lower() in {'.csv','.json','.gz','.rgba','.log','.png','.azurelevel',
                                                '.bmp','.ppm','.txt'}, '解压类型 '+name)
                item.parent.mkdir(parents=True, exist_ok=True)
                with z.open(name) as inp, item.open('xb') as out:
                    shutil.copyfileobj(inp, out)
                with item.open('rb') as fp:
                    require(file_digest(fp, 'sha256').hexdigest() == digest, '写入校验 '+name)
        return len(checksums)


def verify(folder, private, unpack, images):
    if unpack is not None:
        require(not unpack.exists() and not unpack.resolve().is_relative_to(folder.resolve()),
                '请指定交付目录以外的新建解压路径')
    require(not images or (private and unpack is not None), '图像复核需要本地材料和解压目录')
    checksums = json.loads((folder/'sha256.json').read_bytes())
    inputs = [name for name in checksums if private or not name.startswith('_local/')]
    require(any(name.endswith('_Thesis.docx') for name in inputs) and 'measurement-data.zip' in inputs,
            '交付件不完整')
    result = {}
    for name in inputs:
        item = local(folder, name)
        with item.open('rb') as stream:
            require(file_digest(stream, 'sha256').hexdigest()==checksums[name], name)
        if item.suffix=='.zip':
            extract = name=='measurement-data.zip' or (images and name=='_local/character-images.zip')
            result[name] = archive(item, unpack if extract else None)
    return dict(checkedFiles=len(inputs), checkedMembers=result)


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    parser.add_argument('--private', action='store_true', help='核对本地受限材料')
    parser.add_argument('--unpack', type=Path, help='解压测量记录至新目录')
    parser.add_argument('--images', action='store_true', help='同时解压角色图像')
    args = parser.parse_args()
    print(json.dumps(verify(**vars(args)), ensure_ascii=False, indent=2))
