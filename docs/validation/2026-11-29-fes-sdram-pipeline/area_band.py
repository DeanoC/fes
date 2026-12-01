#!/usr/bin/env python3
"""Measure fes_sdram's mapped area over ten line-shift variants (area-method.md).

    area_band.py YOSYS SOURCE.v OUT.json
"""
import json, re, statistics, subprocess, sys, tempfile
from pathlib import Path

T7 = {"T_RCD_PS": 21000, "T_RP_PS": 21000, "T_RC_PS": 63000, "T_RRD_PS": 14000, "T_WR_PS": 14000,
      "T_RFC_PS": 63000, "T_MRD_PS": 14000, "T_MRD_CK": 0}
CONFIGS = {
    "de10-open-bl1": {"CLK_PS": 7000, "CAS": 3, "CS_COUNT": 2, "CS_BROADCAST": 0, "DQM_ON_ADDR": 1, **T7},
    "de10-open-bl4": {"CLK_PS": 7000, "CAS": 3, "BURST": 4, "CS_COUNT": 2, "CS_BROADCAST": 0, "DQM_ON_ADDR": 1, **T7},
    "de10-close-bl1": {"CLK_PS": 7000, "CAS": 3, "OPEN_ROW": 0, "BANK_LOW": 1, "CS_COUNT": 2, "CS_BROADCAST": 0,
                       "DQM_ON_ADDR": 1, **T7},
    "de25-open-bl1": {"CLK_PS": 7500, "CAS": 3, "CS_COUNT": 2, "CS_BROADCAST": 1, "INIT_CKE_LOW": 0, "EMRS": 1,
                      "T_RCD_PS": 22500, "T_RP_PS": 22500, "T_RAS_PS": 45000, "T_RC_PS": 67500, "T_RRD_PS": 15000,
                      "T_INIT_PS": 100000000},
    "one-chip-close-bl1-100mhz": {"CLK_PS": 10000, "CAS": 2, "OPEN_ROW": 0, "BANK_LOW": 1, "CS_COUNT": 1},
}

def measure(yosys, source, params):
    chparam = " ".join(f"-set {k} {v}" for k, v in params.items())
    with tempfile.TemporaryDirectory() as tmp:
        stat = Path(tmp) / "stat.txt"
        subprocess.run([yosys, "-q", "-p", f"read_verilog {source}; chparam {chparam} fes_sdram; "
                        f"synth_intel_alm -family cyclonev -top fes_sdram; tee -o {stat} stat"],
                       check=True, capture_output=True)
        text = stat.read_text()
    luts = sum(int(n) for n, cell in re.findall(r"^\s+(\d+)\s+(MISTRAL_ALUT\w+)", text, re.M))
    ffs = sum(int(n) for n, cell in re.findall(r"^\s+(\d+)\s+(MISTRAL_FF)\b", text, re.M))
    return luts, ffs

def main():
    yosys, source, out = sys.argv[1:4]
    text = Path(source).read_text()
    header = text.index("module fes_sdram #(")
    version = subprocess.run([yosys, "-V"], capture_output=True, text=True).stdout.strip()
    result = {"yosys": version, "source": source, "configs": {}}
    with tempfile.TemporaryDirectory() as tmp:
        for name, params in CONFIGS.items():
            runs = []
            for k in range(10):
                variant = Path(tmp) / f"v{k}.v"
                variant.write_text(text[:header] + "//\n" * k + text[header:])
                runs.append(measure(yosys, variant, params))
            result["configs"][name] = {
                "params": params, "runs": [{"k": k, "luts": l, "ffs": f} for k, (l, f) in enumerate(runs)],
                "luts_max": max(l for l, _ in runs), "ffs_max": max(f for _, f in runs),
                "luts_median": statistics.median(l for l, _ in runs),
                "ffs_median": statistics.median(f for _, f in runs)}
            print(name, result["configs"][name]["luts_median"], [l for l, _ in runs], flush=True)
    Path(out).write_text(json.dumps(result, indent=1) + "\n")

if __name__ == "__main__":
    main()
