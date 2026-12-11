import pandas as pd
import numpy as np
import json
from pathlib import Path 
import argparse 

# Original source: https://github.com/jkierzkowski/zps/blob/4d7cd9c2eede277b91f2b394011232aad6198772/xlsx_to_json.py
# Adapted for TPCReco issue #47 by Maciej Weryński. 

def load_excel(path):
  data = pd.read_excel(path, sheet_name="HIgS_August",skiprows=[0,1,3,4],na_values=['-'])
  return data.dropna(how="all").reset_index(drop=True)

def translate(json_name,dict_json_x):
  if json_name in dict_json_x:
    return dict_json_x[json_name]
  raise ValueError(f'Invalid json name {json_name}!')

def json_maker(obj, df, i, k, v):
    if isinstance(obj, str):
        obj = obj.strip()

    if pd.isnull(obj):
        return None

    elif v == "num":
        return float(obj)
    
    elif v == "num_or_str":
        try:
            return float(obj)
        except (TypeError, ValueError):
            return str(obj) 
        
    elif k == "firstChunk":
        if len(obj) > 5:
            return int(obj[1:6])
        return int(obj[1:])

    elif k == "lastChunk":
        return last_ch(obj)

    elif k == "timeStamp":
        return str(obj).removeprefix("CoBo_")

    elif v == "str":
        if isinstance(obj, (float, np.floating)) and obj.is_integer():
            obj = int(obj)

        return str(obj)

    raise ValueError(f"Invalid type for {k!r}: column {df!r}, record {i + 1}, expected {v!r}.")

def last_ch(obj):
  if len(obj)>5:
    return int(obj[-4:])
  else:
    return int(obj[1:])

def template_loop(obj, template, dict_json_x):
    runs = []

    for i, row in obj.iterrows():
        run = {}

        for section, fields in template.items():
            run[section] = {}

            for key, value_type in fields.items():
                column = translate(key, dict_json_x)
                run[section][key] = json_maker(row[column], column, i, key, value_type)

        runs.append(run)

    return runs

def classify_run(description):
    if description in (None, "null", ""):
        return None, None

    text = " ".join(str(description).split()).lower()

    if not text:
        return None, None

    quality = "bad" if "not good" in text else "good"

    if text.startswith("physic"):
        run_type = "Physics"
    elif text.startswith("background"):
        run_type = "Background"
    elif text.startswith("pedestal"):
        run_type = "Pedestals"
    else:
        run_type = "Other"

    return run_type, quality

def custom_to_json(obj, campaign="2026"):
    campaign = str(campaign)

    config_files = {
        "2022": ("template_2022.json", "dict_json_2022.json"),
        "2026": ("template_2026.json", "dict_json_2026.json"),
    }

    if campaign not in config_files:
        raise ValueError("Campaign must be 2022 or 2026.")

    template_name, mapping_name = config_files[campaign]
    config_dir = Path(__file__).resolve().parent

    with open(config_dir / template_name, encoding="utf-8") as file:
        template = json.load(file)[0]

    with open(config_dir / mapping_name, encoding="utf-8") as file:
        dict_json_x = json.load(file)

    runs = template_loop(obj, template, dict_json_x)

    for run in runs:
        metadata = run["metaData"]

        metadata["campaign"] = f"HIgS_August_{campaign}"
        metadata["runTypeRaw"] = metadata.get("runType")
        metadata["runType"], metadata["quality"] = classify_run(metadata["runTypeRaw"])

        if campaign == "2022":
            events = run["averageDaqRates"]["zCoBoEventsPerRun"]

            if events is not None:
                run["averageDaqRates"]["zCoBoEventsPerRun"] = events * 1000

    return json.dumps(runs, indent=4, ensure_ascii=False, allow_nan=False)

def df_to_json(xpath, json_path, campaign="2026"):
    df = load_excel(xpath)
    json_str = custom_to_json(df, campaign=campaign)

    with open(json_path, "w", encoding="utf-8") as file:
        file.write(json_str)

    print(f"Successfully processed {xpath} for HIgS {campaign}!")
    print(f"JSON file has been generated at {json_path}!")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Convert HIgS XLSX run conditions to JSON.")

    parser.add_argument("xlsx_path", help="Path to the input XLSX file.")
    parser.add_argument("json_path", help="Path to the output JSON file.")
    parser.add_argument("--campaign", choices=["2022", "2026"], required=True)

    args = parser.parse_args()

    df_to_json(args.xlsx_path, args.json_path, campaign=args.campaign)