"""Check installed packages and app metadata without opening any device."""
from importlib import import_module
import json
from pathlib import Path
import xml.etree.ElementTree as ET

from ament_index_python.packages import get_package_prefix

root = Path(__file__).resolve().parents[2]
names = set()
for manifest in sorted((root / "ros2_ws/src").glob("*/package.xml")):
    package = ET.parse(manifest)
    name = package.findtext("name")
    assert name == manifest.parent.name and name not in names, name
    names.add(name)
    prefix = Path(get_package_prefix(name))
    assert prefix.is_relative_to(root / "ros2_ws/install"), prefix
    if package.findtext("export/build_type") == "ament_python":
        module = import_module(name)
        assert Path(module.__file__).resolve().is_relative_to(root / "ros2_ws"), name

assert len(names) == 10, names
for app in ("kiosk", "server"):
    directory = root / "apps" / app
    package = json.loads((directory / "package.json").read_text())
    lock = json.loads((directory / "package-lock.json").read_text())
    assert package["private"] and (directory / package["main"]).is_file()
    assert all(package[k] == lock[k] for k in ("name", "version"))
print(f"OK: {len(names)} ROS packages and 2 app manifests")
