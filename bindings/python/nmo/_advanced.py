"""Optional project, script editing, comparison and runtime entry points."""
import ctypes as C
import json
import math
import os
import threading

from . import _check, _object_id, _text
from ._native import find_function

P, U, S, Z = C.c_void_p, C.c_uint32, C.c_char_p, C.c_size_t


class Guid(C.Structure):
    _fields_ = [("d1", U), ("d2", U)]


class Difference(C.Structure):
    _fields_ = [("kind", C.c_int), ("id", U), ("context", C.c_char * 512),
                ("sizes", Z * 2)]


class Comparison(C.Structure):
    _fields_ = [("match", C.c_int), ("objects", U), ("matched", U),
                ("managers", U), ("managers_matched", U), ("count", C.c_int),
                ("diffs", Difference * 64), ("overflow", C.c_int), ("report", C.c_char * 4096)]


def _bind(name, *args, result=C.c_int):
    # A shared build without the engine still supports document operations.
    func = find_function("nmo_" + name)
    if func is None:
        raise NotImplementedError(f"This build lacks nmo_{name}")
    func.argtypes = args
    func.restype = result
    return func


def _guid(text):
    guid = _bind("guid_parse", S, result=Guid)(text.encode("ascii"))
    if not (guid.d1 or guid.d2):
        raise ValueError(f"invalid GUID {text!r}")
    return guid


def generate(context, manifest, output):
    if not isinstance(manifest, str) and isinstance(manifest, dict):
        manifest = {"output": os.fsdecode(output), **manifest}
    raw = (manifest if isinstance(manifest, str) else json.dumps(manifest, allow_nan=False)).encode()
    _check(_bind("project_generate_json", P, S, Z, S)(
        context._handle, raw, len(raw), os.fsencode(output)), "Cannot generate project")


def compare(left, right, ignore_order):
    result = Comparison()
    _bind("comparison_result_init", P, result=None)(C.byref(result))
    flags = 0xFF | (0x100 if ignore_order else 0)
    _check(_bind("document_compare", P, P, U, P)(
        left._live(), right._live(), flags, C.byref(result)), "Cannot compare documents")
    return {"identical": bool(result.match), "objects_compared": result.objects,
            "managers_compared": result.managers, "overflow": bool(result.overflow),
            "differences": [{"type": d.kind, "id": d.id, "context": _text(d.context)}
                            for d in result.diffs[:result.count]]}


class _Scope:
    def __init__(self, document):
        self._doc = document
        self._handle = None

    def _live(self):
        if not self._handle:
            raise ValueError("scope is closed")
        if threading.get_ident() != self._owner:
            raise RuntimeError("scope must run on its owning thread")
        return self._handle

    def _open(self, name, arg_type, arg):
        doc = self._doc._writable()
        self._owner = threading.get_ident()
        self._doc._borrowed = True
        try:
            handle = P()
            _check(_bind(name, P, arg_type, P)(doc, arg, C.byref(handle)), name)
            self._handle = handle.value
        except BaseException:
            self._doc._borrowed = False
            raise

    def _close(self, name):
        _bind(name, P, result=None)(self._live())
        self._handle = None
        self._doc._borrowed = False


class ScriptEdit(_Scope):
    """Use as a context manager. Nodes, parameters and ports are identified by ID."""

    def __init__(self, document, label):
        super().__init__(document)
        self._label = label

    def __enter__(self):
        self._open("script_edit_begin", S, self._label.encode())
        return self

    def __exit__(self, typ, value, traceback):
        if not self._handle:
            return
        if typ:
            self.rollback()
            return
        try:
            self._call("validate", [U], 15)
        except BaseException:
            self.rollback()
            raise
        rc = _bind("script_edit_commit", P)(self._live())
        self._handle = None
        self._doc._borrowed = False
        _check(rc, "Cannot commit edit")

    def rollback(self):
        self._close("script_edit_rollback")

    def _call(self, action, types, *args):
        _check(_bind("script_edit_" + action, P, *types)(self._live(), *args), action)

    def _add(self, kind, types, *args):
        identifier = U()
        self._call("add_" + kind, types + [P], *args, C.byref(identifier))
        return identifier.value

    def add_node(self, graph, guid, name):
        return self._add("node", [U, Guid, S], _object_id(graph), _guid(guid), name.encode())

    def add_graph(self, parent, name):
        return self._add("graph", [U, S], _object_id(parent), name.encode())

    def add_io(self, node, name, *, output=False):
        return self._add("io", [U, C.c_int, S], _object_id(node), int(output), name.encode())

    def add_parameter(self, node, role, guid, name):
        kind = {"input": 0, "output": 1, "local": 2, "shared": 3, "setting": 4}[role]
        return self._add("parameter", [U, C.c_int, Guid, S], _object_id(node), kind,
                         _guid(guid), name.encode())

    def rename(self, node, name):
        self._call("rename_node", [U, S], _object_id(node), name.encode())

    def connect(self, source, target):
        self._call("connect_parameter", [U, U], _object_id(source), _object_id(target))

    def disconnect(self, target):
        self._call("disconnect_parameter", [U], _object_id(target))

    def set_parameter(self, parameter, value):
        self._call("set_parameter_value", [U, S], _object_id(parameter), str(value).encode())

    def link(self, graph, source, target, delay=0):
        if not 0 <= delay <= 0xFFFFFFFF:
            raise ValueError("delay outside uint32")
        return self._add("behavior_link", [U, U, U, U], _object_id(graph),
                         _object_id(source), _object_id(target), delay)


class Engine(_Scope):
    """Run and export the document's world without changing the borrowed document."""

    def __init__(self, document, mode):
        super().__init__(document)
        self._mode = {"scene": 0, "all": 1, "none": 2}[mode]

    def __enter__(self):
        self._open("engine_create", P, None)
        try:
            for pack in ("virtools", "physics", "terratools"):
                name = "bb_" + pack + "_register"
                if find_function("nmo_" + name) is not None:
                    _check(_bind(name, P)(self._live()), name)
            _check(_bind("engine_start", P, C.c_int)(self._live(), self._mode), "engine_start")
        except BaseException:
            self._close("engine_destroy")
            raise
        return self

    def __exit__(self, *exc):
        self._close("engine_destroy")

    @property
    def frame(self):
        return _bind("engine_frame", P, result=C.c_uint64)(self._live())

    def activate(self, script, active=True, reset=True):
        _check(_bind("engine_activate_script", P, U, C.c_bool, C.c_bool)(
            self._live(), _object_id(script), active, reset), "activate script")

    def step(self, delta_ms):
        if not math.isfinite(delta_ms) or delta_ms < 0 or delta_ms > 3.4028234e38:
            raise ValueError("invalid frame duration")
        _check(_bind("engine_step", P, C.c_float)(self._live(), delta_ms), "step")
        return self.frame

    def parameter(self, identifier):
        data, size, guid = P(), Z(), Guid()
        _check(_bind("engine_param_value", P, U, P, P, P)(
            self._live(), _object_id(identifier), C.byref(data), C.byref(size), C.byref(guid)),
            "read parameter")
        return C.string_at(data, size.value) if size.value else b""

    def set_parameter(self, identifier, data):
        raw = bytes(data)
        _check(_bind("engine_set_param_value", P, U, P, Z)(
            self._live(), _object_id(identifier), raw, len(raw)), "write parameter")

    def save(self, path):
        _check(_bind("engine_save_file", P, S, P, P, P)(
            self._live(), os.fsencode(path), None, None, None), "save engine")
