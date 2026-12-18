#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Write the measured strip time response into the run data sets (JSON) of one working point.

The "timeResponse" block of a run JSON file holds the time response of a strip measured on the data and the
TPCDigitizerSRC settings that reproduce it in the MC:
  timeResponse.TPCDigitizerSRC  - peakingTime [ns] (AGET shape of the strip response file),
                                  timeTailFraction, timeTailTau [ns] (slow exponential tail added by the digitizer),
                                  subtractResponseDelay (the MC trigger refers to the signal; --keepResponseDelay: off)
  timeResponse.TriggerSimulator - TriggerThreshold [MeV] of the model of the data trigger (--triggerThreshold)
  timeResponse.fit              - the measured parameters with errors and the fit quality
  timeResponse.measuredRun, method, date, reference
makeRunList.py keeps the block when it rewrites the run files, and with --mc copies timeResponse.TPCDigitizerSRC of
the data runs of the same working point (pressure, drift voltage, sampling rate) into the MC data sets.

The block is written to every run of the working point of --run (same geometry file), or only to --run with --only.

Usage:
  setTimeResponse.py --run 2022-04-12T08-03-44 --peakingTime 347 --tailFraction 0.056 --tailTau 3220 \\
      [--fit '{"tau_err": 4, ...}'] [--reference TEXT] [--runs DIR] [--only]
"""

import argparse
import datetime
import glob
import json
import os


def resourcesDir():
    """resources/ with the run data sets: of the installation (<install>/python/../resources)
    or of the source tree (Analysis/python/../../resources)."""
    here = os.path.dirname(os.path.abspath(__file__))
    for path in (os.path.join(here, "..", "resources"), os.path.join(here, "..", "..", "resources")):
        if os.path.isdir(path):
            return os.path.normpath(path)
    return os.path.normpath(os.path.join(here, "..", "..", "resources"))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--run", required=True, help="run id of the measurement (file name without .json)")
    parser.add_argument("--peakingTime", type=int, required=True, help="[ns] AGET peaking time of the fit")
    parser.add_argument("--tailFraction", type=float, required=True, help="fraction of the charge in the slow tail")
    parser.add_argument("--tailTau", type=float, required=True, help="[ns] time constant of the slow tail")
    parser.add_argument("--fit", default="{}", help="JSON object with further fit results (errors, chi2, ...)")
    parser.add_argument("--reference", default="WarsawTPC_Claude/code/11_crosstalk.ipynb, section 10",
                        help="where the measurement is documented")
    parser.add_argument("--method", default="template of strip pulses of tracks nearly parallel to the readout plane, "
                        "chip crosstalk subtracted; fit: AGET shape (peaking time) x Gauss, plus exponential tail")
    parser.add_argument("--runs", default=os.path.join(resourcesDir(), "HIgS_2022_runs"),
                        help="directory with the run JSON files")
    parser.add_argument("--only", action="store_true", help="write only to --run, not to the whole working point")
    parser.add_argument("--triggerThreshold", type=float, default=0,
                        help="[MeV] TriggerSimulator.TriggerThreshold (model of the data trigger), 0: not set")
    parser.add_argument("--keepResponseDelay", action="store_true",
                        help="do not set TPCDigitizerSRC.subtractResponseDelay (default: set, i.e. the MC trigger refers "
                             "to the signal, not to the energy deposit, as in the data)")
    args = parser.parse_args()

    if args.peakingTime <= 0 or not 0 <= args.tailFraction <= 1 or args.tailTau <= 0:
        parser.error("invalid time response parameters")
    refFile = os.path.join(args.runs, args.run.replace(":", "-") + ".json")
    with open(refFile) as f:
        geometry = json.load(f)["run"]["geometry_file"]
    block = {
        "measuredRun": args.run,
        "method": args.method,
        "reference": args.reference,
        "date": datetime.datetime.now().strftime("%Y-%m-%d %H:%M"),
        "fit": dict(peakingTime=args.peakingTime, tailFraction=args.tailFraction, tailTau=args.tailTau,
                    **json.loads(args.fit)),
        "TPCDigitizerSRC": {"peakingTime": args.peakingTime, "timeTailFraction": args.tailFraction,
                            "timeTailTau": args.tailTau, "subtractResponseDelay": not args.keepResponseDelay},
    }
    if args.triggerThreshold > 0:
        block["TriggerSimulator"] = {"TriggerThreshold": args.triggerThreshold}
    files = [refFile] if args.only else sorted(glob.glob(os.path.join(args.runs, "*.json")))
    nWritten = 0
    for fileName in files:
        with open(fileName) as f:
            text = f.read()
        dataSet = json.loads(text)
        indent = len(text.split("\n", 2)[1]) - len(text.split("\n", 2)[1].lstrip()) or 2   # keep the file's indent
        if dataSet.get("run", {}).get("geometry_file") != geometry:
            continue
        dataSet["timeResponse"] = block
        with open(fileName, "w") as f:
            json.dump(dataSet, f, indent=indent)
            f.write("\n")
        nWritten += 1
    print("timeResponse of {} ({}) written to {} run files".format(args.run, geometry, nWritten))


if __name__ == "__main__":
    main()
