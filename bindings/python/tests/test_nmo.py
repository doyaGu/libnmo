"""Tests of the Python binding against the shared libnmo.

Run from the repository root with NMO_LIBRARY set to the shared library:
    NMO_LIBRARY=build/libnmo.dylib PYTHONPATH=bindings/python \
        python3 -m unittest discover -s bindings/python/tests

data/box.cmo, a textured cube, is what the tests read, so they run where the
Virtools samples are not (CI). libnmo's project layer made it from box.json:
    nmo patch apply --project bindings/python/tests/data/box.json \
        -o bindings/python/tests/data/box.cmo
The Corpus cases also read Virtools samples under data/ when they are there.
"""

import ctypes
import json
import os
import struct
import subprocess
from pathlib import Path
import tempfile
import unittest

import nmo
from nmo import _native

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
SAMPLE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "data", "box.cmo")
P_BOX = os.path.join(ROOT, "data", "Ballance", "P_Box.nmo")
BTE = os.path.join(ROOT, "data", "Demo", "BTE.cmo")


def need(path):
    if not os.path.exists(path):
        raise unittest.SkipTest(f"{path} is not here")


def read_glb_header(path):
    with open(path, "rb") as glb:
        return struct.unpack("<III", glb.read(12))


def read_glb_json(path):
    data = path.read_bytes()
    size = struct.unpack_from("<I", data, 12)[0]
    return json.loads(data[20:20 + size])


class NativeLayout(unittest.TestCase):
    def test_structs_match_the_c_defaults(self):
        # A field out of place would put these at the wrong offsets
        options = _native.lib.nmo_load_options_default()
        self.assertEqual(0, options.profile)
        self.assertEqual(4096, options.max_included_name_len)
        self.assertEqual(512 * 1024 * 1024, options.max_included_file_size)
        self.assertEqual(512 * 1024 * 1024, options.max_unpacked_size)
        self.assertEqual(1 << 20, options.max_object_count)
        self.assertFalse(options.collect_perf_stats)
        self.assertIsNone(options.perf_stats)
        gltf = _native.lib.nmo_gltf_export_options_default()
        self.assertTrue(gltf.embed_textures)
        self.assertTrue(gltf.apply_color_key)

    def test_ctypes_struct_layouts_match_c_headers(self):
        observer = os.environ.get("NMO_ABI_OBSERVER")
        if not observer:
            if os.environ.get("NMO_REQUIRE_ABI_OBSERVER") == "1":
                self.fail("NMO_REQUIRE_ABI_OBSERVER=1 but NMO_ABI_OBSERVER is not set")
            raise unittest.SkipTest("NMO_ABI_OBSERVER is not set")

        raw = subprocess.check_output([observer], text=True)
        specs = json.loads(raw)
        bindings = {
            "ContextDesc": _native.ContextDesc,
            "LoadOptions": _native.LoadOptions,
            "FileInfo": _native.FileInfo,
            "GltfExportOptions": _native.GltfExportOptions,
            "GltfExportStats": _native.GltfExportStats,
        }
        self.assertEqual(set(bindings), set(specs))

        for name, struct_cls in bindings.items():
            spec = specs[name]
            with self.subTest(struct=name):
                self.assertEqual(spec["size"], ctypes.sizeof(struct_cls))
                py_fields = [field_name for field_name, _ in struct_cls._fields_]
                c_fields = [field["name"] for field in spec["fields"]]
                self.assertEqual(c_fields, py_fields)
                for field in spec["fields"]:
                    descriptor = getattr(struct_cls, field["name"])
                    self.assertEqual(field["offset"], descriptor.offset)
                    self.assertEqual(field["size"], descriptor.size)

    def test_version(self):
        self.assertRegex(nmo.version(), r"^\d+\.\d+\.\d+")

    def test_abi_version_validation(self):
        _native._validate_abi_version(0x000300, "libnmo")
        _native._validate_abi_version(0x000305, "libnmo")
        with self.assertRaises(ImportError):
            _native._validate_abi_version(0x000400, "libnmo")

    def test_context_manager_and_partial_init_cleanup(self):
        with nmo.Context() as ctx:
            with ctx.open(SAMPLE) as doc:
                self.assertGreater(len(doc), 0)
        self.assertIsNone(ctx._handle)

        uninitialized = nmo.Context.__new__(nmo.Context)
        uninitialized.close()
        del uninitialized


