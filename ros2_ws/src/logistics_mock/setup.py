from glob import glob

from setuptools import setup

package_name = "logistics_mock"

setup(
    name=package_name,
    version="0.0.0",
    packages=[package_name],
    data_files=[
        ("share/ament_index/resource_index/packages", ["resource/" + package_name]),
        ("share/" + package_name, ["package.xml"]),
        ("share/" + package_name + "/config", glob("config/*.yaml")),
        ("share/" + package_name + "/launch", glob("launch/*.launch.py")),
    ],
    install_requires=["setuptools"],
    zip_safe=True,
    maintainer="RLP Team",
    maintainer_email="maintainer@example.invalid",
    description="실물 없는 테스트용 장비 응답",
    license="TODO",
    entry_points={
        "console_scripts": [
            "mock_equipment = logistics_mock.node:main",
        ],
    },
)
