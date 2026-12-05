"""Build & verify the unified PCB + Hardware Docs + Firmware Graphify system graph."""
import argparse
import json
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DOC = ROOT.parents[1] / "Obidian_emhuy/ESP32_S3_DAC"
CAD = ROOT.parents[1] / "KicadProject_PCBDesign/esp32_s3_Dac"
WRAPPER = Path.home() / ".gemini/config/skills/graphify/scripts/graphify_run.py"
OUT = ROOT / "graphify-out/system/graphify-out"
VAULT_SYSTEM = DOC.parent / "Graphify/ESP32S3_Connectivity_System"
LEGACY_CODE_VAULT = DOC.parent / "Graphify/ESP32S3_Connectivity"


def watched_inputs():
    files = []
    for p in (
        list((ROOT / "main").rglob("*.*"))
        + list((ROOT / "dashboard").glob("*.*"))
        + [ROOT / f for f in ("tools/ble_ota.py", "Build-FlashBLE.ps1", "CMakeLists.txt",
                              "partitions.csv", "sdkconfig", "sdkconfig.defaults",
                              "Mo-Dashboard.cmd", "build_system_graph.py", "tools/system_graph.py",
                              "AGENTS.md", "docs/BLE-OTA.md", "README.md", "web-ble/index.html")]
        + list(DOC.glob("*.md"))
        + [CAD / "esp32_s3_Dac.kicad_pcb", CAD / "esp32_s3_Dac.kicad_sch",
           CAD / "esp32_s3_Dac.net", CAD / "JLCPCB_Production/esp32_s3_Dac_BOM.csv"]
    ):
        if p.is_file():
            files.append(p)
    return sorted(set(files))


def check_freshness(max_age_days: float = 7.0, local_only: bool = False):
    dest = OUT / "graph.json"
    if not dest.is_file():
        return False, ["System graph missing: graphify-out/system/graphify-out/graph.json"]
    mtime = dest.stat().st_mtime
    age_days = (time.time() - mtime) / 86400.0
    reasons = []
    if age_days > max_age_days:
        reasons.append(f"Graph age is {age_days:.1f} days (> {max_age_days:.0f} days limit)")
    inputs = watched_inputs()
    newer = [p for p in inputs if p.stat().st_mtime > mtime + 1.0]
    if newer:
        sample = ", ".join(p.name for p in newer[:6])
        extra = f" (+{len(newer) - 6} more)" if len(newer) > 6 else ""
        reasons.append(f"{len(newer)} input file(s) changed since last build: {sample}{extra}")
    if not local_only:
        canvas = VAULT_SYSTEM / "graph.canvas"
        if not canvas.is_file():
            reasons.append("Obsidian unified export missing graph.canvas")
        elif any(p.stat().st_mtime > canvas.stat().st_mtime + 1.0 for p in inputs):
            reasons.append("Obsidian export is older than project inputs")
    return (len(reasons) == 0), reasons


