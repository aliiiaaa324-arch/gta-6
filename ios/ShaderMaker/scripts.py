"""The app's scripts as texts that a person can change on the phone (developer build): runs the changed ones in the place of the app's own,
says what is wrong with one before it runs, and names the line where an error was raised, which the app opens."""
import importlib.machinery
import importlib.util
import os
import sys
import traceback

LIBRARY = os.path.dirname(os.path.abspath(traceback.__file__)) + os.sep
changed = {}    # name of a module: the file with its changed text


def original(name):
    spec = importlib.machinery.PathFinder.find_spec(name)
    return spec and spec.origin


class Loader(importlib.machinery.SourceFileLoader):
    """The changed text runs in the original's place and finds what lies beside that; a traceback names the text that ran."""

    def exec_module(self, module):
        module.__file__ = original(module.__name__)
        super().exec_module(module)


class Finder:
    @staticmethod
    def find_spec(name, path=None, target=None):
        if name not in changed or not original(name):
            return None
        return importlib.util.spec_from_file_location(name, changed[name], loader=Loader(name, changed[name]))


def use(table):
    """Before the scripts are imported. `table` names the changed ones, one in a line: NAME.py, a tab, the file with its text (from the
    table's folder), which has the same name."""
    with open(table, encoding="utf-8") as f:
        for line in f:
            name, file = line.rstrip("\n").split("\t")
            changed[name[:-len(".py")]] = os.path.join(os.path.dirname(table), file)
    sys.meta_path.insert(0, Finder)


def digest(wanted):
    """Of the changed scripts whose file name is wanted, "" without any. Each text lies in a folder named after its contents."""
    return "".join("+%s:%s" % (name, os.path.basename(os.path.dirname(changed[name]))) for name in sorted(changed) if wanted(name + ".py"))


def place(error):
    """" (NAME.py, line N)": the last line of the app's scripts that an exception went through."""
    found = ""
    for frame, line in traceback.walk_tb(error.__traceback__):
        file = frame.f_code.co_filename
        if not file.startswith((LIBRARY, "<")):
            found = " (%s, line %d)" % (os.path.basename(file), line)
    return found


def tell(error):
    """An exception in one line with its place, and below that the way there. One with `plain` is a sentence for the person already."""
    if getattr(error, "plain", False):
        return str(error)
    words = "%s: %s" % (type(error).__name__, error) if str(error) else type(error).__name__
    where = "" if isinstance(error, SyntaxError) else place(error)    # that one says it itself, in the same form
    return " ".join(words.split()) + where + "\n" + "".join(traceback.format_exception(error))


def check(text, name):
    """What is wrong with a script: [(line, column, whether it cannot run, words)]. That nothing defines a name is a warning here: Python
    itself says so only when the line runs."""
    import ast
    import warnings
    with warnings.catch_warnings(record=True) as said:
        warnings.simplefilter("always")
        try:
            tree = ast.parse(text, name)
            compile(tree, name, "exec")
        except SyntaxError as e:
            return [(e.lineno or 1, e.offset or 0, True, e.msg)]
        except (ValueError, RecursionError, MemoryError) as e:
            return [(1, 0, True, str(e) or type(e).__name__)]
    notes, lines = [(w.lineno, 0, False, str(w.message)) for w in said], text.split("\n")
    for node in undefined(text, name, tree):
        before = lines[node.lineno - 1].encode()[:node.col_offset].decode(errors="replace")
        notes.append((node.lineno, len(before) + 1, False, "nothing here is called " + node.id))
    return sorted(notes)


def undefined(text, name, tree):
    """The uses of names that neither the script nor Python defines."""
    import ast
    import builtins
    import symtable
    if any(isinstance(n, ast.ImportFrom) and n.names[0].name == "*" for n in ast.walk(tree)):
        return []
    top = symtable.symtable(text, name, "exec")
    known = set(dir(builtins)) | {"__annotations__", "__builtins__", "__file__", "__path__"}
    known |= {s.get_name() for s in top.get_symbols() if s.is_assigned() or s.is_imported() or s.is_namespace() or s.is_annotated()}
    used, tables = set(), [top]
    while tables:
        table = tables.pop()
        tables += table.get_children()
        for s in table.get_symbols():
            if s.is_declared_global() and s.is_assigned():
                known.add(s.get_name())
            if s.is_referenced() and (s.is_global() or table is top):
                used.add(s.get_name())
    return [n for n in ast.walk(tree) if isinstance(n, ast.Name) and isinstance(n.ctx, ast.Load) and n.id in used - known]
