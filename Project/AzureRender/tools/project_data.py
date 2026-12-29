"""Component envelopes and project JSON used by generators and replay fixtures."""
import hashlib
import json


def component(name, data, version=1):
    return {"type": name, "version": version, "data": data}


def save(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()
