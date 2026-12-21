# Analysis module

Programs, batch drivers and ROOT macros for the analysis of reconstructed and raw TPC data,
mainly the HIgS 2022 (and 2026) O16(γ,α)C12 measurements.

All commands below are run inside the TPCReco container, from the `resources` directory
of an installed build (`bin/`, `python/`, `config/`, `examples/` are its siblings).
Run `make install` after building — the programs in `bin/` are the installed copies.

```Bash
cd <build>/resources
```

## Contents

| Directory   | Content |
|-------------|---------|
| `bin/`      | sources of the command line programs (table below) |
| `python/`   | batch drivers: `makeRunList.py`, `runBatchJobs.py` (data and MC), `runNoiseEstimator.py`, `setTimeResponse.py` |
| `../resources/HIgS_2022_runs/`, `../resources/HIgS_2026_runs/` | per-run data sets (one JSON file per run), made by `makeRunList.py`; in the top-level `resources/`, installed to `<install>/resources/` |
| `python/HIgS_2022_MC_runs/` | MC setups (one JSON file per setup), made by `makeRunList.py --mc` |
| `config/`   | configs for `recoEventsAnalysis`, `rawPedestalAnalysis`, cuts |
| `examples/` | ROOT macros for plotting the program outputs |
| `src/`, `include/` | analysis library (`HIGGS_analysis`, `TrackDiffusion_tree_analysis`, `Comp_analysis`, cuts, ...) |

### Programs

