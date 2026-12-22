import errno
import functools
import glob
import json
import logging
import os
import re
import shutil
from pathlib import Path
from functools import partial
from html.parser import HTMLParser
from multiprocessing.pool import ThreadPool
from typing import AnyStr
from typing import Dict
from typing import List
from typing import Optional
from urllib.parse import unquote
from urllib.parse import urljoin
from urllib.parse import urlparse
from urllib.request import url2pathname

import requests

from maps_generator.utils.md5 import check_md5
from maps_generator.utils.md5 import md5_ext

logger = logging.getLogger("maps_generator")


def is_file_uri(url: AnyStr) -> bool:
    return urlparse(url).scheme == "file"

def file_uri_to_path(url : AnyStr) -> AnyStr:
    file_uri = urlparse(url)
    file_path = file_uri.path

    # URI is something like "file://~/..."
    if file_uri.netloc == '~':
        file_path = f'~{file_uri.path}'
        return os.path.expanduser(file_path)

    return file_path

def is_executable(fpath: AnyStr) -> bool:
    return fpath is not None and os.path.isfile(fpath) and os.access(fpath, os.X_OK)


@functools.lru_cache()
def find_executable(path: AnyStr, exe: Optional[AnyStr] = None) -> AnyStr:
    if exe is None:
        if is_executable(path):
            return path
        else:
            raise FileNotFoundError(path)
    find_pattern = f"{path}/**/{exe}"
    for name in glob.iglob(find_pattern, recursive=True):
        if is_executable(name):
            return name
    raise FileNotFoundError(f"{exe} not found in {path}")


def download_file(url: AnyStr, name: AnyStr, download_if_exists: bool = True):
    logger.info(f"Trying to download {name} from {url}.")
    if not download_if_exists and os.path.exists(name):
        logger.info(f"File {name} already exists.")
        return

    if is_file_uri(url):
        # url uses 'file://' scheme
        shutil.copy2(file_uri_to_path(url), name)
        logger.info(f"File {name} was copied from {url}.")
        return

    tmp = Path(f"{name}__")
    tmp.parent.mkdir(parents=True, exist_ok=True)
    checkpoint = tmp.with_name(tmp.name + ".resume")
    _download_http(url, tmp, checkpoint)
    os.replace(tmp, name)
    checkpoint.unlink(missing_ok=True)
    logger.info(f"File {name} was downloaded from {url}.")


class _RejectedRange(Exception):
    """Retry a rejected partial response without its range."""


def _download_http(url, tmp, checkpoint):
    validator = None
    total = None
    try:
        saved_url, saved_validator, saved_total, *completion = json.loads(checkpoint.read_text(encoding="utf-8"))
        current = 0
        if saved_url == url:
            size = tmp.stat().st_size
            if completion == [True] and saved_total == size:
                return
            if not completion and isinstance(saved_validator, str):
                current = size
        if current:
            validator, total = saved_validator, saved_total
    except (FileNotFoundError, ValueError, TypeError):
        current = 0

    with requests.Session() as session:
        for attempt in range(32):
            headers = {"Accept-Encoding": "identity"}
            if current:
                headers.update({"Range": f"bytes={current}-", "If-Range": validator})

            try:
                with session.get(url, headers=headers, stream=True, timeout=(10, 60)) as response:
                    if response.status_code == 416 and current:
                        raise _RejectedRange
                    response.raise_for_status()
                    identity = response.headers.get("Content-Encoding", "identity").lower() == "identity"
                    if response.status_code == 206:
                        content_range = re.fullmatch(r"bytes (\d+)-(\d+)/(\d+)",
                                                     response.headers.get("Content-Range", ""))
                        if not current:
                            raise ValueError(f"Unexpected partial response for {url}.")
                        if identity and content_range:
                            start, end, range_total = map(int, content_range.groups())
                            validator_header = "ETag" if validator.startswith('"') else "Last-Modified"
                            valid_range = (
                                start == current and start <= end < range_total
                                and (total is None or range_total == total)
                                and response.headers.get(validator_header, validator) == validator
                            )
                        else:
                            valid_range = False
                        if not valid_range:
                            raise _RejectedRange
                        total = range_total
                        response_end = end + 1
                        mode = "ab"
                    elif response.status_code == 200:
                        # A full response means the server could not honor the range or the validator changed.
                        current = 0
                        etag = response.headers.get("ETag", "")
                        validator = etag if etag.startswith('"') else response.headers.get("Last-Modified")
                        if not identity:
                            validator = None
                        length = response.headers.get("Content-Length") if identity else None
                        response_end = total = int(length) if length is not None else None
                        mode = "wb"
                    else:
                        raise ValueError(f"Unexpected HTTP status {response.status_code} for {url}.")

                    with tmp.open(mode) as handle:
                        if mode == "wb":
                            checkpoint.write_text(json.dumps([url, validator, total]), encoding="utf-8")
                        for data in response.iter_content(chunk_size=1 << 16):
                            if response_end is not None and current + len(data) > response_end:
                                if mode == "ab":
                                    raise _RejectedRange
                                raise ValueError(f"Response exceeded the declared length for {url}.")
                            handle.write(data)
                            current += len(data)
                    if total is None or current == total:
                        complete = checkpoint.with_name(checkpoint.name + ".tmp")
                        complete.write_text(json.dumps([url, validator, current, True]), encoding="utf-8")
                        complete.replace(checkpoint)
                        return
            except _RejectedRange:
                logger.warning(f"Rejected HTTP range for {url}. Restarting the download.")
                checkpoint.unlink(missing_ok=True)
                current = 0
                continue
            except (requests.ConnectionError, requests.Timeout, requests.exceptions.ChunkedEncodingError) as error:
                if attempt == 31:
                    raise OSError(f"Download interrupted too many times: {url}") from error

            logger.warning(f"Download interrupted for {url} after {current} bytes. Retrying.")
            if not validator:
                current = 0

    raise OSError(f"Download interrupted too many times: {url}")