def build(local_only=False):
    subprocess.run([sys.executable, str(WRAPPER), "build", str(ROOT)], check=True)
    graph = json.loads((ROOT / "graphify-out/graph.json").read_text(encoding="utf-8"))
    nodes = {n["id"]: n for n in graph["nodes"]}
    edges = graph["links"]
    file_ids = {}
    for node in nodes.values():
        source = node.get("source_file")
        if source:
            path = (ROOT / source).resolve()
            if node["label"] == path.name:
                file_ids[path] = node["id"]
            node["source_file"] = path.as_posix()
    for edge in edges:
        if edge.get("source_file"):
            edge["source_file"] = (ROOT / edge["source_file"]).resolve().as_posix()

    def node(key, label, path, line=1):
        nodes.setdefault(key, dict(id=key, label=label, source_file=path.as_posix(),
                                   source_location=f"L{line}", file_type="document"))
        return key

    def file(path):
        path = path.resolve(strict=True)
        return file_ids[path] if path in file_ids else register(path)

    def register(path):
        file_ids[path] = node("file:" + path.as_posix(), path.name, path)
        return file_ids[path]

    def link(a, b, relation, path, line=1, **extra):
        edges.append(dict(source=a, target=b, relation=relation, source_file=path.as_posix(),
                          source_location=f"L{line}", confidence=extra.pop("confidence", "EXTRACTED"),
                          weight=1, **extra))

    pcb = CAD / "esp32_s3_Dac.kicad_pcb"
    board = file(pcb)
    part = pad = None
    nets = {}
    for i, line in enumerate(pcb.read_text(encoding="utf-8").splitlines(), 1):
        if line.startswith('\t(footprint '):
            part = pad = None
        elif line.startswith('\t)'):
            part = pad = None
        elif m := re.match(r'^\t\t\(property "Reference" "([^"]+)"', line):
            ref = m[1]
            part = node("pcb:part:" + ref, ref, pcb, i)
            link(board, part, "contains", pcb, i)
        elif part and (m := re.match(r'^\t\t\(property "Value" "([^"]+)"', line)):
            nodes[part]["label"] = f"{ref} ({m[1]})"
        elif part and (m := re.match(r'^\t\t\(pad "([^"]*)"', line)):
            pad = m[1]
        elif part and pad is not None and (m := re.match(r'^\t\t\t\(net "([^"]+)"', line)):
            net = m[1]
            nets[net] = node("pcb:net:" + net, net, pcb, i)
            link(part, nets[net], "pad_on_net", pcb, i, pad=pad)
        elif line.startswith('\t\t)'):
            pad = None

    for doc in sorted(DOC.glob("*.md")):
        section = file(doc)
        fenced = False
        for i, line in enumerate(doc.read_text(encoding="utf-8-sig").splitlines(), 1):
            if line.startswith("```"):
                fenced = not fenced
            if not fenced and re.match(r"^#{1,3} ", line):
                section = node(f"doc:{doc.stem}:{i}", line.lstrip("# "), doc, i)
                link(file(doc), section, "contains", doc, i)
            for ref in set(re.findall(r"\b(?:SW|[UJRC]|D)\d+\b", line)):
                if "pcb:part:" + ref in nodes:
                    link(section, "pcb:part:" + ref, "mentions", doc, i)
            for name in re.findall(r'`([^`]+)`', line):
                path = Path(name)
                if path.is_absolute() and CAD in path.parents and path.is_file():
                    link(section, file(path), "references", doc, i)
            for asset in (DOC / "assets").glob("*.png"):
                if asset.name in line:
                    link(section, file(asset), "illustrated_by", doc, i)

    for pattern in ("*.md", "*.cmd", "*.ps1", "*.csv", "CMakeLists.txt", "sdkconfig*",
                    "main/CMakeLists.txt", "main/**/*.h", "dashboard/index.html",
                    "web-ble/index.html", ".vscode/*.json"):
        for p in ROOT.glob(pattern):
            file(p)
    for src, targets in {
        "main/CMakeLists.txt": list((ROOT / "main").rglob("*.c")) + list((ROOT / "main").rglob("*.h")),
        "dashboard/server.py": [ROOT / x for x in ("dashboard/index.html", "tools/ble_ota.py", "Build-FlashBLE.ps1")],
        "web-ble/index.html": [ROOT / "main/main.c"],
        "Mo-Dashboard.cmd": [ROOT / "dashboard/start.ps1"],
        "Build-FlashBLE.ps1": [ROOT / "tools/ble_ota.py"],
        "sdkconfig": [ROOT / "partitions.csv"],
        "sdkconfig.defaults": [ROOT / "partitions.csv"],
    }.items():
        p = ROOT / src
        for target in targets:
            for i, line in enumerate(p.read_text(encoding="utf-8-sig").splitlines(), 1):
                if (target.name in line
                        or (target.suffix == ".h" and p.name == "CMakeLists.txt")
                        or (src == "web-ble/index.html" and "fa9f1000" in line)):
                    link(file(p), file(target), "references", p, i)
                    break

    hw_links = [
        ("board_pins.h", "U1", "PIN_DAC_CS", "pins_for"),
        ("controls/encoder.c", "SW4", "void encoder_init(", "hardware_interface"),
        ("controls/oled_test.c", "J5", "bool oled_test_init(", "hardware_interface"),
        ("controls/oled_test.c", "J2", "bool oled_test_init(", "intended_interface"),
        ("waveform/signal_output.c", "U4", "init_dac(", "hardware_interface"),
        ("waveform/signal_output.c", "U5", "output_sample(", "hardware_interface"),
        ("waveform/signal_output.c", "J4", "init_pwm(", "hardware_interface"),
        ("waveform/signal_output.c", "J6", "output_sample(", "hardware_interface"),
        ("waveform/signal_output.c", "R11", "PIN_PWM_CH3", "hardware_interface"),
        ("waveform/signal_output.c", "R13", "PIN_PWM_CH4", "hardware_interface"),
        ("main.c", "D3", "STATUS_LED", "hardware_interface"),
        ("main.c", "U1", "app_main", "runs_on"),
    ]
    for src, ref, symbol, rel in hw_links:
        p = ROOT / "main" / src
        if "pcb:part:" + ref not in nodes or not p.is_file():
            continue
        lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
        line = next((i for i, s in enumerate(lines, 1) if symbol in s), 1)
        link(file(p), "pcb:part:" + ref, rel, p, line, confidence="EXTRACTED")

    assert nets and all(e["source"] in nodes and e["target"] in nodes for e in edges)
    graph["nodes"] = list(nodes.values())
    OUT.mkdir(parents=True, exist_ok=True)
    dest = OUT / "graph.json"
    dest.write_text(json.dumps(graph, ensure_ascii=False), encoding="utf-8")

    sys.path.insert(0, str(WRAPPER.parent))
    from graphify_run import run_cli

    # Regenerate system GRAPH_REPORT.md
    cr = run_cli(["cluster-only", ".", "--no-label", "--no-viz", "--graph", str(dest)], cwd=OUT.parent)
    if cr.returncode != 0 and cr.stderr.strip():
        print(cr.stderr.strip(), file=sys.stderr)

    if local_only:
        result = run_cli(["export", "html", "--graph", str(dest)], cwd=OUT.parent)
        if result.returncode:
            raise RuntimeError(result.stderr or result.stdout)
        print(f"[system-graph] {len(nodes)} nodes, {len(edges)} edges, {len(nets)} PCB nets -> {dest}")
        return

    # Clean stale notes in unified Obsidian export & remove duplicate legacy code-only folder
    if VAULT_SYSTEM.is_dir() and VAULT_SYSTEM.parent.name == "Graphify":
        shutil.rmtree(VAULT_SYSTEM)
    VAULT_SYSTEM.mkdir(parents=True, exist_ok=True)
    if LEGACY_CODE_VAULT.is_dir() and LEGACY_CODE_VAULT.parent.name == "Graphify":
        shutil.rmtree(LEGACY_CODE_VAULT)

    for args in (["html"], ["obsidian", "--dir", str(VAULT_SYSTEM)]):
        result = run_cli(["export", *args, "--graph", str(dest)], cwd=OUT.parent)
        if result.returncode:
            raise RuntimeError(result.stderr or result.stdout)

    report = OUT / "GRAPH_REPORT.md"
    if report.is_file():
        shutil.copy2(report, VAULT_SYSTEM / "00_SYSTEM_GRAPH_REPORT.md")

    md_count = len(list(VAULT_SYSTEM.glob("*.md")))
    print(f"[system-graph] {len(nodes)} nodes, {len(edges)} edges, {len(nets)} PCB nets -> {dest}")
    print(f"[obsidian] Unified export: {VAULT_SYSTEM} (md={md_count}, canvas=1)")


def main():
    parser = argparse.ArgumentParser(description="Build/check unified PCB + Docs + Firmware Graphify graph")
    parser.add_argument("--check", action="store_true", help="Check freshness without rebuilding")
    parser.add_argument("--if-stale", action="store_true", help="Rebuild only when stale")
    parser.add_argument("--max-age-days", type=float, default=7.0, help="Max allowed age in days (default: 7)")
    parser.add_argument("--local-only", action="store_true", help="Rebuild local graph without exporting Obsidian")
    args = parser.parse_args()

    if args.check or args.if_stale:
        fresh, reasons = check_freshness(args.max_age_days, local_only=args.local_only)
        if fresh:
            print("FRESH: Unified system graph (Hardware + Firmware) is up to date.")
            return 0
        print("STALE:")
        for r in reasons:
            print(f"  - {r}")
        if args.check:
            return 2
    build(local_only=args.local_only)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