| Program | Input | Output |
|---------|-------|--------|
| `tpcReco` | GRAW / ROOT raw data | `TrackTree_<run>_<chunk>.root`: `trackTree` ntuple; with `--output.recoTree true` also the `TPCRecoData` tree (Track3D + EventInfo) |
| `makeMCTrackTree` | MC generator (`EventSourceMC`) | `MCTrackTree_*.root`: generated and reconstructed quantities per event |
| `recoEventsAnalysis` | `TPCRecoData` tree | `Histos.root`, `Trees.root` (HIgS analysis: cuts, beam-frame kinematics) |
| `rawTrackDiffusionAnalysis` | raw data + reco file (`TPCRecoData` or plain `trackTree`) | tree with transverse hit MEAN/RMS per U/V/W projection; optional event display dump |
| `rawSignalAnalysis`, `rawPedestalAnalysis` | raw data | signal / pedestal histograms |
| `tpcNoiseEstimator` | run JSON (raw data) | noise of the run: `noise` block of the run JSON, distributions, report notebook (section [Noise](#noise)) |
| `recoEventsClean`, `recoEventsDiff`, `recoEventsComparison` | reco files | event selection by id, comparison of two reconstructions |
| `recoEnergyScaleFitter` | reco events of calibration runs | length / energy scale and offset corrections (`--type length\|energy_cms\|energy_lab\|zenek`) |

Most programs take a JSON config as the first argument, and every config entry can be
overridden on the command line, e.g. `--input.readNEvents 1000`. The raw-data programs
(`rawTrackDiffusionAnalysis`, `rawSignalAnalysis`, `rawPedestalAnalysis`) and `recoEnergyScaleFitter`
have their own short options (`--dataFile`, `--geometryFile`, ...). Use `--help` for the options.

### Event lists (`--input.eventList`)

`tpcReco`, `tpcGRAW2ROOT`, `tpcGUI` and `tpcWebGUI` select the events of a list in the same way (class
`EventLoop` in `EventSources`; the same files as in the `tpcWebGUI` data sets). One event per line, comma or
space separated, `#` starts a comment line:

```
runId , entry , eventId     # e.g. 20260819180141 , 120 , 120  (entry = frame in the GRAW chunk)
runId , eventId
eventId                     # any run
```

**Every listed event** is processed, whatever `--input.dataFile` is:

* `runId , entry , eventId` lines: the chunk of the event is `(eventId - entry) / frames per chunk` (from chunk 0
  of the run); its GRAW files are searched in `--input.eventListDataPath` and its subdirectories by the run start
  time. Default of `--input.eventListDataPath`: the directory above the run directory of `--input.dataFile`.
  `--input.dataFile` may be empty (`--input.dataFile ""`): the chunk of the first listed event is opened.
* `runId , eventId` and `eventId` lines (no entry): the event is searched by its id in the files of
  `--input.dataFile` (needed then); an event of another run is not found.

The batch programs process the events chunk by chunk (each event once, each chunk read once); the GUIs follow
the order of the list. All runs are reconstructed with the settings of the job (geometry, conditions), so a
list should contain one working point. Output of `tpcReco`: `TrackTree_<list file name>.root`.

```Bash
../bin/tpcReco --input.dataFile "" --input.eventList events.txt --input.eventListDataPath /data/HIgS_2026 \
  --input.geometryFile geometry_ELITPC_110mbar_1470Vdrift_25MHz.dat --conditions.pressure 110 \
  --conditions.samplingRate 25 --beamParameters.energy 8.26 --eventFilter.enabled false
```

The event filter applies to the listed events in the batch programs (not in the GUIs). `--input.readNEvents`
is the number of events given to the program (read and accepted by the event filter), with or without a list
(before 2026-12-21: in `tpcReco` the number of events with a reconstructed track). A summary line is printed
(found / not found / filtered). Before 2026-12-21, `tpcReco` with `--input.dataFile` reconstructed only the
listed events of the run of the input files.
`frameId` in `trackTree` is the entry of the event in its chunk (before 2026-11-27 the sequential loop stored the
entry of the previous event, `frameId = n-1` for the n-th event).

## Quick start

Reconstruct 1000 MC events and plot the result:

```Bash
../bin/makeMCTrackTree ../config/config_GUI_MC.json --input.readNEvents=1000
root -l '../examples/makeMCPlots.cpp("MCTrackTree_<...>.root")'
```

Write the full `PEventTPC` data and a track tree for 1000 MC events:

```Bash
../bin/tpcGRAW2ROOT ../config/config_GRAW2ROOT_MC.json --input.readNEvents=1000
```

The output file names contain the run timestamp and the processing date.

## HIgS batch processing

### 1. Run list

The batch driver does not scan directories: it reads per-run data sets made from the experiment
logbooks by [makeRunList.py](python/makeRunList.py):

```Bash
../python/makeRunList.py --campaign 2022        # -> resources/HIgS_2022_runs/
../python/makeRunList.py --campaign 2026        # -> resources/HIgS_2026_runs/
../python/makeRunList.py --campaign 2022 --mc   # -> python/HIgS_2022_MC_runs/
```

Each `<run_id>.json` file holds the logbook metadata (`run` section: campaign, run type, quality,
beam energy, pressure, drift voltage, sampling rate, matching geometry file, data directory,
number of complete chunks found) plus `input`/`conditions`/`beamParameters` sections, so the same
file is also a data set in the tpcWebGUI Open dialog. The logbook paths, data directories and the
(pressure, drift voltage, sampling) → geometry file map are set in `CAMPAIGNS` and `GEOMETRY_FILES`
at the top of the script. Warnings are printed for Physics runs with beam OFF, missing geometry
files and chunk counts that differ from the logbook.

Regenerate the run list after adding data on disk or editing a logbook.

**MC setups.** With `--mc` the script writes one MC data set per setup (beam energy, pressure,
drift voltage) of the good Physics runs, `MC_<E>MeV_<p>mbar_<U>V.json`, with the same sections
and `run_type: "MC"`:

```json
"run":        {"run_id": "MC_9.85MeV_130mbar_1764V", "campaign": "HIgS_2022_MC", "run_type": "MC",
               "beam_energy_MeV": 9.85, "pressure_mbar": 130.0, ..., "n_events": 16000, "n_jobs": 4},
"input":      {"geometryFile": "...", "controllerConfigPath": "montecarlo_2prong_gun_PEventTPC.json",
               "fromGenerator": true},
"controller": {"ModuleConfiguration": {
                 "Generator": {"EventGenerator": {"Beam": {"GammaEnergy": {"distribution": "EProviderGaus",
                                                   "parameters": {"meanE": 9.85, "sigmaE": 0.197}}}}},
                 "GeantSim": {"gas_mixture": {"co2": 0.13}},
                 "ToyIonizationSimulator": {"Pressure": 0.13},
                 "TPCDigitizerSRC": {"sigmaXY": 1.0, "sigmaZ": 1.2}}}
```

The `controller` section is merged onto the controller template from `config/`
(dicts recursively, lists element by element), so any generator or simulation setting can be
changed per setup, e.g. the angular distributions in `Reactions`. The defaults (events, jobs,
beam energy spread, strip response σ per pressure) are in `MC_DEFAULTS` of `makeRunList.py`.
`--mc` overwrites the files of the generated setups and keeps other files in the directory,
so hand-made MC data sets can live there too.

**Measured strip time response.** The run files may carry a `timeResponse` block (written by
[setTimeResponse.py](python/setTimeResponse.py) for all runs of one working point, i.e. one geometry file; kept by
`makeRunList.py` when the run files are rewritten, like the `noise` block of `runNoiseEstimator.py`):

```Bash
../python/setTimeResponse.py --run 2022-04-12T08-03-44 --peakingTime 347 --tailFraction 0.056 --tailTau 3220 \
                             --fit '{"peakingTime_err": 4, "chi2ndf": 13.9}'
```

`timeResponse.TPCDigitizerSRC` holds the digitizer settings (`peakingTime` [ns], `timeTailFraction`, `timeTailTau`
[ns], `subtractResponseDelay`: the MC trigger refers to the signal; see `MonteCarlo/Modules/README.md`), and
`timeResponse.TriggerSimulator` the threshold of the model of the data trigger (`TriggerThreshold` [MeV], option
`--triggerThreshold`; 0.04 / 0.09 / 0.12 MeV at 130 / 190 / 250 mbar), `timeResponse.fit` the measurement. `makeRunList.py --mc` copies
`timeResponse.TPCDigitizerSRC` (and `timeResponse.TriggerSimulator`) of the data runs of the same working point into
the `controller` section of the MC setups (and the source run into their `timeResponse` section); setups of working points without a measurement keep
the template values (232 ns, no tail). A `peakingTime` other than 232 ns needs strip response files
`StripResponseModel_..._P<peakingTime>ns.root` in `stripResponsePath`. Current values (HIgS 2022,
WarsawTPC_Claude/code/11_crosstalk.ipynb, 17 Dec 2026): 130 mbar / 1764 V 409 ns, 6.5 %, 4.23 µs; 190 mbar / 3332 V
347 ns, 5.6 %, 3.22 µs; 250 mbar / 2744 V 357 ns, 7.3 %, 4.65 µs.

### 2. Processing: `runBatchJobs.py`

Edit the settings at the end of [runBatchJobs.py](python/runBatchJobs.py)
(the comment there lists all good Physics setups with their run and chunk counts):

```python
dataPathPrefix    = "/scratch_hdd/akalinow/ELITPC/data"   # GRAW files in <prefix>/<dataDirName>/<day dir>
dataDirName       = "HIgS_2022"
mcOutputDir       = "/scratch_hdd/akalinow/ELITPC/WarsawTPC_Claude/data/HIgS_2022_MC"
stripResponsePath = ".../MonteCarlo/Modules/StripResponseModel/"   # StripResponseModel_*.root for the MC sigmas
selectedRunTypes  = ["Physics"]   # "Physics" (data), "MC"
selectedEnergies  = []        # [MeV]
selectedCampaigns = []        # "HIgS_April_2022", "HIgS_August_2022", "HIgS_2022_MC"
selectedPressures = []        # [mbar]
selectedRunIds    = ["2022-08-22T22:03:11"]   # run_id prefixes, e.g. "MC_9.85MeV"
firstRunPerSetup  = False     # data: only the first run of each (E, campaign, p, Udrift) setup
maxChunksPerRun   = -1        # data: -1 = all
maxChunks         = -1        # data: total limit; a chunk takes ~40 min
mcEventsPerSetup  = -1        # MC: -1 = n_events of the data set
procCount         = 14        # parallel jobs (tpcReco + makeMCTrackTree)
```

An empty list means no selection on that field. Only runs of `good` quality are taken.
Energies 8.86, 9.85 and 13.1 MeV were measured in more than one setup — select the campaign or pressure.
With `selectedRunTypes = ["Physics", "MC"]` data and the matching MC are processed in one go,
e.g. `selectedEnergies = [9.85]`.

```Bash
../python/runBatchJobs.py
```

All jobs share one queue of `procCount` slots. The script returns when all jobs have finished
and their outputs are collected.

**Data.** One `tpcReco` job is started per chunk (4 AsAd GRAW files),
with geometry, pressure, sampling rate and beam energy taken from the run list.
The run list gives the day directory of each run (e.g. `20220822_extTrg_CO2_130mbar`);
the data are read from that directory under `dataPathPrefix/dataDirName`, wherever the run list says they are.
The outputs are collected in `HIgS_2022/<E>MeV/`:

```
HIgS_2022/9.85MeV/
  2022-08-22T22-03-11/          TrackTree_*.root, <chunk>.out logs, configDump.json
  2022-08-22T22-03-11.root      hadd of the run's TrackTree files
  plots/2022-08-22T22-03-11/    Histos.root, Trees.root, *.pdf
  git_version.dat
```

An existing run directory in the destination is overwritten.

The finalisation runs `recoEventsAnalysis` and `makePlots_HIGS.cpp` on the merged file.
`recoEventsAnalysis` needs the `TPCRecoData` tree, so the batch jobs run `tpcReco`
with `--output.recoTree true` (set in `Utilities/python/fileLoop.py`; off by default when
`tpcReco` is run by hand).

**MC.** `n_jobs` `makeMCTrackTree` jobs per setup (independent random seeds, highest pressure first)
generate and reconstruct O16(γ,α)C12 events in one pass (`input.fromGenerator`, no raw event files).
Each job gets its controller config: the template with the data set's `controller` section, the
absolute geometry path and `stripResponsePath`. Outputs:

```
<mcOutputDir>/9.85MeV_130mbar_1764V/job_<n>/   MC_*.root, job.out, controller.json, configDump.json
<mcOutputDir>/9.85MeV_130mbar_1764V.root       hadd of the jobs
<mcOutputDir>/git_version.dat
```

## Plotting macros (`examples/`)

| Macro | Input |
|-------|-------|
| `makePlots.cpp`, `makeCalibrationPlots.cpp` | `trackTree` (data, calibration) |
| `makeMCPlots.cpp` | `makeMCTrackTree` output |
| `makePlots_HIGS.cpp` | `Histos.root` from `recoEventsAnalysis`: `makePlots_HIGS("Histos.root", energyMeV)` |
| `makePlots_trackDiffusion.cxx` | `rawTrackDiffusionAnalysis` output: `makePlotsDiffusion(file)` |
| `dumpRawHistograms.cxx` | raw ROOT / GRAW file(s) |

```Bash
root -l -b -q '../examples/makePlots.cpp("HIgS_2022/9.85MeV/2022-08-22T22-03-11.root")'
```

## Track diffusion

```Bash
../bin/rawTrackDiffusionAnalysis config.json \
    --geometryFile <geometry.dat> --dataFile <GRAW files> --recoFile <TrackTree file> \
    --trackDistanceMM 10 --hitThreshold 0 --outputFile diffusion.root
```

`--recoFile` may be a `TPCRecoData` file or a plain `trackTree` ntuple (tracks rebuilt from the vertex
and the α/C end points). Event display dump and per-hit dump: JSON blocks `eventDump`
and `trackDiffusion.dumpHits`; see `--help`.

## Noise

`tpcNoiseEstimator` measures the electronic noise of a run in the pedestal-subtracted GRAW data, away from the
tracks, and derives the configuration of the MC module `TPCNoiseGenerator` (`MonteCarlo/Modules/README.md`).
Per event, a strip number (all sections) with a cell above `noiseThreshold` (35 ADC) is hot; the channels within
±`noiseMaskStrips` (8) strips of a hot one are not used, the others give, over the whole signal window:
amplitude distribution and σ (all, per direction, per channel), per-channel offset (window mean), time
autocovariance, correlation between strips and between the sections of a strip number, σ of the section sums, σ
per event, and per channel the pedestal: `pedestal`, the baseline subtracted by the reconstruction (mean of the
pedestal cells 5–25 plus the AGET FPN level there, all events), and `pedestalFrame`, the raw baseline over the whole
signal window (events where the channel is quiet; ~4 ADC above `pedestal`, the raw baseline rises after cell ~20).
Events: `noiseEvents` (3000) entries drawn at random (`noiseSeed`) from all chunks of the run (`noiseAllChunks`; the
chunks are found next to the chunk-0 files of the run JSON), all entries if the run has fewer. Noise model: offset² = autocovariance plateau (lags 40–75), FIR kernel = square root of the remaining
spectrum (lags ≤ 40), `noiseScaleUVW` = σ per direction / σ.

```Bash
../bin/tpcNoiseEstimator --noiseEstimator.noiseRunFile HIgS_2022_runs/2022-04-12T08-03-44.json \
    --noiseEstimator.noiseEvents 3000 --noiseEstimator.noiseOutputDir noise
```

Output:
- the `noise` block of the run JSON (other keys unchanged; kept by `makeRunList.py` when it rewrites the file):
  summary (σ, σ U/V/W, mean, skewness, kurtosis, autocorrelation, strip and section correlation) and
  `TPCNoiseGenerator` (`noiseOffsetSigma`, `noiseScaleUVW`, `noiseKernel`, signal window) — copy it into the MC
  controller configuration;
- `Noise_<run>.json`: all distributions, per-channel σ and pedestals, chunk / entry / event id of the events used;
- `NoiseReport_<run>.ipynb`: report notebook, executed with `jupyter nbconvert` (`noiseExecuteReport`).

Options: group `noiseEstimator` (`tpcNoiseEstimator --help`). Without `noiseRunFile` the input is
`input.dataFile`/`input.geometryFile` and no run file is written. `noisePathMap` (`OLD=NEW,...`) replaces prefixes
of the data paths in the run JSON (other machines). About 0.6 s per event (3000 events: ~30 min per run).
All runs with data, in parallel: `../python/runNoiseEstimator.py HIgS_2022_runs --output noise --jobs 8`
(runs with a `noise` block are skipped unless `--force`; `--events`, `--pathMap`).
