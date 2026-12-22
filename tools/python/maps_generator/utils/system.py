import os
import sys


def generator_lease_options():
    """Keep scheduler locks open in native tools that can outlive Python."""
    descriptors = os.environ.get("HIKINGBOOK_GENERATOR_LEASE_FDS")
    return {"pass_fds": tuple(map(int, descriptors.split(",")))} if descriptors else {}


def total_virtual_memory():
    if sys.platform.startswith("linux"):
        return os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES")
    else:
        return 0
