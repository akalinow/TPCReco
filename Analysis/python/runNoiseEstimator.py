#!/usr/bin/env python3
"""Run tpcNoiseEstimator on the run data-set JSON files (makeRunList.py) in parallel.

Every run with data on disk (run.data_dir not empty) is processed (events drawn at random from all chunks of the run): the "noise" block of its JSON file is
(re)written and Noise_<run>.json and NoiseReport_<run>.ipynb are put into the output directory.
Runs with a noise block are skipped unless --force.

Example (inside the TPCReco container):
  runNoiseEstimator.py ../resources/HIgS_2022_runs --output /path/to/reports --events 3000 --jobs 8
"""
import argparse, glob, json, os, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("runDirs", nargs="+", help="directories with run data-set JSON files")
    parser.add_argument("--output", required=True, help="directory of the reports (Noise_<run>.json, NoiseReport_<run>.ipynb)")
    parser.add_argument("--events", type=int, default=3000, help="events per run, drawn at random from all chunks (default 3000; runs with fewer use all)")
    parser.add_argument("--jobs", type=int, default=8, help="parallel jobs (default 8)")
    parser.add_argument("--runType", default="", help="only runs of this type (Physics, Background, ...)")
    parser.add_argument("--force", action="store_true", help="also runs that already have a noise block")
    parser.add_argument("--pathMap", action="append", default=[],
                        help="prefix replacement OLD=NEW for the data files of the run JSONs (repeatable), e.g. on hepzc00")
    parser.add_argument("--binary", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "bin", "tpcNoiseEstimator"),
                        help="tpcNoiseEstimator executable (default: ../bin of this script)")
    args = parser.parse_args()

    files = []
    for runDir in args.runDirs:
        for f in sorted(glob.glob(os.path.join(runDir, "*.json"))):
            d = json.load(open(f))
            run = d.get("run", {})
            if not run.get("data_dir") or not d.get("input", {}).get("dataFile"):
                continue
            if not d.get("input", {}).get("geometryFile"):
                print(f"skipped (no geometry file for this working point): {os.path.basename(f)}")
                continue
            if args.runType and run.get("run_type") != args.runType:
                continue
            if "noise" in d and not args.force:
                continue
            files.append(os.path.abspath(f))
    os.makedirs(os.path.join(args.output, "logs"), exist_ok=True)
    print(f"{len(files)} runs, {args.jobs} jobs, {args.events} events each")

    def job(f):
        log = os.path.join(args.output, "logs", os.path.basename(f).replace(".json", ".log"))
        t0 = time.time()
        with open(log, "w") as out:
            rc = subprocess.call([args.binary, "--noiseEstimator.noiseRunFile", f, "--noiseEstimator.noiseEvents", str(args.events),
                                  "--noiseEstimator.noiseOutputDir", os.path.abspath(args.output)]
                                 + (["--noiseEstimator.noisePathMap", ",".join(args.pathMap)] if args.pathMap else []), stdout=out, stderr=subprocess.STDOUT)
        noise = json.load(open(f)).get("noise", {}) if rc == 0 else {}
        print(f"{os.path.basename(f)}: rc {rc}, {time.time() - t0:.0f} s, sigma {noise.get('sigma', '-')}, "
              f"UVW {noise.get('sigmaUVW', '-')}", flush=True)
        return rc

    with ThreadPoolExecutor(args.jobs) as pool:
        rcs = list(pool.map(job, files))
    failed = [f for f, rc in zip(files, rcs) if rc != 0]
    print(f"done: {len(files) - len(failed)} ok, {len(failed)} failed" + ("".join("\n  " + f for f in failed)))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