class Reading(unittest.TestCase):
    def test_objects_classes_and_fields(self):
        with nmo.open(SAMPLE) as doc:
            self.assertEqual(9, doc.info.file_version)
            self.assertEqual(doc.info.object_count, len(doc))
            self.assertTrue(doc.info.crc_ok)
            self.assertFalse(doc.partial)
            names = {obj.name for obj in doc}
            self.assertTrue({"Box", "Box_Mesh", "Box_Texture", "Camera"} <= names)
            box = doc.objects("CK3dObject")[0]
            self.assertEqual("Box", box.name)
            self.assertEqual("CK3dObject", box.class_name)
            self.assertEqual({"Box", "Camera"}, {obj.name for obj in doc.objects("CK3dEntity")})
            self.assertTrue(box.is_a("CKBeObject"))
            self.assertFalse(box.is_a("CKMesh"))
            self.assertEqual([box], doc.objects("CK3dObject", derived=False))
            self.assertEqual([box], doc.objects(name="Box"))
            self.assertEqual(box, doc[box.id])
            fields = box.fields
            self.assertTrue(fields["world_matrix"].endswith("1, 2, 3, 1)"))
            self.assertIn("priority", fields)
            snapshot = box.to_dict()
            self.assertEqual(box.id, snapshot["id"])
            self.assertEqual("CK3dObject", snapshot["class_name"])
            with self.assertRaises(KeyError):
                doc[0x7FFFFFFF]
            with self.assertRaises(ValueError):
                doc.objects("NoSuchClass")

    def test_object_table_profile_reads_states_on_request(self):
        with nmo.open(SAMPLE, profile="objects") as doc:
            self.assertTrue(doc.partial)
            box = doc.objects("CK3dObject")[0]
            self.assertEqual({}, box.fields)
            box.load_state()
            self.assertIn("world_matrix", box.fields)
            with self.assertRaises(nmo.NmoError):
                box.set(priority=1)

    def test_errors_carry_the_status(self):
        with self.assertRaises(nmo.NmoError) as caught:
            nmo.open(os.path.join(ROOT, "no such file.nmo"))
        self.assertNotEqual(0, caught.exception.status)
        with self.assertRaises(ValueError):
            nmo.open(SAMPLE, profile="everything")


class Writing(unittest.TestCase):
    def test_object_id_does_not_wrap(self):
        with nmo.open(SAMPLE) as doc:
            for invalid in (2**32 + 4, 4 - 2**32, 0):
                with self.assertRaises(KeyError):
                    doc[invalid].set(priority=17)
                with self.assertRaises(KeyError):
                    nmo.Object(doc, invalid)
            with self.assertRaises(AttributeError):
                doc[4].id = 2**32 + 4
            self.assertEqual(0, doc[4].fields["priority"])

    def test_fields_written_are_saved(self):
        with tempfile.TemporaryDirectory() as scratch:
            out = os.path.join(scratch, "box.cmo")
            matrix = "(1, 0, 0, 0; 0, 1, 0, 0; 0, 0, 1, 0; 7, 8, 9, 1)"
            with nmo.open(SAMPLE) as doc:
                box = doc.objects("CK3dObject")[0]
                self.assertEqual(2, box.set(priority=5, world_matrix=matrix))
                self.assertEqual(5, box.fields["priority"])
                with self.assertRaises(KeyError):
                    box.set(no_such_field=1)
                doc.save(out)
            with nmo.open(out) as again:
                box = again.objects("CK3dObject")[0]
                self.assertEqual(5, box.fields["priority"])
                self.assertEqual(matrix, box.fields["world_matrix"])

    def test_gltf_export(self):
        with tempfile.TemporaryDirectory() as scratch:
            out = os.path.join(scratch, "box.glb")
            with nmo.open(SAMPLE) as doc:
                stats = doc.export_gltf(out)
            self.assertEqual(1, stats["meshes"])
            self.assertEqual(12, stats["triangles"])
            self.assertEqual(1, stats["images_embedded"])
            magic, version, length = read_glb_header(out)
            self.assertEqual(0x46546C67, magic)
            self.assertEqual(2, version)
            self.assertEqual(os.path.getsize(out), length)

    def test_closed_document(self):
        doc = nmo.open(SAMPLE)
        box = next(iter(doc))
        doc.close()
        with self.assertRaises(ValueError):
            len(doc)
        with self.assertRaises(ValueError):
            box.name


