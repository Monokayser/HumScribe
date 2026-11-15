"""List or extract selected members of a remote ZIP using HTTP range requests.

QA helper: the official dataset archives (Zenodo, Google Cloud Storage for MAESTRO) are far
larger than the QA download budget, but only a few members are needed. Python's zipfile
reads through a seekable file object, so a file object that turns reads into Range requests
fetches only the central directory and the chosen members.

Usage:
  python -I zip_range.py list    URL [substring]
  python -I zip_range.py extract URL OUTDIR member [member ...]
Prints the number of bytes actually transferred.
"""
import io
import os
import sys
import time
import urllib.request
import zipfile

UA = "hs-qa/1.0"


class HttpRangeFile(io.RawIOBase):
    def __init__(self, url):
        self.url = url
        self.pos = 0
        self.transferred = 0
        req = urllib.request.Request(url, method="HEAD", headers={"User-Agent": UA})
        with urllib.request.urlopen(req, timeout=60) as r:
            self.url = r.geturl()
            self.size = int(r.headers["Content-Length"])
            if r.headers.get("Accept-Ranges", "").lower() not in ("bytes",):
                print("warning: server did not advertise Accept-Ranges", file=sys.stderr)

    def seekable(self):
        return True

    def readable(self):
        return True

    def tell(self):
        return self.pos

    def seek(self, off, whence=0):
        if whence == 0:
            self.pos = off
        elif whence == 1:
            self.pos += off
        else:
            self.pos = self.size + off
        return self.pos

    def read(self, n=-1):
        if n is None or n < 0:
            n = self.size - self.pos
        if n == 0 or self.pos >= self.size:
            return b""
        end = min(self.size, self.pos + n) - 1
        for attempt in range(5):
            try:
                req = urllib.request.Request(
                    self.url, headers={"User-Agent": UA, "Range": f"bytes={self.pos}-{end}"})
                with urllib.request.urlopen(req, timeout=120) as r:
                    if r.status != 206:
                        raise RuntimeError(f"server ignored Range (status {r.status})")
                    data = r.read()
                break
            except Exception as e:  # transient network errors: retry with backoff
                if attempt == 4:
                    raise
                print(f"retry after {e}", file=sys.stderr)
                time.sleep(2 + 3 * attempt)
        self.pos += len(data)
        self.transferred += len(data)
        return data

    def readinto(self, b):
        data = self.read(len(b))
        b[: len(data)] = data
        return len(data)


def main():
    cmd, url = sys.argv[1], sys.argv[2]
    f = HttpRangeFile(url)
    # A large buffer keeps the number of requests low while reading compressed members.
    zf = zipfile.ZipFile(io.BufferedReader(f, buffer_size=1 << 20))
    if cmd == "list":
        sub = sys.argv[3] if len(sys.argv) > 3 else ""
        for zi in zf.infolist():
            if sub in zi.filename:
                print(f"{zi.file_size:12d} {zi.compress_size:12d} {zi.filename}")
    elif cmd == "extract":
        out = sys.argv[3]
        for name in sys.argv[4:]:
            dest = os.path.join(out, name.replace("/", os.sep))
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            with zf.open(name) as src, open(dest, "wb") as dst:
                while True:
                    chunk = src.read(1 << 20)
                    if not chunk:
                        break
                    dst.write(chunk)
            print("extracted", name)
    print(f"archive size {f.size} bytes, transferred {f.transferred} bytes", file=sys.stderr)


if __name__ == "__main__":
    main()
