#!/usr/bin/env python3
# -*- coding: utf-8 -*-

"""

Adapted from Utilities/python/fileLoop.py:
    analyzeSingleBatch
    analyzeDataInDirectory
    runLoop

Functions which were adapted from other pre-existing files:

    get_graw_batches and timestamp matching in run_name_from_file_csv:
        Utilities/python/tpc_utils.py: getCSVinputList, getRunChunks

    is_complete_chunk:
        Analysis/python/makeRunList.py: isCompleteChunk
        Utilities/python/fileLoop.py: runChunks

    print_chunk_report:
        Analysis/python/makeRunList.py: findData

    Per-run and total chunk limits:
        Utilities/python/fileLoop.py: runChunks

    Run selection through helper_functions.is_run_selected:
        Analysis/python/runBatchJobs.py: selectRun

The related functions may use different interfaces and data formats.
"""

import os, time
from shlex import quote
from pathlib import Path  
import sys

repo = Path(__file__).resolve().parents[2]
for folder in (repo / "Utilities/python", repo / "PythonAnalysis/python"):
    if str(folder) not in sys.path:
        sys.path.append(str(folder))

from tpc_utils import waintUnitilProcCount
from helper_functions import load_run, find_run_index, find_run, find_energy, find_pressure, find_sampling_rate, find_drift_voltage, find_geometry_file, is_run_selected
from datetime import datetime

def get_run_conditions(runs, run_name): 
    
    run_idx = find_run_index(runs, run_name)

    energy = find_energy(runs, run_idx)
    pressure = find_pressure(runs, run_idx)
    sampling_rate = find_sampling_rate(runs, run_idx)

    return {
        "energy": energy,
        "pressure": pressure,
        "sampling_rate": sampling_rate
    }

################################################################
################################################################ 



def analyzeSingleBatch(runs, fileCSV, geometryFile, command, dry_run=False, readNEvents=10): #or readNEvents=None for example.  

    """Prepare reconstruction of one GRAW batch using run conditions from JSON.

    In dry-run mode, display the conditions and command.
    Otherwise, save the configuration and launch reconstruction in the
    background, redirecting its output to a log file.
    """
    
    fileCSV = ",".join(os.path.abspath(path.strip()) for path in fileCSV.split(","))
    geometryFile = os.path.abspath(geometryFile)

    run_name = run_name_from_file_csv(fileCSV)
    idx = find_run_index(runs, run_name)
    
    runId = find_run(runs, idx)
    outputDirectory = runId.removeprefix("CoBo_").replace(":", "-")
    firstFilename = os.path.basename(fileCSV.split(",")[0])
    batchId = "_".join(firstFilename.removesuffix(".graw").split("_")[2:])
    outputName = batchId + ".out"
    
    conditions = get_run_conditions(runs, run_name)
    
    pressure = conditions["pressure"]
    samplingRate = conditions["sampling_rate"]
    beamEnergy = conditions["energy"] 

    arguments = ""
    arguments += " --input.geometryFile " + quote(geometryFile)
    arguments += " --input.dataFile " + quote(fileCSV) 
    if readNEvents is not None:
        arguments += " --input.readNEvents " + str(readNEvents)
    arguments += " --conditions.pressure " + str(pressure) 
    arguments += " --conditions.samplingRate "+ str(samplingRate) 
    arguments += " --beamParameters.energy " + str(beamEnergy) 
    arguments += " --output.recoTree true" 
    arguments += " --eventFilter.enabled true"
    arguments += " --eventFilter.maxChargeLowerBound 1000"
  
    print("Running job id:", runId,"\nfor file(s):\n\t"+ fileCSV.replace(",","\n\t"))

    if dry_run:
        print("Matched run:", runId)
        print("Geometry file:", geometryFile)
        print("Pressure:", pressure, "mbar")
        print("Sampling rate:", samplingRate, "MHz")
        print("Beam energy:", beamEnergy, "MeV")
        print("Command:", command + arguments)
        return
    
    if not os.path.isdir(outputDirectory):

        os.mkdir(outputDirectory)

    previousDirectory = os.getcwd()
    os.chdir(outputDirectory)

    try:
        resources_dir = Path(geometryFile).parent
        
        for source in resources_dir.glob("*.xcfg"):
            destination = Path(source.name)
        
            if not destination.exists() and not destination.is_symlink():
                destination.symlink_to(source)


        configDumpCommand = quote(str(repo / "bin" / "dumpConfig")) + arguments 
        print(configDumpCommand)
        if os.system(configDumpCommand) != 0:

            raise RuntimeError(f"dumpConfig failed for run {runId}.")

        arguments += " > " + quote(outputName) + " 2>&1 &"

        print(command+arguments)
        if os.system(command+arguments) != 0:

            raise RuntimeError(f"Could not launch analysis for run {runId}.")
        time.sleep(2)
    finally:
        os.chdir(previousDirectory)

