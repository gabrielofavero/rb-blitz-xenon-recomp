"""Validate isolated Shader Run evidence and build a reviewable preparation candidate."""

import argparse
import json
from pathlib import Path
import struct
import subprocess
import sys

import shader_asset_resolver as assets
import shader_coverage as coverage
import shader_pipeline_catalogue as catalogue
from shader_xex_source import load_supported_image


TITLE_ID = "5841122D"
EVIDENCE_ERRORS = (OSError, ValueError, KeyError, TypeError, AttributeError,
                   subprocess.SubprocessError, struct.error)
SOURCE_ERRORS = (*EVIDENCE_ERRORS, ImportError)


def discovery_delta(before, after):
    """Find added recipes and reject conflicting bytes for any shared path and hash."""
    added = {}
    for key, data in sorted(after.items()):
        if key not in before:
            added[key] = data
        elif before[key] != data:
            raise ValueError(f"{'/'.join(key)}: conflicting portable recipe bytes")
    return added


def key_groups(recipes):
    groups = {}
    for path, digest in sorted(recipes):
        groups.setdefault(path, []).append(digest)
    return groups


def store_recipes(paths, hasher):
    """Read the verified portable recipes in a set of isolated store snapshots."""
    recipes, evidence = {}, []
    if not paths:
        return recipes, evidence
    for path in sorted(catalogue.expand_stores(paths)):
        store = catalogue.parse_store(path, path.name, hasher, TITLE_ID)
        if store.declared_path is not None and store.declared_path != store.path_kind:
            raise ValueError(f"{path}: declared path {store.declared_path} disagrees with header")
        rendering_path = f"{store.backend}/{store.path_kind}"
        for row in store.records:
            key = rendering_path, row.description_hash
            if key in recipes and recipes[key] != row.raw:
                raise ValueError(f"{path}: {'/'.join(key)} has conflicting recipe bytes")
            recipes[key] = row.raw
        evidence.append(store.summary())
    return recipes, evidence


def catalogue_delta(manifest, discoveries):
    """Filter observations against the embedded catalogue's input manifest."""
    if manifest.get("schema") != 1 or manifest.get("title_id") != TITLE_ID:
        raise ValueError("unsupported preparation manifest")
    known = {(path, row["hash"]): bytes.fromhex(row["raw"])
             for path, rows in manifest["paths"].items() for row in rows}
    return discovery_delta(known, discoveries)


def collect_evidence(args, hasher, report):
    before, after = {}, {}
    for kind, inputs, destination in (("before_store", args.before_store, before),
                                      ("store", args.store, after),
                                      ("journal", args.journal, after)):
        for path in sorted(set(p.resolve() for p in inputs)):
            entry = {"kind": kind, "path": str(path)}
            report["inputs"].append(entry)
            try:
                if kind == "journal":
                    records, damaged = coverage.load_discoveries(path, hasher)
                    entry.update(records=len(records), damaged_lines=damaged)
                    if damaged:
                        report["invalid_evidence"].append({**entry, "error": "damaged journal lines"})
                else:
                    records, stores = store_recipes([path], hasher)
                    entry["stores"] = stores
                destination.update(discovery_delta(destination, records))
            except EVIDENCE_ERRORS as error:
                report["invalid_evidence"].append({**entry, "error": str(error)})
    report["before_recipe_count"] = len(before)
    report["observed_recipe_count"] = len(after)
    return discovery_delta(before, after)


def resolve_sources(missing, manifest, game_root, overlay_root, hasher, report):
    """Resolve stage identities against installed bytes using the catalogue's own vertex layouts."""
    installed, provenance = assets.installed_assets(game_root, overlay_root)
    if {name: len(data) for name, (data, _) in installed.items()} != {
            name: spec["bytes"] for name, spec in manifest["assets"].items()}:
        raise ValueError("installed shader asset sizes differ from the preparation manifest")
    report["source_resolution"]["headers"] = provenance
    resolver = assets.Resolver(installed, hasher)
    if any(stage == "vertex" for stage, _ in missing):
        try:
            image, source = load_supported_image(game_root, catalogue.ROOT)
            resolver.add_vertex_sources(image, manifest["layouts"], source)
        except SOURCE_ERRORS as error:
            report["source_resolution"]["vertex_error"] = str(error)
    return [{**resolver.entries[stage, digest][0], "stage": stage, "hash": digest}
            for stage, digest in missing if (stage, digest) in resolver.entries]


