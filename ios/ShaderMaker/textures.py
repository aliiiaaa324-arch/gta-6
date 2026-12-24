"""Makes the texture profile on the phone itself, from the user's own game folder: STORE/apple/bcpack/history.bcph, the console's built-in
tables that packed BC6H and BC7 textures start from. The engine reads it when the game loads the first of them (shims_gdk/src/dstorage.cpp).
It runs in the app's embedded Python with the tool a computer uses for the same work (shaders_vk/translator/tools/build_dstorage_history.py),
so the result is the same."""
import contextlib
import json
import os
import shutil
import struct
from array import array
from pathlib import Path

import maker  # first: it says where the tools are
import build_dstorage_history as history
import ttpf_mips

import _via_bcpack  # the app's own (PythonHost.cpp), in place of the program that a computer builds


def pools_of(package):
    """The texture pools that can be read."""
    found, good, why = sorted(ttpf_mips.find_pools(package)), [], ""
    for path in found:
        try:
            ttpf_mips.Pool(path).close()
            good.append(path)
        except (OSError, ValueError, IndexError, struct.error) as e:
            why = "%s: %s" % (os.path.basename(path), e)
            print("textures:", why)
    if found and not good:
        raise ValueError("no texture pool can be read, " + why)
    return good


def count(pools, tell):
    votes = array("Q", bytes(8 * history.VOTES))
    for chunk in history.bptc_chunks(pools, tell):
        _via_bcpack.count(*chunk, votes)
    return votes


def prepare(package, folder, progress=None, stop=None):
    """Makes the profile for the game in `package`, unless that is done. Returns how many texture pools the game has; without any it needs
    none. progress("textures", done, total) hears how far it is; stop() ends it with maker.Stopped."""
    own, profile = os.path.join(folder, "maker"), os.path.join(folder, "apple", "bcpack", "history.bcph")
    state, work = os.path.join(own, "textures.json"), os.path.join(own, "textures")
    tell = maker.teller(progress, stop)
    tell("textures", 0, 1000)
    pools = pools_of(package)
    now = {"files": maker.stamps([(p, os.path.relpath(p, package)) for p in pools]), "tools": maker.tools_digest(textures=True)}
    if pools and os.path.isfile(profile) and maker.read_json(state, {}) == now:
        return len(pools)
    for path in (state, profile):       # that of another game would unpack the textures wrongly
        with contextlib.suppress(FileNotFoundError):
            os.unlink(path)
    if pools:
        shutil.rmtree(work, ignore_errors=True)
        os.makedirs(work)
        try:
            history.make(pools, count, Path(work), tell=lambda part: tell("textures", int(1000 * part), 1000))
            os.makedirs(os.path.dirname(profile), exist_ok=True)
            os.replace(os.path.join(work, "history.bcph"), profile)
        finally:
            shutil.rmtree(work, ignore_errors=True)
        maker.write(state, json.dumps(now))
    return len(pools)