################################################
################################################



def analyzeDataInDirectory(dataPath, geometry_dir, procName, runs, dry_run=False, maxChunksPerRun=-1, processed_chunks=None, maxChunks=-1, selection=None):
    """Prepare batch analysis for GRAW files in one directory.

        Group files, report chunk counts, apply run selection and chunk limits,
        and choose geometry for each eligible batch. Skip incomplete groups
        and runs with metadata errors, then call analyzeSingleBatch in
        dry-run or execution mode.
    """
    command = quote(str(repo / "bin" / procName)) 
    procCount = 3
    skipped_count = 0 
    if processed_chunks is None:
        processed_chunks = {}
    
    if not os.path.isdir(dataPath):
        raise FileNotFoundError(f"Data directory does not exist: {dataPath}")

    runDataList = get_graw_batches(dataPath)
    if not runDataList:
        raise ValueError(f"No supported data files found in: {dataPath}")
    
    print_chunk_report(runDataList, dataPath)
    
    for batch_id in sorted(runDataList):
        if maxChunks >= 0 and sum(processed_chunks.values()) >= maxChunks:
            break

        fileCSV = runDataList[batch_id]

        if not is_complete_chunk(fileCSV):
            print(f"Skipping incomplete batch: {batch_id}")
            skipped_count += 1
            continue

        run_name = run_name_from_file_csv(fileCSV)

        if maxChunksPerRun >= 0 and processed_chunks.get(run_name, 0) >= maxChunksPerRun:
            continue

        try:
            if not is_run_selected(runs, run_name, selection):
                print(f"Skipping {run_name}: does not match selection.")
                skipped_count += 1
                continue

            get_run_conditions(runs, run_name)
            find_drift_voltage(runs, find_run_index(runs, run_name))

        except ValueError as error:
            print(f"Skipping {run_name}: {error}")
            skipped_count += 1
            continue 

        geometryFile = find_geometry_file(runs, run_name, geometry_dir)
            
        if not dry_run:
            waintUnitilProcCount(procName, procCount)

        analyzeSingleBatch(runs, fileCSV, geometryFile, command, dry_run=dry_run)

        processed_chunks[run_name] = processed_chunks.get(run_name, 0) + 1

    print(f"Skipped batches in {dataPath}: {skipped_count}")
################################################
################################################

def runLoop(datasets, procName, finalizeFunc, json_file, dry_run=False, maxChunksPerRun=-1, maxChunks=-1, selection=None):
    """Coordinate batch analysis across the supplied data directories.

    Load JSON run conditions once and apply selection and shared chunk
    limits across directories. In execution mode, wait for the analysis
    processes before calling finalizeFunc. Dry-run mode skips finalization.
    """
    runs = load_run(json_file)
    geometry_dir = Path(__file__).resolve().parents[2] / "resources"
    processed_chunks = {}

    for dataPath in datasets:
        if maxChunks >= 0 and sum(processed_chunks.values()) >= maxChunks:
            break

        analyzeDataInDirectory(dataPath, geometry_dir, procName, runs, dry_run=dry_run, maxChunksPerRun=maxChunksPerRun, processed_chunks=processed_chunks, maxChunks=maxChunks, selection=selection)
    
    if not dry_run:
        procCount = 1
        waintUnitilProcCount(procName, procCount)
        finalizeFunc()



