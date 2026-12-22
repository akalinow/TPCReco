from json import JSONDecodeError
from pathlib import Path
import sys

repo = Path(__file__).resolve().parents[2]
for folder in (repo / "Utilities/python", repo / "PythonAnalysis/python"):
    if str(folder) not in sys.path:
        sys.path.append(str(folder))

from helper_functions import load_run, show_runs, unique_energy, find_runs_for_energy, find_energy, find_pressure, find_sampling_rate

def print_section(title):
    print("\n" + "=" * 60)
    print(title)
    print("=" * 60 + "\n") 

while True: 
    
    file = input("Please, type the JSON file path with the name of the file: ").strip()
    
    try: 
        
        runs = load_run(file) 
         
    except FileNotFoundError: 

        print(f"File: {file} does not exist. Try again.") 
        
        continue
        
    except OSError as error:
        print(f"Cannot open file: {error}. Try again.")
        continue

    except JSONDecodeError:
        print("The file does not contain valid JSON. Try again.")
        continue

    except UnicodeDecodeError:
        print("The file is not encoded in UTF-8. Try again.")
        continue

    break 

if not runs:
    print("No runs available.")
    raise SystemExit

while True:

    try: 

        print_section("Main menu") 
        
        print("1. Show the list of runs") 
        print("2. Show the run conditions for a specific run") 
        print("3. Find runs with a specific gamma energy") 
        print("4. Exit") 
              
        a = int(input("Type the number: "))
         
    except ValueError:
            
        print("Please, type an integer: 1, 2, 3 or 4.")
            
        continue       
        
    if a not in (1, 2, 3, 4): 
        
        print(f"{a} is not a valid option. Please, type 1, 2, 3 or 4.")
        
        continue

    if a == 1: 
        
        print_section("List of runs:") 
        
        show_runs(runs) 

        continue 

    if a == 2: 

        print_section("List of runs")
        
        show_runs(runs)
        
        while True: 
                
            try: 
                    
                idx = int(input("\nPlease, type the run index number (integer), to see the run conditions for this run: "))
                
            except ValueError:
                    
                print("Please, type an integer.")
                    
                continue
            
            if not 0 <= idx < len(runs):
                    
                print("Run index out of range.")
                    
                continue 

            print_section("Selected run conditions") 
            print("Run index:", idx)
            print("Campaign:", runs[idx]["metaData"].get("campaign", "not available"))

            fields = (
                ("Energy", find_energy, "MeV"),
                ("Pressure", find_pressure, "mbar"),
                ("Sampling rate", find_sampling_rate, "MHz"),
            )

            for label, reader, unit in fields:
                try:
                    value = reader(runs, idx)
                except ValueError as error:
                    print(f"{label}: not available ({error})")
                else:
                    print(f"{label}: {value} {unit}")

            break 
    
    elif a == 3: 
    
        printed_energies = unique_energy(runs) 
            
        print_section("Available gamma energies [MeV]")
            
        for i in range(len(printed_energies)): 
    
            print(printed_energies[i])
    
        if not printed_energies:
                
            print("No energies available.")
                
            continue 
            
        while True: 
        
            try: 
                    
                wanted_energy = float(input("\nPlease, type an available gamma energy [MeV]: "))  
                    
            except ValueError: 
                
                print("Please, type a number. ") 
    
                continue 
    
            if wanted_energy not in printed_energies:
                    
                print(f"The energy {wanted_energy} MeV is not available.") 
                    
                continue 
                
            break
    
        wanted_runs = find_runs_for_energy(runs, wanted_energy) 
    
        print_section(f"Runs with gamma energy {wanted_energy} MeV")
            
        for selected_run in wanted_runs:
            timestamp = selected_run["metaData"]["timeStamp"]
        
            if timestamp in (None, "null", ""):
                print("No CoBo run name")
            else:
                print(f"CoBo_{timestamp}") 

    elif a == 4: 
        print("\nGoodbye.\n")
        break
        
 