def is_dir(url) -> bool:
    return url.endswith("/")


class _LinkExtractor(HTMLParser):
    """Collects href values of <a> tags, e.g. from an HTML directory listing."""

    def __init__(self):
        super().__init__()
        self.hrefs = []

    def handle_starttag(self, tag, attrs):
        if tag == "a":
            self.hrefs.extend(
                value for name, value in attrs if name == "href" and value
            )


def find_files(url) -> List[AnyStr]:
    def files_list_file_scheme(path, results=None):
        if results is None:
            results = []

        for p in os.listdir(path):
            new_path = os.path.join(path, p)
            if os.path.isdir(new_path):
                files_list_file_scheme(new_path, results)
            else:
                results.append(new_path)
        return results

    def files_list_http_scheme(url, results=None):
        if results is None:
            results = []

        extractor = _LinkExtractor()
        extractor.feed(requests.get(url).text)
        for href in extractor.hrefs:
            if href == "./" or href == "../":
                continue

            new_url = urljoin(url, href)
            if is_dir(new_url):
                files_list_http_scheme(new_url, results)
            else:
                results.append(new_url)
        return results

    parse_result = urlparse(url)
    if parse_result.scheme == "file":
        return [
            f.replace(parse_result.path, "")
            for f in files_list_file_scheme(parse_result.path)
        ]
    if parse_result.scheme == "http" or parse_result.scheme == "https":
        return [f.replace(url, "") for f in files_list_http_scheme(url)]

    assert False, parse_result


def normalize_url_to_path_dict(
    url_to_path: Dict[AnyStr, AnyStr]
) -> Dict[AnyStr, AnyStr]:
    for url in list(url_to_path.keys()):
        if is_dir(url):
            path = url_to_path[url]
            del url_to_path[url]
            for rel_path in find_files(url):
                abs_url = urljoin(url, rel_path)
                url_to_path[abs_url] = unquote(os.path.join(path, rel_path))
    return url_to_path


def download_files(url_to_path: Dict[AnyStr, AnyStr], download_if_exists: bool = True):
    with ThreadPool() as pool:
        pool.starmap(
            partial(download_file, download_if_exists=download_if_exists),
            url_to_path.items(),
        )


def is_exists_file_and_md5(name: AnyStr) -> bool:
    return os.path.isfile(name) and os.path.isfile(md5_ext(name))


def is_verified(name: AnyStr) -> bool:
    return is_exists_file_and_md5(name) and check_md5(name, md5_ext(name))


def make_symlink(target: AnyStr, link_name: AnyStr):
    try:
        os.symlink(target, link_name)
    except OSError as e:
        if e.errno == errno.EEXIST:
            if os.path.islink(link_name):
                link = os.readlink(link_name)
                if os.path.abspath(target) != os.path.abspath(link):
                    raise e
            else:
                raise e
        else:
            raise e
