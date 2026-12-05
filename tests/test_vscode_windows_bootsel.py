#!/usr/bin/env python3
"""Check that the VS Code adapter passes the selected BOOTSEL volume to jh."""

from __future__ import annotations

import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from unittest.mock import patch

from repo_root import repo_root

ROOT = repo_root(sys.argv, __file__)
sys.path.insert(0, str(ROOT))
from vscode.runtime import jh_vscode as runtime


volume = "\\\\?\\Volume{12345678-0000-0000-0000-000000000001}\\"
mount = "E:\\"
identity = {"enabled": True, "usbSerialNumber": "PICO-RP"}
with TemporaryDirectory(prefix="jh windows bootsel ") as temporary:
    project = Path(temporary)
    settings = project / ".vscode"
    settings.mkdir()
    (settings / "settings.json").write_text("{}", encoding="utf-8")
    (settings / "jaszczurhal.local.json").write_text(
        json.dumps({"bootselVolume": mount}), encoding="utf-8"
    )
    config = runtime.load_project_config(project)
    assert runtime.configured_bootsel_volume(config) == mount
    args = runtime.build_parser().parse_args(["upload-uf2", "--bootsel-volume", volume])
    runtime.apply_cli_overrides(config, args)
    assert runtime.configured_bootsel_volume(config) == volume

    record = {"mount": mount, "volumeGuid": volume, "path": volume,
              "label": "RP2350", "filesystem": "FAT"}
    with patch.object(runtime.hal_script("project_config"), "run_jh", return_value=(
        0, {"status": "HAL_OK", "bootsel": [mount], "bootselRecords": [record]},
    )) as inventory:
        assert runtime.bootsel_inventory(volume) == ([mount], [record])
    inventory.assert_called_once_with(["bootsel", "list", f"--bootsel-volume={volume}"])

    config.update({"toolchain": "cmake", "target": "rp2350-arm",
                   "uploadPort": "COM17", "identity": identity})
    args = runtime.build_parser().parse_args(["upload", "--project", str(project)])
    with patch.object(runtime, "load_config_for_action", return_value=(project, config, 0)), patch.object(
        runtime, "build_preflight_diagnostics", return_value=[]
    ), patch.object(runtime, "bootsel_inventory", return_value=([mount], [record])) as scan, patch.object(
        runtime, "upload_built_image", return_value=0
    ) as upload, patch.object(runtime, "release_port_for_upload") as release:
        assert runtime.command_upload(args) == 0
    scan.assert_called_once_with(volume)
    upload.assert_called_once_with(args, project, config)
    release.assert_not_called()

    source = project / "moduł RP.uf2"
    for port, bypass, child_result, expected_status in (
        (None, False, 0, 0), ("COM17", False, 0, 0), ("COM17", True, 6, 6),
        (None, False, 4, 4), (None, False, 8, 8), (None, False, 130, 130),
        (None, False, 3, 6), (None, False, -9, 6),
    ):
        with patch.object(runtime.hal_script("project_config"), "jh_executable", return_value="jh"), patch.object(
            runtime, "run_cancellable_jh", return_value=(child_result, None)
        ) as child, patch.object(runtime, "print_memory_map_overview") as overview:
            assert runtime.upload_uf2_artifact(
                source, config, project, port=port, allow_unverified_port=bypass,
            ) == expected_status
        expected = ["jh", "bootsel", "upload", "--file", str(source), f"--bootsel-volume={volume}"]
        if port:
            expected.append(f"--port={port}")
            if not bypass:
                expected.extend(["--identity-json", runtime.identity_json(identity)])
        assert child.call_args.args[0] == expected
        assert overview.called == (child_result == 0)
