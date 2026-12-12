"""Static glTF 2.0 import through the native project and OBJ authoring APIs."""

import base64
from fractions import Fraction
import json
import math
from pathlib import Path
import struct
from tempfile import TemporaryDirectory
from urllib.parse import unquote, unquote_to_bytes, urlsplit

_IDENTITY = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
_MAX_CAMERA_ASPECT_COMPONENT = 0xffff


def _at(items, index):
    if type(index) is not int or not 0 <= index < len(items):
        raise ValueError(f"Invalid glTF index {index!r}")
    return items[index]


def _slice(data, offset, length):
    if offset < 0 or length < 0 or offset + length > len(data):
        raise ValueError("Invalid glTF data range")
    return memoryview(data)[offset:offset + length]


def _matrix(node):
    if "matrix" in node:
        if len(node["matrix"]) != 16 or any(k in node for k in ("rotation", "translation", "scale")):
            raise ValueError("Invalid glTF node matrix")
        return node["matrix"]
    x, y, z, w = node.get("rotation", [0, 0, 0, 1])
    a, b, c = node.get("scale", [1, 1, 1])
    tx, ty, tz = node.get("translation", [0, 0, 0])
    return [
        (1-2*y*y-2*z*z)*a, (2*x*y+2*z*w)*a, (2*x*z-2*y*w)*a, 0,
        (2*x*y-2*z*w)*b, (1-2*x*x-2*z*z)*b, (2*y*z+2*x*w)*b, 0,
        (2*x*z+2*y*w)*c, (2*y*z-2*x*w)*c, (1-2*x*x-2*y*y)*c, 0,
        tx, ty, tz, 1,
    ]


def _camera_aspect(aspect):
    limit = _MAX_CAMERA_ASPECT_COMPONENT
    if type(aspect) not in (int, float) or not 1 / limit <= aspect <= limit:
        raise ValueError(f"Perspective camera aspectRatio must be between 1/{limit} and {limit}")
    # CKCamera packs width and height into two unsigned 16-bit fields.
    # Limit the larger component by approximating a ratio no greater than one.
    ratio = Fraction(aspect)
    if ratio > 1:
        height, width = (1 / ratio).limit_denominator(limit).as_integer_ratio()
        return width, height
    return ratio.limit_denominator(limit).as_integer_ratio()


def _read(path):
    raw = path.read_bytes()
    if raw[:4] != b"glTF":
        return json.loads(raw), None
    if len(raw) < 20 or struct.unpack_from("<II", raw, 4) != (2, len(raw)):
        raise ValueError("Invalid GLB header")
    chunks = {}
    offset = 12
    while offset < len(raw):
        size, tag = struct.unpack("<I4s", _slice(raw, offset, 8))
        if size % 4 or tag in chunks:
            raise ValueError("Invalid GLB chunk")
        chunks[tag] = _slice(raw, offset + 8, size)
        offset += 8 + size
    if b"JSON" not in chunks:
        raise ValueError("Missing GLB JSON")
    return json.loads(bytes(chunks[b"JSON"])), chunks.get(b"BIN\0")


