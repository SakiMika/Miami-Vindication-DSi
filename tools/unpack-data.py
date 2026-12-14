"""Extract Android Gangstar Miami Vindication v1.0.6 data from a ZIP."""

import argparse
import hashlib
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import zipfile


REFERENCE_FILES = {
    "Missions.gmap": (3486, "5d9e2ce371a6e8449052c6295aef84ab6d10aa9beec9e39f4094bb3edc0a4f58"),
    "allscripts_pyarray.bin": (322306, "e932350c5108bda654a8238d6eb0608cfe6103ed4ed488e1a697392a36855b7f"),
    "Common_text.pycst": (158926, "3d5533207b9069e36f97c5197d824b5ca496541edf60700e693b12d2f7026f9a"),
    "miami.bdae": (18246972, "2c7379d255b86cf0784c509824190f177140ae8c2eecf5c8ea6ca85103329924"),
    "ch1.english": (18404, "096483ae3a7940eb3dd85b21fe45dbf1730228211a9dce03ccadc0715b42e3a6"),
    "ch1.character": (2393, "6e4b26c14fe78116340de2de2c4a258ccdca6a17f786e3e29caad3c3e17e85b7"),
    "ch2.english": (11641, "b0a6022a061bc238ec6c2c38fd204639ffe1d999b8ea66e1a6d262415c969f64"),
    "ch3.english": (12416, "ef71fef4db224bc73781bcf613f379ba7038e6e81fa637bff2c506552666e806"),
    "ch4.english": (11991, "ed9a2a88ab96114037475dfd5a58731c321908930e5fab09168741233596bc4a"),
    "ch5.english": (7235, "4733ba6afea7e99be526d87c3939ac2308bf4fbc3c6d13a64e9c85072dfe6cc0"),
    "chr.english": (5937, "75db6522590dfbd263fe0ea8999c20add8fa966c39a30e0da5e6c17e88f42777"),
    "chx.english": (10934, "44073c6db2643a7c331ec1ae92d33774a1aedfd1ea75196f994d80f67d587e33"),
    "cin_CH1_M00_TEXT_00.ogg": (21905, "a88ca0cf494580bbd14fa1908a21f43644e7ef295eb605c3744256b71bd2cc0f"),
    "cin_CH1_M00_TEXT_01.ogg": (57279, "939e4438dcbeabd643f3e807e848685e5f9030e7010bd0ae77e2ae9d2c9c227e"),
    "cin_CH1_M00_TEXT_02.ogg": (16936, "21a932b370f031841f6d9d3a815d6ea39ed8231795caae78f28ddbd3452ce8ef"),
    "cin_CH1_M00_TEXT_03.ogg": (60380, "2600195d6be4c266d3a1565639fc1b843f0297dd2cb74c85fa6a19c5a71ded6d"),
    "cin_CH1_M00_TEXT_04.ogg": (40010, "cd1a53721b0c4f570f01b1d184eb7057690c5850f419e458bf78e486438a52c3"),
    "cin_CH1_M00_TEXT_05.ogg": (7764, "3a9e2eb9231e95252fd8f405e5c7a116f1090c9c2336cfa7f1f4b3afdcca1205"),
    "cin_CH1_M00_TEXT_06.ogg": (86306, "83ba93e5131b78bb2d0385422020614263ff46763d75c55e79958864823612f3"),
    "cin_CH1_M00_TEXT_07.ogg": (35843, "410e9483670ab5433c71ddfa52f4cd3c778b1c80001c87e32886a37cbbeaf9c7"),
    "cin_CH1_M00_TEXT_08.ogg": (28859, "b22956208495044c50feebe63fec1ffcf319c079ca5bd617fe524fdc86f621da"),
}

REQUIRED = {
    "miami.bdae", "miami_lod.bdae", "char_main_character.bdae", "char_all.tga",
    "props_alpha_02.tga", "anim_ingame.bdae", "collectibles.gmap", "sidemission.gmap",
} | REFERENCE_FILES.keys()


def extract(archive: Path, output: Path) -> None:
    with zipfile.ZipFile(archive) as bundle:
        entries = bundle.infolist()
        if len(entries) > 40000:
            raise ValueError("ZIP contains too many entries")
        parents: dict[tuple[str, ...], dict[str, zipfile.ZipInfo]] = {}
        for entry in entries:
            name = entry.orig_filename
            parts = name.rstrip("/").split("/")
            if (
                not name or "\\" in name or "\x00" in name or any(
                    not part or part in (".", "..") or ":" in part for part in parts
                )
            ):
                raise ValueError("ZIP contains an invalid path")
            if stat.S_ISLNK(entry.external_attr >> 16) or (entry.flag_bits & 1):
                raise ValueError("ZIP contains a symbolic link or encrypted entry")
            if entry.is_dir() or "__MACOSX" in parts:
                continue
            location = PurePosixPath(*parts)
            if location.suffix.lower() == ".apk" or location.name == "AndroidManifest.xml":
                raise ValueError("Choose the Android data ZIP without an APK")
            directory = parents.setdefault(location.parts[:-1], {})
            if location.name in directory:
                raise ValueError("ZIP contains duplicate paths")
            directory[location.name] = entry

        candidates = [assets for assets in parents.values() if REQUIRED <= assets.keys()]
        if len(candidates) != 1:
            raise ValueError("ZIP must contain one complete Android v1.0.6 Gangstar2 data directory")
        assets = candidates[0]
        if sum(entry.file_size for entry in assets.values()) > 4 * 1024**3:
            raise ValueError("Unpacked data exceeds 4 GiB")
        for name, (size, digest) in REFERENCE_FILES.items():
            entry = assets[name]
            if entry.file_size != size:
                raise ValueError(f"{name} does not match the Android v1.0.6 reference data")
            with bundle.open(entry) as source:
                if hashlib.file_digest(source, "sha256").hexdigest() != digest:
                    raise ValueError(f"{name} does not match the Android v1.0.6 reference data")
        output.mkdir(parents=True, exist_ok=False)
        copied = 0
        for name, entry in assets.items():
            if (not re.fullmatch(r"[A-Za-z0-9_.()+ -]{1,160}", name)
                    or name.startswith(".") or name.casefold() == "campaign.json"):
                continue
            with bundle.open(entry) as source, (output / name).open("xb") as target:
                shutil.copyfileobj(source, target, length=1024**2)
            copied += 1
        print(f"Validated Android v1.0.6 reference data; extracted {copied} files")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        extract(args.archive, args.output)
    except (ValueError, OSError, RuntimeError, zipfile.BadZipFile) as exc:
        parser.exit(1, f"Data ZIP: {exc}\n")