class Corpus(unittest.TestCase):
    """The same calls on files Virtools wrote."""

    def test_reads_a_virtools_file(self):
        need(P_BOX)
        with nmo.open(P_BOX) as doc:
            self.assertEqual(8, doc.info.file_version)
            self.assertTrue(doc.info.crc_ok)
            box = doc.objects("CK3dEntity")[0]
            self.assertEqual("P_Box_MF", box.name)
            self.assertIn("world_matrix", box.fields)

    def test_exports_a_virtools_scene(self):
        need(BTE)
        with tempfile.TemporaryDirectory() as scratch:
            out = os.path.join(scratch, "bte.glb")
            with nmo.open(BTE) as doc:
                stats = doc.export_gltf(out)
            self.assertGreater(stats["nodes"], 0)
            self.assertGreater(stats["images_embedded"], 0)
            self.assertEqual(os.path.getsize(out), read_glb_header(out)[2])


class Authoring(unittest.TestCase):
    def project(self):
        leaf = {"id": "nop", "guid": "302561c4-0d282980"}
        nested = {"inputs": ["go"], "blocks": [leaf],
                  "links": [{"from": ["$", 0], "to": ["nop", 0]}]}
        graph = {"blocks": [{"id": "inner", "graph": nested}],
                 "links": [{"from": ["$", 0], "to": ["inner", 0]}]}
        obj = {"name": "Box", "class": "CK3dObject", "scripts": [{"name": "Script", "graph": graph}]}
        return {"version": 1, "document": {"name": "Demo"},
                "scenes": [{"name": "Level", "objects": [obj]}]}

    def test_graph_transaction_compare_and_runtime(self):
        with tempfile.TemporaryDirectory() as temp, nmo.Context() as ctx:
            path = Path(temp) / "graph.cmo"
            with ctx.generate(self.project(), path) as doc, ctx.open(path) as original:
                node = doc.objects(name="nop")[0].id
                with self.assertRaisesRegex(RuntimeError, "cancel"):
                    with doc.edit() as edit:
                        edit.rename(node, "discard")
                        with self.assertRaises(RuntimeError):
                            doc.close()
                        raise RuntimeError("cancel")
                self.assertTrue(doc.compare(original)["identical"])
                with doc.edit() as edit:
                    edit.rename(node, "saved")
                changes = doc.compare(original)
                self.assertFalse(changes["identical"])
                self.assertEqual(changes["differences"][0]["id"], node)
                if _native.find_function("nmo_engine_create") is not None:
                    saved = path.with_name("runtime.cmo")
                    with doc.engine(start="all") as engine:
                        self.assertEqual(0, engine.frame)
                        self.assertEqual(1, engine.step(10))
                        engine.save(saved)
                    with ctx.open(saved) as runtime:
                        self.assertEqual(1, len(runtime.objects(name="saved")))

    def test_manifest_rejects_bad_graph_and_unbound_message(self):
        with tempfile.TemporaryDirectory() as temp, nmo.Context() as ctx:
            path = Path(temp) / "graph.cmo"
            for invalid in ({"message": "ignored"}, {"message": 1},
                            {"graph": {"blocks": [{"id": "no-guid"}]}},
                            {"graph": {"blocks": [], "links": [{"from": ["$", 0], "to": ["bad", 0]}]}}):
                plan = self.project()
                plan["scenes"][0]["objects"][0]["scripts"][0] = {"name": "Test", **invalid}
                with self.assertRaises(nmo.NmoError):
                    ctx.generate(plan, path)
                self.assertFalse(path.exists())

    def test_static_glb_round_trip(self):
        with tempfile.TemporaryDirectory() as temp, nmo.Context() as ctx:
            first, second = Path(temp) / "a.glb", Path(temp) / "b.glb"
            with ctx.open(SAMPLE) as doc:
                before = doc.export_gltf(first)
            with ctx.import_gltf(first, Path(temp) / "copy.cmo") as doc:
                after = doc.export_gltf(second)
            self.assertEqual(before["triangles"], after["triangles"])
            self.assertEqual(1, after["images_embedded"])
            a, b = read_glb_json(first), read_glb_json(second)
            self.assertEqual(a["cameras"], b["cameras"])
            self.assertEqual(a["nodes"], b["nodes"])
            self.assertGreater(b["cameras"][0]["perspective"]["yfov"], 0)
            invalid = Path(temp) / "invalid.gltf"
            invalid.write_text(json.dumps({"asset": {"version": "2.0"}, "skins": [{}]}))
            with self.assertRaisesRegex(ValueError, "static scene"):
                ctx.import_gltf(invalid, Path(temp) / "bad.cmo")

    def test_perspective_camera_round_trip(self):
        aspects = (16 / 9, 9 / 16, 65521 / 32749, 1.4142135623730951, None)
        cameras = []
        nodes = []
        for index, aspect in enumerate(aspects):
            perspective = {"yfov": 0.73, "znear": 0.125, "zfar": 800.0}
            if aspect is not None:
                perspective["aspectRatio"] = aspect
            cameras.append({"type": "perspective", "perspective": perspective})
            nodes.append({"name": f"Camera {index}", "camera": index})

        with tempfile.TemporaryDirectory() as temp, nmo.Context() as ctx:
            directory = Path(temp)
            source = directory / "cameras.gltf"
            source.write_text(json.dumps({
                "asset": {"version": "2.0"},
                "cameras": cameras,
                "nodes": nodes,
                "scenes": [{"nodes": list(range(len(nodes)))}],
            }))
            first, second = directory / "first.glb", directory / "second.glb"
            with ctx.import_gltf(source, directory / "first.cmo") as doc:
                doc.export_gltf(first)
            with ctx.import_gltf(first, directory / "second.cmo") as doc:
                doc.export_gltf(second)

            first_cameras = read_glb_json(first)["cameras"]
            exported = {camera["name"]: camera["perspective"] for camera in first_cameras}
            self.assertEqual(len(exported), len(cameras))
            for node, aspect in zip(nodes, aspects):
                with self.subTest(aspect=aspect):
                    perspective = exported[node["name"]]
                    expected_aspect = 4 / 3 if aspect is None else aspect
                    self.assertAlmostEqual(perspective["aspectRatio"], expected_aspect, delta=1e-9)
                    self.assertAlmostEqual(perspective["yfov"], 0.73, delta=1e-7)
                    self.assertEqual(perspective["znear"], 0.125)
                    self.assertEqual(perspective["zfar"], 800.0)
            self.assertEqual(first_cameras, read_glb_json(second)["cameras"])

            output = directory / "invalid.cmo"
            for aspect in (0, -1, "16:9", 65536, 1 / 65536):
                with self.subTest(invalid_aspect=aspect):
                    cameras[0]["perspective"]["aspectRatio"] = aspect
                    source.write_text(json.dumps({"asset": {"version": "2.0"},
                                                  "cameras": cameras, "nodes": nodes}))
                    with self.assertRaisesRegex(ValueError, "aspectRatio"):
                        ctx.import_gltf(source, output)
                    self.assertFalse(output.exists())


if __name__ == "__main__":
    unittest.main()
