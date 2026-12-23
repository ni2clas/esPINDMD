# Version of the firmware, shared by the build scripts.
#
# The version is taken from the ESPINDMD_VERSION environment variable (set by
# the release workflow) and falls back to `git describe` for local builds.

import os
import re
import subprocess

# Where the source of every published firmware can be found
REPOSITORY_URL = "https://github.com/ni2clas/esPINDMD"


def get_version(project_dir):
    version = os.environ.get("ESPINDMD_VERSION")
    if not version:
        try:
            version = subprocess.check_output(
                ["git", "describe", "--tags", "--always", "--dirty"],
                cwd=project_dir,
                stderr=subprocess.DEVNULL,
            ).decode().strip()
        except (OSError, subprocess.CalledProcessError):
            version = "0.0.0-dev"
    return version[1:] if version.startswith("v") else version


def source_url(version):
    """Link to the source of the given version, the repository itself for
    versions that can't be pinned, e.g. local builds with changes"""
    if re.fullmatch(r"\d+\.\d+\.\d+", version):
        return "%s/tree/v%s" % (REPOSITORY_URL, version)
    if not version.endswith("-dirty"):
        # git describe: <tag>-<commits>-g<hash> or just the hash
        match = re.search(r"(?:^|-g)([0-9a-f]{7,40})$", version)
        if match:
            return "%s/tree/%s" % (REPOSITORY_URL, match.group(1))
    return REPOSITORY_URL