def run_name_from_file_csv(fileCSV, windowSeconds=2):
    """Derive a run name from comma-separated GRAW filenames using AsAd0.

    Require matching CoBo and chunk identifiers and timestamps within
    windowSeconds of AsAd0. Return CoBo_YYYY-MM-DDTHH:MM:SS.
    Raise ValueError for unsupported filenames or inconsistent batches.
    """
    entries = []

    for file_path in fileCSV.split(","):
        filename = os.path.basename(file_path.strip())
        parts = filename.split("_")

        if len(parts) != 4 or not filename.endswith(".graw"):
            raise ValueError(f"Unsupported data filename: {filename!r}")

        cobo, asad, timestamp, chunk_name = parts
        chunk = chunk_name.removesuffix(".graw")

        if not (cobo.startswith("CoBo") and cobo[4:].isdigit() and asad.startswith("AsAd") and asad[4:].isdigit() and len(chunk) == 4 and chunk.isdigit()):
            raise ValueError(f"Unsupported data filename: {filename!r}")

        timestamp = datetime.strptime(timestamp.replace(":", "-"), "%Y-%m-%dT%H-%M-%S.%f")
        entries.append((cobo, asad, timestamp, chunk))

    reference_entries = [entry for entry in entries if entry[1] == "AsAd0"]

    if len(reference_entries) != 1:
        raise ValueError("The batch must contain exactly one AsAd0 file.")

    reference_cobo, _, reference_time, reference_chunk = reference_entries[0]

    for cobo, asad, timestamp, chunk in entries:
        if cobo != reference_cobo or chunk != reference_chunk:
            raise ValueError("The files belong to different CoBo devices or chunks.")

        difference = abs((timestamp - reference_time).total_seconds())

        if difference > windowSeconds:
            raise ValueError(f"The timestamps differ by more than {windowSeconds} seconds.")

    return "CoBo_" + reference_time.strftime("%Y-%m-%dT%H:%M:%S")

def is_complete_chunk(fileCSV):
    """Check whether a batch contains exactly one GRAW filename for each
    board AsAd0-AsAd3, with matching CoBo and chunk identifiers.

    Return True for a complete group and False otherwise.
    """

    files = fileCSV.split(",")

    if len(files) != 4:
        return False

    asad_ids = set()
    cobo_ids = set()
    chunk_ids = set()

    for file_path in files:
        filename = os.path.basename(file_path.strip())
        parts = filename.split("_")

        if len(parts) != 4 or not filename.endswith(".graw"):
            return False

        cobo, asad, timestamp, chunk_name = parts

        asad_ids.add(asad)
        cobo_ids.add(cobo)
        chunk_ids.add(chunk_name)

    return asad_ids == {"AsAd0", "AsAd1", "AsAd2", "AsAd3"} and len(cobo_ids) == 1 and len(chunk_ids) == 1


def get_graw_batches(dataPath, windowSeconds=2):
    
    """Group GRAW filenames by CoBo, chunk and timestamps relative to AsAd0.

        Match files within windowSeconds of an AsAd0 reference and return a
        dictionary of batch identifiers and comma-separated paths.
        Keep unmatched files in incomplete groups and raise ValueError
        when a file matches multiple references.
    """

    entries = []
    references = {}
    batches = {}

    for path in sorted(Path(dataPath).glob("CoBo*_AsAd*_*.graw")):
        parts = path.name.split("_")

        if len(parts) != 4:
            continue

        cobo, asad, timestamp, chunk_name = parts
        chunk = chunk_name.removesuffix(".graw")
        timestamp = datetime.strptime(timestamp.replace(":", "-"), "%Y-%m-%dT%H-%M-%S.%f")

        entries.append((cobo, asad, timestamp, chunk, path))

        if asad == "AsAd0":
            batch_id = path.stem
            references.setdefault((cobo, chunk), []).append((timestamp, batch_id))
            batches[batch_id] = []

    for cobo, asad, timestamp, chunk, path in entries:
        if asad == "AsAd0":
            batch_id = path.stem

        else:
            candidates = []

            for reference_time, reference_id in references.get((cobo, chunk), []):
                difference = abs((timestamp - reference_time).total_seconds())

                if difference <= windowSeconds:
                    candidates.append(reference_id)

            if len(candidates) > 1:
                raise ValueError(f"File matches more than one batch: {path.name}")

            if candidates:
                batch_id = candidates[0]
            else:
                run_time = timestamp.strftime("%Y-%m-%dT%H-%M-%S")
                batch_id = f"incomplete_{cobo}_{run_time}_{chunk}"

        batches.setdefault(batch_id, []).append(str(path))

    return {batch_id: ",".join(sorted(files)) for batch_id, files in sorted(batches.items())} 

def print_chunk_report(runDataList, dataPath):

    complete_counts = {}
    incomplete_count = 0

    for fileCSV in runDataList.values():
        if not is_complete_chunk(fileCSV):
            incomplete_count += 1
            continue

        run_name = run_name_from_file_csv(fileCSV)
        complete_counts[run_name] = complete_counts.get(run_name, 0) + 1

    print(f"\nData directory: {dataPath}")
    print("Complete chunks found per run:")

    if not complete_counts:
        print("No complete chunks found.")

    for run_name, count in sorted(complete_counts.items()):
        print(f"  {run_name}: {count}")

    print(f"Total complete chunks: {sum(complete_counts.values())}")
    print(f"Incomplete groups: {incomplete_count}\n")