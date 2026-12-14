import hashlib
from pathlib import Path
import runpy
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile


unpacker = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools" / "unpack-data.py"))
extract = unpacker["extract"]


class AndroidDataTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.archive = self.root / "upload.zip"
        self.output = self.root / "data"
        reference_names = unpacker["REFERENCE_FILES"]
        self.files = {name: name.encode() for name in unpacker["REQUIRED"]}
        reference = {
            name: (len(self.files[name]), hashlib.sha256(self.files[name]).hexdigest())
            for name in reference_names
        }
        references = patch.dict(extract.__globals__, REFERENCE_FILES=reference)
        references.start()
        self.addCleanup(references.stop)

    def pack(self, files, folder="gameloft/games/Gangstar2/"):
        with ZipFile(self.archive, "w") as archive:
            for name, data in files.items():
                archive.writestr(folder + name, data)

    def test_extracts_data_without_apk_or_user_campaign(self):
        self.pack(dict(self.files, **{"campaign.json": b"ignored"}))
        extract(self.archive, self.output)
        self.assertEqual({p.name: p.read_bytes() for p in self.output.iterdir()}, self.files)

    def test_requires_original_mission_files(self):
        self.files.pop("Missions.gmap")
        self.pack(self.files)
        with self.assertRaisesRegex(ValueError, "complete Android v1.0.6"):
            extract(self.archive, self.output)
        self.assertFalse(self.output.exists())

    def test_rejects_different_revision_with_same_file_size(self):
        self.files["allscripts_pyarray.bin"] = self.files["allscripts_pyarray.bin"].upper()
        self.pack(self.files)
        with self.assertRaisesRegex(ValueError, "reference data"):
            extract(self.archive, self.output)
        self.assertFalse(self.output.exists())

    def test_rejects_apk_renamed_to_zip(self):
        self.pack({"AndroidManifest.xml": b"manifest", "classes.dex": b"dex"}, folder="")
        with self.assertRaisesRegex(ValueError, "without an APK"):
            extract(self.archive, self.output)
        self.assertFalse(self.output.exists())

    def test_rejects_data_zip_containing_an_apk(self):
        self.pack(dict(self.files, **{"game.APK": b"apk"}))
        with self.assertRaisesRegex(ValueError, "without an APK"):
            extract(self.archive, self.output)
        self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
