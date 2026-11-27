#!/usr/bin/env python3
"""Build the production package of one KiCad project (Moonbase Systems fork of FaderBuddy).

    export_module.py electronics --project fader_buddy_100mm --module 100mm [--out build] [--ft .ft] [--strict]

Adapted from moonbase-commander tools/electronics/export_module.py: FaderBuddy keeps several
projects in one electronics/ directory, so the project and the module name (tag prefix) are
given explicitly. A tag "100mm/rev2" gives RELEASE_VERSION "rev2".

Works on a copy of the module, so the working tree stays untouched:

1. Stamps the copy with git info. The board and schematic text
   placeholders ${RELEASE_VERSION}, ${COMMIT_HASH} and ${COMMIT_DATE} are
   replaced literally, and the project's text_variables get the same
   values. RELEASE_VERSION comes from a tag "<name>/<rev>" on HEAD, or is
   "dev" without one.
2. ERC (if there is a schematic) and DRC (with schematic parity) as JSON.
3. Fabrication Toolkit CLI with the options used for manual exports
   (auto translate, auto fill): gerber/drill zip, BOM, CPL, designators,
   IPC netlist.
4. Schematic and board PDFs.

Everything lands in <out>/<name>/, plus summary.md for the CI job summary.
With --strict, DRC errors, unconnected pads or parity problems fail the run.

The placeholder approach follows FaderBuddy's ci/electronics/export_util.py
(Scott Bezek, Apache-2.0).
"""

import argparse
import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile

PLACEHOLDERS = ("RELEASE_VERSION", "COMMIT_HASH", "COMMIT_DATE")
# Same as fabrication-toolkit-options.json from the manual exports.
# --excludeDNP: J1 (the 2.54 mm socket alternative of J3) is DNP and must not reach the JLC BOM.
FT_FLAGS = ["--autoTranslate", "--autoFill", "--excludeDNP", "--nonInteractive", "--noBackup"]
PCB_PDF_LAYERS = "F.Cu,B.Cu,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts"


def run(cmd, **kw):
    print("+ " + " ".join(cmd), flush=True)
    return subprocess.run(cmd, check=True, **kw)


def git(*args):
    # safe.directory: the checkout is often owned by another uid in containers.
    out = subprocess.check_output(["git", "-c", "safe.directory=*", *args])
    return out.decode().strip()


def rev_info(module):
    commit = git("rev-parse", "--short=7", "HEAD")
    date = git("log", "-1", "--format=%cs", "HEAD")
    version = "dev"
    prefix = module + "/"
    tags = git("tag", "--points-at", "HEAD").splitlines()
    ref = os.environ.get("GITHUB_REF", "")
    if ref.startswith("refs/tags/"):
        tags.append(ref[len("refs/tags/"):])
    for tag in tags:
        if tag.startswith(prefix):
            version = tag[len(prefix):]
            break
    return {"RELEASE_VERSION": version, "COMMIT_HASH": commit, "COMMIT_DATE": date}


def stamp(work_dir, values):
    for path in glob.glob(os.path.join(work_dir, "*.kicad_pcb")) + glob.glob(
        os.path.join(work_dir, "*.kicad_sch")
    ):
        with open(path) as f:
            text = f.read()
        for key, value in values.items():
            text = text.replace("${%s}" % key, value)
        with open(path, "w") as f:
            f.write(text)
    for path in glob.glob(os.path.join(work_dir, "*.kicad_pro")):
        with open(path) as f:
            project = json.load(f)
        project.setdefault("text_variables", {}).update(values)
        with open(path, "w") as f:
            json.dump(project, f, indent=2)


def drc_counts(report):
    errors = [v for v in report.get("violations", []) if v.get("severity") == "error"]
    warnings = [v for v in report.get("violations", []) if v.get("severity") != "error"]
    return {
        "errors": len(errors),
        "warnings": len(warnings),
        "unconnected": len(report.get("unconnected_items", [])),
        "parity": len(report.get("schematic_parity", [])),
    }


