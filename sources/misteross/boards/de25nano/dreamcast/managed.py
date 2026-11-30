"""Build a managed DE25 MENU shell with the headless Dreamcast diagnostic."""
from argparse import ArgumentParser
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess

import build as dreamcast


def prepare(output, archive, revision):
    scanout = dreamcast.load(dreamcast.HERE.parent / "scanout/build.py", "dreamcast_managed_scanout")
    output.mkdir(parents=True, exist_ok=False)
    staging = output / "board-inputs"
    staging.mkdir()
    _, ports = dreamcast.prepare(staging, archive, managed=True)
    inputs = (staging / "inputs.json").read_bytes()
    build_id = hashlib.sha256(revision.encode() + inputs).hexdigest()[:32]
    selected, combined, hps, display = scanout.prepare(
        archive, output / "managed", revision, hps_first=True, linux_dma=True, package_build_id=build_id)
    directory = selected / "combined/hps"
    project = directory / "project"
    local = project / "dreamcast"
    staging.rename(local)

    # Both top-level designs use the pinned board clock and bank B pins. Use
    # the managed shell's assignments and connect its existing reset-release IP.
    top_path = project / "golden_top.v"
    top = scanout.replace_once(top_path.read_text(), "//`define ENABLE_LPDDR4B", "`define ENABLE_LPDDR4B")
    sidecar = dreamcast.instance(dreamcast.PROJECT, "dreamcast_guest", {name: name for name in ports})
    top_path.write_text(scanout.replace_once(top, "\nendmodule", "\n" + sidecar + "\nendmodule"))
    qsf_path = project / "golden_top.qsf"
    qsf = qsf_path.read_text()
    for name in ports:
        if name != "ninit_done" and not re.search(rf"-name.* -to {name}(?:\[|\s|$)", qsf, re.M):
            raise ValueError("managed board shell lacks a Dreamcast pin assignment: " + name)
    local_qsf = (local / (dreamcast.PROJECT + ".qsf")).read_text()
    files = re.findall(r"^set_global_assignment -name (IP_FILE|QSYS_FILE|SYSTEMVERILOG_FILE|VERILOG_FILE) (\S+)$",
                       local_qsf, re.M)
    assignments = [f"set_global_assignment -name {kind} dreamcast/{name}" for kind, name in files
                   if name not in {"agilex_reset_release.ip", "fes_de25_top_reset.v"}]
    clocks = (local / "clocks.sdc").read_text()
    clocks = scanout.replace_once(clocks, "create_clock -name board_ref50 -period 20.000 [get_ports CLOCK0_50]\n", "")
    clocks = scanout.replace_once(clocks, "foreach dc_reset_chain {fabric_reset calibration_reset}",
                                  "foreach dc_reset_chain {dreamcast_guest|fabric_reset dreamcast_guest|calibration_reset}")
    (local / "clocks.sdc").write_text(clocks)
    qsf_path.write_text(qsf + "\n" + "\n".join(assignments) + "\n"
                        "set_global_assignment -name SDC_FILE dreamcast/clocks.sdc\n"
                        "set_global_assignment -name SDC_FILE jtag.sdc\n")
    shutil.copyfile(local / "fes_sh4_fsca.hex", project / "fes_sh4_fsca.hex")

    receipt_path = directory / "inputs.json"
    receipt = json.loads(receipt_path.read_text())
    receipt["scanout"]["compiled_top_sha256"] = hps.digest(top_path)
    receipt["dreamcast"] = {"board_inputs": json.loads(inputs), "clock_constraints_sha256": hps.digest(local / "clocks.sdc"),
                            "qsf_sha256": hps.digest(qsf_path), "memory": "dedicated FPGA LPDDR4 B",
                            "host_access": "separate JTAG loader; managed HPS initiators unchanged"}
    receipt_path.write_text(json.dumps(receipt, indent=2, sort_keys=True) + "\n")
    return scanout, selected, combined, hps, display, local


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("project", "build"))
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--vendor-archive", required=True, type=Path)
    parser.add_argument("--quartus-root", default="/data/altera_pro/26.3/quartus")
    args = parser.parse_args()
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=dreamcast.HERE, text=True).strip()
    if args.action == "build" and subprocess.check_output(
            ["git", "status", "--porcelain"], cwd=dreamcast.HERE, text=True):
        parser.error("the managed fit requires a clean committed checkout")
    scanout, selected, combined, hps, display, local = prepare(args.output.resolve(), args.vendor_archive.resolve(), revision)
    if args.action == "build":
        tools = dreamcast.load(dreamcast.HERE.parent / "build.py", "dreamcast_managed_quartus")
        with dreamcast.quartus_lease("pro", label="de25-dreamcast-managed"):
            tool, version = tools.locate_quartus(args.quartus_root)
            hps.run_logged([tool.parents[2] / "qsys/bin/qsys-script",
                            "--quartus-project=../golden_top", "--script=prepare-emif.tcl"],
                           local, selected.parent / "emif-generation.log")
            scanout.generate(selected, combined, hps, display, tool, version)
            scanout.compile_project(selected, hps, display, tool)


if __name__ == "__main__":
    main()