class _Scene:
    def __init__(self, path, directory):
        self.root = path.resolve().parent
        self.tmp = Path(directory)
        self.doc, binary = _read(path)
        if self.doc["asset"]["version"] != "2.0":
            raise ValueError("Expected glTF 2.0")
        if set(self.doc.get("extensionsRequired", [])) - {"KHR_lights_punctual"}:
            raise ValueError("Unsupported required glTF extension")
        if self.doc.get("animations") or self.doc.get("skins"):
            raise ValueError("Import requires a static scene without animations or skins")
        self.buffers = []
        self.objects = []
        self.visited = set()
        for i, info in enumerate(self.doc.get("buffers", [])):
            data = self.resource(info["uri"]) if "uri" in info else binary if i == 0 else None
            if data is None:
                raise ValueError("Missing glTF buffer")
            self.buffers.append(_slice(data, 0, info["byteLength"]))

    def resource(self, uri):
        if uri.startswith("data:"):
            mime, data = uri.split(",", 1)
            data = unquote_to_bytes(data)
            return base64.b64decode(data, validate=True) if mime.endswith(";base64") else data
        parts = urlsplit(uri)
        if parts.scheme or parts.netloc or parts.query or parts.fragment:
            raise ValueError("Expected a local glTF resource")
        path = (self.root / unquote(parts.path)).resolve()
        path.relative_to(self.root)
        return path.read_bytes()

    def view(self, index):
        info = _at(self.doc["bufferViews"], index)
        data = _at(self.buffers, info["buffer"])
        return _slice(data, info.get("byteOffset", 0), info["byteLength"])

    def values(self, index, dimensions):
        a = _at(self.doc["accessors"], index)
        if "sparse" in a or a["type"] != ("SCALAR" if dimensions == 1 else f"VEC{dimensions}"):
            raise ValueError("Unsupported glTF accessor")
        kind = a["componentType"]
        formats = {5121: "B", 5123: "H", 5125: "I", 5126: "f"}
        if kind not in formats or (dimensions == 1 and (kind == 5126 or a.get("normalized"))):
            raise ValueError("Invalid glTF component type")
        item = struct.Struct("<" + formats[kind] * dimensions)
        data = self.view(a["bufferView"])
        stride = _at(self.doc["bufferViews"], a["bufferView"]).get("byteStride", item.size)
        offset, count = a.get("byteOffset", 0), a["count"]
        if stride < item.size or count <= 0 or offset < 0 or offset + (count-1)*stride + item.size > len(data):
            raise ValueError("Invalid glTF accessor range")
        for i in range(count):
            values = item.unpack_from(data, offset + i * stride)
            if not all(map(math.isfinite, values)):
                raise ValueError("Non-finite glTF coordinate")
            if a.get("normalized"):
                if kind not in (5121, 5123):
                    raise ValueError("Unsupported normalized component")
                values = tuple(v / (255 if kind == 5121 else 65535) for v in values)
            yield values

    def material(self, index):
        src = _at(self.doc["materials"], index)
        pbr = src.get("pbrMetallicRoughness", {})
        result = {"color": pbr.get("baseColorFactor", [1, 1, 1, 1])}
        if "baseColorTexture" in pbr:
            ref = pbr["baseColorTexture"]
            if ref.get("texCoord", 0) != 0:
                raise ValueError("Base color texture must use TEXCOORD_0")
            image = _at(self.doc["textures"], ref["index"])["source"]
            info = _at(self.doc["images"], image)
            data = self.resource(info["uri"]) if "uri" in info else self.view(info["bufferView"])
            suffix = ".png" if data[:4] == b"\x89PNG" else ".jpg" if data[:2] == b"\xff\xd8" else None
            if not suffix:
                raise ValueError("Expected PNG or JPEG texture")
            path = self.tmp / f"image{image}{suffix}"
            path.write_bytes(data)
            result["texture"] = str(path)
        return result

    def mesh(self, obj, p):
        if p.get("mode", 4) != 4 or p.get("targets"):
            raise ValueError("Only static triangle primitives are supported")
        path = self.tmp / (obj["id"] + ".obj")
        attrs = p["attributes"]
        count = _at(self.doc["accessors"], attrs["POSITION"])["count"]
        with path.open("w", encoding="ascii") as out:
            for key, tag, width in (("POSITION", "v", 3), ("TEXCOORD_0", "vt", 2), ("NORMAL", "vn", 3)):
                if key not in attrs:
                    continue
                if _at(self.doc["accessors"], attrs[key])["count"] != count:
                    raise ValueError("Attribute count mismatch")
                for v in self.values(attrs[key], width):
                    coords = (v[0], v[1], -v[2]) if width == 3 else v
                    print(tag, *coords, file=out)
            indices = (v[0] for v in self.values(p["indices"], 1)) if "indices" in p else iter(range(count))
            face = []
            for i in indices:
                if i >= count:
                    raise ValueError("Invalid triangle index")
                k = str(i + 1)
                uv = k if "TEXCOORD_0" in attrs else ""
                face.append(f"{k}/{uv}/{k}" if "NORMAL" in attrs else f"{k}/{k}" if uv else k)
                if len(face) == 3:
                    print("f", face[0], face[2], face[1], file=out)
                    face.clear()
            if face:
                raise ValueError("Incomplete triangle")
        obj["mesh"] = {"obj": str(path)}
        if "material" in p:
            obj["material"] = self.material(p["material"])

    def visit(self, index, parent=None, base=_IDENTITY):
        node = _at(self.doc["nodes"], index)
        if index in self.visited:
            raise ValueError("Repeated glTF node")
        self.visited.add(index)
        local = _matrix(node)
        world = [sum(base[4*k+r] * local[4*c+k] for k in range(4)) for c in range(4) for r in range(4)]
        transform = {"matrix": [-v if i in (2, 6, 8, 9, 11, 14) else v for i, v in enumerate(world)]}
        obj = {"id": f"node{index}", "name": node.get("name") or f"Node {index}",
               "class": "CK3dObject", "transform": transform}
        if parent:
            obj["parent"] = parent
        self.objects.append(obj)
        light = node.get("extensions", {}).get("KHR_lights_punctual")
        if "camera" in node:
            camera = _at(self.doc["cameras"], node["camera"])
            if camera["type"] != "perspective" or light:
                raise ValueError("Expected a perspective camera without a light")
            p = camera["perspective"]
            width, height = _camera_aspect(p.get("aspectRatio", 4 / 3))
            # Convert the vertical FOV using the same aspect the file will store.
            fov = 2 * math.atan(math.tan(p["yfov"] / 2) * (width / height))
            obj.update({"class": "CKCamera",
                        "camera": {"fov": fov, "near": p["znear"], "far": p.get("zfar", 10000)},
                        "fields": {"aspect_width": str(width), "aspect_height": str(height)}})
        elif light:
            l = _at(self.doc["extensions"]["KHR_lights_punctual"]["lights"], light["light"])
            obj.update({"class": "CKLight", "light": {"type": l["type"], "range": l.get("range", 5000),
                                                       "diffuse": l.get("color", [1, 1, 1]) + [1]}})
        if "mesh" in node:
            primitives = _at(self.doc["meshes"], node["mesh"])["primitives"]
            for i, primitive in enumerate(primitives):
                part = obj
                if len(primitives) != 1 or obj["class"] != "CK3dObject":
                    part = {"id": f"part{index}_{i}", "parent": obj["id"], "class": "CK3dObject",
                            "name": f"{obj['name']} {i+1}", "transform": transform}
                    self.objects.append(part)
                self.mesh(part, primitive)
        for child in node.get("children", []):
            self.visit(child, obj["id"], world)


def import_gltf(context, source, output):
    path = Path(source)
    if path.resolve() == Path(output).resolve():
        raise ValueError("Choose a different output file")
    with TemporaryDirectory() as directory:
        try:
            scene = _Scene(path, directory)
            doc = scene.doc
            if doc.get("scenes"):
                roots = _at(doc["scenes"], doc.get("scene", 0)).get("nodes", [])
            else:
                children = {c for n in doc["nodes"] for c in n.get("children", [])}
                roots = [i for i in range(len(doc["nodes"])) if i not in children]
            for index in roots:
                scene.visit(index)
            if not scene.objects:
                raise ValueError("No nodes in scene")
        except (KeyError, TypeError, struct.error, RecursionError) as exc:
            raise ValueError(f"Invalid glTF scene in {path}") from exc
        return context.generate({"version": 1, "document": {"name": path.stem}, "output": str(output),
                                 "scenes": [{"name": "Level", "objects": scene.objects}]}, output)