def unresolved_recipes(recipes, missing):
    unknown = set(missing)
    rows = []
    for (path, digest), raw in sorted(recipes.items()):
        description = catalogue.describe_record(path.split("/")[0], digest, raw)
        referenced = {("vertex", description.vertex_hash), ("pixel", description.pixel_hash)}
        blocked = sorted(unknown.intersection(referenced))
        if blocked:
            rows.append({"path": path, "hash": digest,
                         "sources": [f"{stage}:{key}" for stage, key in blocked]})
    return rows


def prepare_candidate(args, report):
    def hasher(codes):
        return catalogue.sdk_hashes(codes, args.hash_helper.resolve())

    manifest_bytes = catalogue.read_bounded(args.manifest, 4 * 1024 * 1024)
    manifest = json.loads(manifest_bytes)
    report["input_catalogue_sha256"] = catalogue.sha256(manifest_bytes)
    discovered = collect_evidence(args, hasher, report)
    report["snapshot_delta"] = key_groups(discovered)
    if args.only_key:
        requested = set(args.only_key)
        discovered = {key: raw for key, raw in discovered.items() if "/".join(key) in requested}
        absent = sorted(requested.difference("/".join(key) for key in discovered))
        if absent:
            raise ValueError("requested recipes absent from verified evidence: " + ", ".join(absent))

    new = catalogue_delta(manifest, discovered)
    report["new_recipe_keys"] = key_groups(new)
    candidate, additions, missing = coverage.merge(manifest, new)
    if missing and args.game_root:
        try:
            sources = resolve_sources(missing, manifest, args.game_root, args.effective_overlay_root,
                                      hasher, report)
        except SOURCE_ERRORS as error:
            report["source_resolution"]["error"] = str(error)
        else:
            report["source_resolution"]["added"] = [f"{s['stage']}:{s['hash']}" for s in sources]
            manifest["sources"].extend(sources)
            candidate, additions, missing = coverage.merge(manifest, new)

    report["new_recipes"] = additions
    report["unresolved_sources"] = [f"{stage}:{digest}" for stage, digest in missing]
    report["unresolved_recipes"] = unresolved_recipes(new, missing)
    if report["invalid_evidence"]:
        return 1
    if missing:
        return 2
    if args.candidate_out:
        catalogue.write_json_exclusive(args.candidate_out, candidate)
        report["candidate"] = str(args.candidate_out.resolve())
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--journal", action="append", type=Path, default=[])
    parser.add_argument("--store", action="append", type=Path, default=[],
                        help="after-run .xpso file or snapshot directory, repeatable")
    parser.add_argument("--before-store", action="append", type=Path, default=[],
                        help="initial .xpso file or snapshot directory, repeatable")
    parser.add_argument("--manifest", type=Path,
                        default=catalogue.ROOT / "config/graphics_preparation.json")
    parser.add_argument("--game-root", type=Path, help="installed game used to resolve new source locators")
    parser.add_argument("--effective-overlay-root", type=Path)
    parser.add_argument("--hash-helper", type=Path, default=catalogue.ROOT /
                        "out/build/win-amd64-release/rb_blitz_shader_microcode_hash.exe")
    parser.add_argument("--only-key", action="append", default=[], metavar="BACKEND/PATH/HASH",
                        help="limit candidate to a verified recipe key, repeatable")
    parser.add_argument("--report-out", type=Path, help="optional evidence report (exclusive create)")
    parser.add_argument("--candidate-out", type=Path, help="optional manifest candidate (exclusive create)")
    args = parser.parse_args(argv)
    if not args.journal and not args.store:
        parser.error("at least one --journal or --store is required")
    if args.effective_overlay_root and not args.game_root:
        parser.error("--effective-overlay-root requires --game-root")
    if args.report_out and args.candidate_out and args.report_out.resolve() == args.candidate_out.resolve():
        parser.error("--report-out and --candidate-out require different files")
    if args.report_out and args.report_out.exists():
        parser.error(f"--report-out already exists: {args.report_out}")

    report = {"schema": 1, "inputs": [], "invalid_evidence": [], "source_resolution": {},
              "candidate": None}
    try:
        result = prepare_candidate(args, report)
    except EVIDENCE_ERRORS as error:
        report["error"] = str(error)
        result = 1
    if args.report_out:
        try:
            catalogue.write_json_exclusive(args.report_out, report)
        except OSError as error:
            print(f"shader run report failed: {error}", file=sys.stderr)
            return 1
        print(f"Shader Run evidence report {args.report_out}")
    else:
        print(json.dumps(report, indent=2))
    return result


if __name__ == "__main__":
    sys.exit(main())
