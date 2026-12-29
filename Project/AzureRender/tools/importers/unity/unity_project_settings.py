"""Read bounded Unity project settings without changing the Assets/ path policy."""
from hashlib import sha256

from unity_source import HEADER, load_document


def read_settings(project, name, digests=None):
    documents = {"GraphicsSettings": "GraphicsSettings", "QualitySettings": "QualitySettings",
                 "ProjectSettings": "PlayerSettings"}
    document = documents[name]
    path = project.root / "ProjectSettings" / (name + ".asset")
    if not path.exists():
        return {}
    if path.resolve(strict=True) != path or path.stat().st_size > project.max_asset_bytes:
        raise ValueError("Invalid Unity project settings source")
    raw = path.read_bytes()
    text = raw.decode("utf-8-sig")
    headers = list(HEADER.finditer(text))
    if len(headers) != 1:
        raise ValueError("Expected one Unity " + name + " document")
    if digests is not None:
        digests[path.relative_to(project.root).as_posix()] = sha256(raw).hexdigest()
    return load_document(text[headers[0].end():])[document]


def linear_project(project, digests=None):
    value = read_settings(project, "ProjectSettings", digests).get("m_ActiveColorSpace", 0)
    if str(value) not in ("0", "1"):
        raise ValueError("Unknown Unity color space")
    return str(value) == "1"
