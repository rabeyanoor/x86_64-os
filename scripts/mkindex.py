import hashlib
import os
import sys
import tarfile


def manifest(path):
    with tarfile.open(path) as tar:
        for member in tar.getmembers():
            if member.name.lstrip("./") == "MANIFEST":
                text = tar.extractfile(member).read().decode()
                return dict(line.split("=", 1) for line in text.splitlines() if "=" in line)
    return {}


def main(folder, out):
    lines = []
    for name in sorted(os.listdir(folder)):
        if not name.endswith(".pkg"):
            continue
        path = os.path.join(folder, name)
        info = manifest(path)
        with open(path, "rb") as f:
            digest = hashlib.sha256(f.read()).hexdigest()
        category = info.get("category", "Utilities").replace(" ", "-")
        lines.append("%s %s %s %s %s" % (info["name"], info["version"], digest, category, name))
    with open(out, "w") as f:
        f.write("\n".join(lines) + "\n")


main(sys.argv[1], sys.argv[2])
