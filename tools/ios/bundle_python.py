#!/usr/bin/env python3
"""Puts the embedded Python into the app's bundle, for the shader maker (ios/ShaderMaker): the framework, its standard library, and
maker.py and textures.py with every script they can import.

iOS loads compiled code from Frameworks/ only. So each compiled module of the standard library becomes Frameworks/NAME.framework, and a
text file with that path (.fwork) takes its place in lib-dynload: PEP 730, and what the package's own build/utils.sh does.

  bundle_python.py PortBeta.app Python.xcframework [--simulator]
"""
import argparse
import ast
import os
import plistlib
import shutil
import stat
import sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCRIPTS = [os.path.join(REPO, *p) for p in (("ios", "ShaderMaker"), ("shaderc_msl", "tools"), ("d3d12_metal", "tools"),
                                            ("shaders_vk", "translator", "tools"), ("shaders_vk", "translator-fork", "tools"))]
DATA = [os.path.join(SCRIPTS[3], "gfx10_formats.json")]  # what a script opens beside itself
# Of the standard library: tests, desktop programs, and what needs another process or a module left out below.
NOT_COPIED = {"test", "idlelib", "tkinter", "turtledemo", "turtle.py", "ensurepip", "venv", "pydoc_data", "sqlite3", "curses", "dbm",
              "multiprocessing", "site-packages", "__pycache__", "__phello__", "__hello__.py"}
# hashlib uses _sha2 and the like without _hashlib. The rest is for tests and East Asian encodings.
NO_MODULE = ("_ssl", "_hashlib", "_sqlite3", "_dbm", "_lsprof", "_codecs_", "_multibytecodec", "_test", "_ctypes_test", "_xx", "xx")


def scripts(first=("maker", "textures")):
    """The files of these and of everything they can import, also from inside a function."""
    found, todo = {}, list(first)
    while todo:
        name = todo.pop()
        path = next((p for p in (os.path.join(d, name + ".py") for d in SCRIPTS) if os.path.isfile(p)), None)
        if name in found or not path:
            continue
        found[name] = path
        with open(path, encoding="utf-8") as f:
            tree = ast.parse(f.read(), path)
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                todo += [a.name.split(".")[0] for a in node.names]
            elif isinstance(node, ast.ImportFrom) and not node.level:
                todo.append(node.module.split(".")[0])
    return [found[n] for n in sorted(found)]


def module_framework(app, identifier, minimum, library, folder):
    """One compiled module, lib-dynload/NAME.cpython-….so, as a framework, and the text file that names it."""
    base = os.path.basename(library)
    name = base.split(".")[0]
    inside = "Frameworks/%s.framework/%s" % (name, name)
    placed = os.path.join(folder, base[:-len(".so")] + ".fwork")
    target = os.path.join(app, *inside.split("/"))
    os.makedirs(os.path.dirname(target))
    shutil.copyfile(library, target)
    os.chmod(target, 0o755)
    with open(placed, "w", encoding="utf-8") as f:
        f.write(inside + "\n")
    with open(target + ".origin", "w", encoding="utf-8") as f:
        f.write(os.path.relpath(placed, app).replace(os.sep, "/") + "\n")
    with open(os.path.join(os.path.dirname(target), "Info.plist"), "wb") as f:
        plistlib.dump({"CFBundleDevelopmentRegion": "en", "CFBundleExecutable": name, "CFBundleName": name,
                       "CFBundleIdentifier": identifier + ".python." + name.strip("_").replace("_", "-"),
                       "CFBundleInfoDictionaryVersion": "6.0", "CFBundlePackageType": "FMWK", "CFBundleShortVersionString": "1.0",
                       "CFBundleVersion": "1", "CFBundleSupportedPlatforms": minimum[1], "MinimumOSVersion": minimum[0]}, f)


def bundle(app, package, simulator, processor="arm64"):
    part = os.path.join(package, "ios-arm64_x86_64-simulator" if simulator else "ios-arm64")
    with open(os.path.join(app, "Info.plist"), "rb") as f:
        identifier = plistlib.load(f)["CFBundleIdentifier"]
    with open(os.path.join(part, "Python.framework", "Info.plist"), "rb") as f:
        info = plistlib.load(f)
    minimum = info["MinimumOSVersion"], info["CFBundleSupportedPlatforms"]
    version = next(n for n in sorted(os.listdir(os.path.join(package, "lib"))) if n.startswith("python3."))
    for folder in ("Frameworks", "python"):
        shutil.rmtree(os.path.join(app, folder), ignore_errors=True)
    shutil.copytree(os.path.join(part, "Python.framework"), os.path.join(app, "Frameworks", "Python.framework"),
                    ignore=shutil.ignore_patterns("Headers"))
    library = os.path.join(app, "python", "lib", version)
    shutil.copytree(os.path.join(package, "lib", version), library, ignore=lambda _, names: NOT_COPIED.intersection(names))
    dynload = os.path.join(library, "lib-dynload")
    os.makedirs(dynload, exist_ok=True)
    compiled = os.path.join(part, "lib-" + processor, version, "lib-dynload")
    modules = [n for n in sorted(os.listdir(compiled)) if n.endswith(".so") and not n.startswith(NO_MODULE)]
    for name in modules:
        module_framework(app, identifier, minimum, os.path.join(compiled, name), dynload)
    tools = os.path.join(app, "python", "tools")
    os.makedirs(tools)
    ours = scripts()
    for path in ours + DATA:
        shutil.copyfile(path, os.path.join(tools, os.path.basename(path)))
    licences = os.path.join(app, "Licenses")
    os.makedirs(licences, exist_ok=True)
    shutil.copyfile(os.path.join(package, "lib", version, "LICENSE.txt"), os.path.join(licences, "Python-LICENSE.txt"))
    for part, file, name in (("spirv-cross", "LICENSE", "SPIRV-Cross"), ("spirv-tools", "LICENSE", "SPIRV-Tools"),
                             ("spirv-tools", "LICENSE-Headers", "SPIRV-Headers")):
        shutil.copyfile(os.path.join(REPO, "ios", "third_party", part, file), os.path.join(licences, name + "-LICENSE.txt"))
    return len(modules), len(ours)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("app")
    ap.add_argument("package", help="Python.xcframework of https://github.com/beeware/Python-Apple-support")
    ap.add_argument("--simulator", action="store_true")
    ap.add_argument("--processor", default="arm64", choices=("arm64", "x86_64"), help="x86_64: the Simulator of an Intel Mac")
    a = ap.parse_args()
    # Xcode puts the bundle's real place into the environment of its script phases (ios/cmake/copy_resources.cmake).
    here = [os.environ.get(k) for k in ("TARGET_BUILD_DIR", "FULL_PRODUCT_NAME")]
    app = os.path.join(*here) if all(here) else a.app
    modules, ours = bundle(app, a.package, a.simulator, a.processor)
    size = sum(os.lstat(os.path.join(d, n)).st_size for part in ("Frameworks", "python") for d, _, names in os.walk(os.path.join(app, part))
               for n in names)
    print("Python: %d compiled modules, %d scripts of the shader maker, %.1f MB" % (modules, ours, size / 1e6))


if __name__ == "__main__":
    main()