def erc_counts(report):
    errors = warnings = 0
    for sheet in report.get("sheets", []):
        for v in sheet.get("violations", []):
            if v.get("severity") == "error":
                errors += 1
            else:
                warnings += 1
    return {"errors": errors, "warnings": warnings}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("module_dir", help="directory with the KiCad project (electronics)")
    ap.add_argument("--project", required=True, help="project name without extension, e.g. fader_buddy_100mm")
    ap.add_argument("--module", required=True, help="module name = tag prefix and output folder, e.g. 100mm")
    ap.add_argument("--out", default="build", help="output root (default: build)")
    ap.add_argument("--ft", default=os.environ.get("FT_DIR", ".ft"),
                    help="Fabrication Toolkit checkout (contains plugins/cli.py)")
    ap.add_argument("--strict", action="store_true", default=os.environ.get("STRICT") == "1",
                    help="fail on DRC errors, unconnected pads or parity problems")
    args = ap.parse_args()

    module_dir = os.path.abspath(args.module_dir.rstrip("/"))
    module = args.module
    name = args.project
    if not os.path.exists(os.path.join(module_dir, name + ".kicad_pro")):
        sys.exit(f"{module_dir}: no {name}.kicad_pro")

    out_dir = os.path.abspath(os.path.join(args.out, module))
    shutil.rmtree(out_dir, ignore_errors=True)
    os.makedirs(out_dir)

    values = rev_info(module)
    print(f"{module}: " + ", ".join(f"{k}={v}" for k, v in values.items()), flush=True)
    stem = f"{name}-{values['RELEASE_VERSION']}-{values['COMMIT_HASH']}"

    tmp = tempfile.mkdtemp(prefix=f"export-{module}-")
    work = os.path.join(tmp, "electronics")
    shutil.copytree(module_dir, work, ignore=shutil.ignore_patterns(
        "production", "jlcpcb", "*-backups", "_autosave*", "*.kicad_prl", "~*.lck", "build"))
    stamp(work, values)

    pcb = os.path.join(work, name + ".kicad_pcb")
    sch = os.path.join(work, name + ".kicad_sch")
    has_pcb, has_sch = os.path.exists(pcb), os.path.exists(sch)
    summary = [f"### {module} `{values['RELEASE_VERSION']}` `{values['COMMIT_HASH']}` ({values['COMMIT_DATE']})", ""]
    failed = []

    if has_sch:
        run(["kicad-cli", "sch", "erc", "--format", "json", "-o", os.path.join(out_dir, "erc.json"), sch])
        with open(os.path.join(out_dir, "erc.json")) as f:
            erc = erc_counts(json.load(f))
        summary.append(f"- ERC: {erc['errors']} errors, {erc['warnings']} warnings")
        run(["kicad-cli", "sch", "export", "pdf", "-o", os.path.join(out_dir, f"{stem}-schematic.pdf"), sch])

    if has_pcb:
        drc_cmd = ["kicad-cli", "pcb", "drc", "--format", "json", "--severity-all", "--refill-zones",
                   "-o", os.path.join(out_dir, "drc.json")]
        if has_sch:
            drc_cmd.append("--schematic-parity")
        run(drc_cmd + [pcb])
        with open(os.path.join(out_dir, "drc.json")) as f:
            drc = drc_counts(json.load(f))
        summary.append(f"- DRC: {drc['errors']} errors, {drc['warnings']} warnings, "
                       f"{drc['unconnected']} unconnected" + (f", {drc['parity']} parity" if has_sch else ""))
        if drc["errors"] or drc["unconnected"] or drc["parity"]:
            failed.append("DRC")

        ft = os.path.abspath(args.ft)
        if not os.path.exists(os.path.join(ft, "plugins", "cli.py")):
            sys.exit(f"Fabrication Toolkit not found in {ft} (expected plugins/cli.py)")
        run([sys.executable, "-m", "plugins.cli", "--path", pcb, *FT_FLAGS], cwd=ft)
        production = os.path.join(work, "production")
        for entry in sorted(os.listdir(production)):
            src = os.path.join(production, entry)
            if not os.path.isfile(src):
                continue
            base, ext = os.path.splitext(entry)
            dst = f"{stem}-jlc{ext}" if ext == ".zip" else f"{stem}-{base}{ext}"
            shutil.copy2(src, os.path.join(out_dir, dst))

        run(["kicad-cli", "pcb", "export", "pdf", "--mode-single", "--layers", PCB_PDF_LAYERS,
             "-o", os.path.join(out_dir, f"{stem}-pcb.pdf"), pcb])

    if not has_pcb and not has_sch:
        summary.append("- nothing to build (no schematic, no board)")

    summary.append("")
    summary.append("Files: " + ", ".join(f"`{f}`" for f in sorted(os.listdir(out_dir))))
    with open(os.path.join(out_dir, "summary.md"), "w") as f:
        f.write("\n".join(summary) + "\n")
    with open(os.path.join(out_dir, "revision.json"), "w") as f:
        json.dump({"module": module, **values}, f, indent=2)
    print("\n".join(summary))
    shutil.rmtree(tmp, ignore_errors=True)

    if failed and args.strict:
        sys.exit(f"{module}: {', '.join(failed)} not clean, refusing a strict (release) build")


if __name__ == "__main__":
    main()
