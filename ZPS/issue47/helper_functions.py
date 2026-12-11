import json
import re
from pathlib import Path
import numpy as np 
##############################################################################
##############BELOW FUNCTIONS ADDED BY MACIEJ WERYNSKI (ISSUE 47)#############
##############################################################################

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
    
def load_run(filee):
    
    with open(filee, encoding = "utf-8") as file:      
    
        return json.load(file)  

def find_campaign(runs, idx): 

    campaign = runs[idx]["metaData"].get("campaign")

    if campaign not in ("HIgS_August_2022", "HIgS_August_2026"):
    
        raise ValueError(f"Run index {idx}: missing or unsupported campaign.")

    return campaign

def find_runs_for_energy(runs, energy): 

    energy = float(energy) 
        
    indexed_runs = [] 
    
    for run in runs: 
        
        current_energy = run["beam"]["gammaEnergy"] 
        
        if current_energy in (None, "null"): 
            
            continue
        
        elif float(current_energy) == energy: 
        
            indexed_runs.append(run) 

    return indexed_runs 

def unique_energy(runs): 

    energies = [] 
    
    for run in runs: 

        energy = run["beam"]["gammaEnergy"] 
        
        if energy in (None, "null"):  

            continue

        energies.append(float(energy)) 

    return np.unique(energies).tolist()  

def show_runs(runs): 

    for i, run in enumerate(runs): 
    
        if run["metaData"]["timeStamp"] in (None, "null"): 
                        
            print(f"Run index --> {i}, Run name --> no run name") 
            
        else: 
            
            print(f"Run index --> {i}, Run name --> CoBo_{run["metaData"]["timeStamp"]}") 

def find_energy_from_run(runs, date):
    date_part, time_part = date.split("T")
    run_name = f"CoBo_{date_part}T{time_part.replace('-', ':')}"

    idx = find_run_index(runs, run_name)
    return find_energy(runs, idx)

def find_energy(runs, idx):
    energy = runs[idx]["beam"]["gammaEnergy"]

    if energy in (None, "null"):
        raise ValueError(f"Run index {idx}: gamma energy is missing.")

    return float(energy)
    
def find_sampling_rate(runs, idx):
    sampling_rate = runs[idx]["getNIMSettings"]["samplingRate"]

    if sampling_rate in (None, "null"):
        raise ValueError(f"Run index {idx}: sampling rate is missing.")

    return float(sampling_rate)   

def find_pressure(runs, idx):

    campaign = find_campaign(runs, idx)
    conditions = runs[idx]["conditions"]

#to be determined if the approach is correct, or not.

    if campaign == "HIgS_August_2022":

        sensors = ("pbMKS626C", "p6CMR361")
    else:
        sensors = ("m2MKS910", "m3MKS910")

    readings = []

    for sensor in sensors:
        value = conditions.get(sensor)

        if value not in (None, "null", ""):
            readings.append(float(value))

    if not readings:
        raise ValueError(f"Run index {idx}: no pressure readings for {campaign}.")

    return sum(readings) / len(readings)
    
def find_run(runs, idx): 
    
    run = runs[idx]["metaData"]["timeStamp"]  

    if run in (None, "", "null"):
        raise ValueError(f"Run index {idx}: run is missing.")

    return "CoBo_" + run

def find_run_index(runs, run_name):
    if run_name in (None, "null", ""):
        raise ValueError("Run name is missing.")

    timestamp = run_name.removeprefix("CoBo_") 
    indices = []

    for idx, run in enumerate(runs):
        if run["metaData"]["timeStamp"] == timestamp:
            indices.append(idx)

    if len(indices) > 1:
        raise ValueError(f"Run {run_name} is not unique.")

    if indices:
        return indices[0]

    raise ValueError(f"Run {run_name} was not found.")

def find_run_name_from_run_index(runs, run_idx):
    run_name = runs[run_idx]["metaData"]["timeStamp"]

    if run_name in (None, "null", ""):
        raise ValueError(f"Run index {run_idx}: run name is missing.")

    return run_name
        
def find_drift_voltage(runs, idx):
    voltage = runs[idx]["conditions"]["driftV"]

    if voltage in (None, "null", ""):
        raise ValueError(f"Run index {idx}: drift voltage is missing.")

    return float(voltage)


def find_geometry_file(runs, run_name, geometry_dir):

    idx = find_run_index(runs, run_name)
    pressure = find_pressure(runs, idx)
    drift_voltage = find_drift_voltage(runs, idx)
    sampling_rate = find_sampling_rate(runs, idx)

    if not all(np.isfinite(value) for value in (pressure, drift_voltage, sampling_rate)):
        raise ValueError(f"Run {run_name}: geometry selection requires finite condition values.")

    nominal_pressure = round(pressure, -1)
    geometry_dir = Path(geometry_dir)

    if not geometry_dir.is_dir():
        raise FileNotFoundError(f"Geometry directory does not exist: {geometry_dir}")

    pattern = r"geometry_ELITPC_(\d+(?:\.\d+)?)mbar_(\d+(?:\.\d+)?)Vdrift_(\d+(?:\.\d+)?)MHz\.dat"
    matches = []

    for geometry_file in sorted(geometry_dir.glob("geometry_ELITPC_*.dat")):
        match = re.fullmatch(pattern, geometry_file.name)

        if match is None or not geometry_file.is_file():
            continue

        file_pressure, file_voltage, file_sampling_rate = map(float, match.groups())

        if (file_pressure, file_voltage, file_sampling_rate) == (nominal_pressure, drift_voltage, sampling_rate):
            matches.append(geometry_file)

    if not matches:
        raise ValueError(f"Run {run_name}: no geometry for {nominal_pressure:g} mbar, {drift_voltage:g} V, {sampling_rate:g} MHz in {geometry_dir}.")

    if len(matches) > 1:
        filenames = ", ".join(path.name for path in matches)
        raise ValueError(f"Run {run_name}: geometry is not unique: {filenames}")

    return str(matches[0].resolve())

def is_run_selected(runs, run_name, selection=None):
    if not selection:
        return True

    idx = find_run_index(runs, run_name)
    metadata = runs[idx]["metaData"]

    fields = (
        ("runType", "run_types"),
        ("quality", "qualities"),
        ("campaign", "campaigns")
    )

    for field, key in fields:
        allowed_values = selection.get(key)

        if allowed_values and metadata.get(field) not in allowed_values:
            return False

    selected_ids = selection.get("run_ids")

    if selected_ids:
        timestamp = metadata["timeStamp"]

        if not any(timestamp.startswith(value.removeprefix("CoBo_")) for value in selected_ids):
            return False

    readers = (
        ("energies", find_energy),
        ("pressures", find_pressure)
    )

    for key, reader in readers:
        allowed_values = selection.get(key)

        if not allowed_values:
            continue

        try:
            value = reader(runs, idx)
        except ValueError:
            return False

        if key == "pressures":
            value = round(value, -1)

        if not any(abs(value - float(wanted)) < 0.001 for wanted in allowed_values):
            return False

    return True 