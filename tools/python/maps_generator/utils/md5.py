import hashlib


def md5sum(name, block_size=4096):
    d = hashlib.md5()
    with open(name, mode="rb") as f:
        buf = f.read(block_size)
        while len(buf) > 0:
            d.update(buf)
            buf = f.read(block_size)
    return d.hexdigest()


def write_md5sum(fname, name):
    with open(name, mode="w") as f:
        md5 = md5sum(fname)
        f.write(md5)


def check_md5(fname, name):
    try:
        with open(name, encoding="utf-8") as f:
            fields = f.read().split()
    except UnicodeDecodeError:
        return False
    return bool(fields and len(fields[0]) == 32 and fields[0] == md5sum(fname))


def md5_ext(name):
    return f"{name}.md5"
