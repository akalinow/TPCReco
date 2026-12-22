# Concept

The key concept of the framework is to encapsulate each functional block of the simulation into `Module`. Modules are
run sequentially and can pass information to the ones after them in a sequence (for example result of the simulation can
be written to a file by the exporter module).

# Modules

All modules inherit from an abstract class [fwk::VModule](../UtilsMC/include/TPCReco/VModule.h). Each module has to
implement `VModule`'s pure virtual methods:
* `EResultFlag Init(boost::property_tree::ptree config)` - initialize module, called at the beginning of the simulation,
  takes BOOST propterty tree configuration as an argument
* `EResultFlag Process(ModuleExchangeSpace &event)` - main *player*, called for every event, does the module's work, can read from-
  and write to the `ModuleExchangeSpace`, which is used for inter-module communication
* `EResultFlag Finish()` - finish the run, called for each module at the end of the simulation, used for cleanup.

## Available modules

* [Generator](Generator) - Wrapper for [EventGenerator](../EventGenerator/README.md) for generating `SimEvent`s.
* [EventFileExporter](EventFileExporter) - Writes simulation results into ROOT files
* [GeantSim](GeantSim) - Handles Geant4 simulation of detector response - it takes `SimEvent` and tracks primary
  particles through the detector
* [ToyIonizationSimulator](ToyIonizationSimulator) - Simple ionization simulator based on `IonRangeCalculator`
* [TriggerSimulator](TriggerSimulator) - Simulates self-triggering of the TPC by finding `z` position of first energy
  deposit that reaches the readout plane (or, with `TriggerThreshold`, the threshold crossing of the shaped deposit
  signal, as the trigger of the data) and shifts the whole event appropriately
* [TrackTruncator](TrackTruncator) - Truncates `SimTrack`s in a `SimEvent` to active volume of the detector and possibly
  to GET electronics range
* [Track3DBuilder](Track3DBuilder) - Builds `Track3D` objects from `SimEvent` objects - they are required by the
  existing legacy code used for comparison between pure and reconstructed Monte Carlo
* [TPCDigitizerRandom](TPCDigitizerRandom) - TPC digitizer based on Artur's approach for UVW projection. Each deposit is
  smeared with a 3D Gaussian function by sampling with configurable number of points
* [TPCDigitizerSRC](TPCDigitizerSRC) - TPC digitizer based on Mikolaj's `StripResponseCalculator`. It reads generated
  strip response histograms from a ROOT file that corresponds to the chosen TPC working conditions (including:
  drift velocity, electronics sampling rate and peaking time, "effective" Gaussian diffusion). More strip response
  ROOT files can be generated using ROOT macro [testStripResponseCalculator](../../Reconstruction/examples/testStripResponseCalculator.cxx).
* [TPCNoiseGenerator](TPCNoiseGenerator) - Adds the electronic noise of the readout (time-correlated Gaussian noise
  with a per-channel offset) to every cell of the signal window of every channel of the digitized event

`RunController` class creates all the modules, initializes them (Init method), runs Process method in the right order, and then cleans up with Finish method.

## ModuleExchangeSpace

The modules communicate with each-other through [ModuleExchangeSpace](../UtilsMC/include/TPCReco/ModuleExchangeSpace.h).
It contains:
* `SimEvent`
* `PEventTPC`
* `Track3D`
* `eventraw::EventInfo`.

`RunController` class keeps one instance of `ModuleExchangeSpace` and passes it by reference to the modules' `Process`
methods, that way the modules have read/write access.

# Configuration

Configuration template:

```json
{
  "EnableTiming": {},
  "ModuleSequence": [
    "ModuleA",
    "ModuleB",
    "ModuleC"
  ],
  "GeometryConfig": {},
  "ModuleConfiguration": {
    "ModuleA": {},
    "ModuleB": {},
    "ModuleC": {}
  }
}
```

where:

* `"EnableTiming"` - `bool`, flag enabling timing benchmark of the sequence
* `"ModuleSequence"` - vector of `string`, sequence of modules to be run in the same order,
  here `"ModuleA"`, `"ModuleB"` and "`"ModuleC"`"
* `"GeometryConfig"` - `string`, path to `geometry_ELITPC.dat` configuration
* `"ModuleConfiguration"` - configuration of modules, each module receives a `JSON` object parsed
  into `boost::property_tree::ptree` object as an argument to `ModuleName::Init` method

**Note**: When module is enabled in `"ModuleSequnce"` list but does not have any configuration parameters an empty JSON object for that module has to be provided anyway in `"ModuleSequenceConfiguration"` list.

**Note**: JSON configuration files for Monte Carlo modules allow to use simple math expressions for scalar and vector parameters of type: `int`, `unsigned int`, `float`, `double` and `bool`, provided that math expressions are enclosed in quotes (e.g. `"TMath::Pi()"`, `"M_PI"`, `"!true"`).


## Correct sequence of modules

The correct order of modules in the `"ModuleSequence"` vector is important, because
some of the modules are mandatory, while others are optional or mutually exclusive:
- MANDATORY: [Generator](Generator) - Should be the very first module.
- Optional: [GeantSim](GeantSim) - Required for `Track3D`s and raw signals.
Place after `Generator`. Mutually exclusive with `ToyIonizationSilmulator`.
- Optional: [ToyIonizationSimulator](ToyIonizationSimulator) - Required for `Track3D`s and raw signals. Place after `Generator`. Mutually exclusive with `GeantSim`.
- Optional: [TriggerSimulator](TriggerSimulator) - Required for truncated `Track3D`s/`SimEvent`s and delayed raw signals. Place after `GeantSim`/`ToyIonizationSimulator`.
- Optional: [TrackTruncator](TrackTruncator) - Required for truncated `Track3D`s/`SimEvent`s. Place after `TriggerSimulator` (if present) or after `TPCDigitizerRandom`/`TPCDigitizerSRC` (otherwise).
- Optional: [TPCDigitizerRandom](TPCDigitizerRandom) - Required for raw signals. Place after `TriggerSimulator` (if present) or after `GeantSim`/`ToyIonizationSimulator` (otherwise). Mutually exclusive with `TPCDigitizerSRC`.
- Optional: [TPCDigitizerSRC](TPCDigitizerSRC) - Required for raw signals. Place after `TriggerSimulator` (if present) or after `GeantSim`/`ToyIonizationSimulator` (otherwise). Mutually exclusive with `TPCDigitizerRandom`.
- Optional: [TPCNoiseGenerator](TPCNoiseGenerator) - Electronic noise. Place right after `TPCDigitizerRandom`/`TPCDigitizerSRC`.
- Optional: [Track3DBuilder](Track3DBuilder) - Required for `Track3D`s. Place after `TPCDigitizer[*]` (if present), else after `TrackTruncator`/`TriggerSimulator` (if present), else after `GeantSim`/`ToyIonizationSimulator`. One of `TPCDigitizer[*]` modules must be present in order to populate `RecHit2D` deposits per track in `Track3D` collections.
- MANDATORY: [EventFileExporter](EventFileExporter) - Should be the very last module.

Typical module sequences are shown below:

**Example 1** - Generate only `SimEvent`s and store them to ROOT file.
```json
  "ModuleSequence": [
    "Generator",
    "EventFileExporter"
  ]
```

**Example 2** - Get ionization losses from SRIM, do not truncate tracks due to fiducial volume and electronics, store `SimEvent`s and `Track3D`s to ROOT file:
```json
  "ModuleSequence": [
    "Generator",
    "ToyIonizationSimulator",
    "Track3DBuilder",
    "EventFileExporter"
  ]
```
Since TPC signal digitizer module is absent, the charge deposits (after diffusion & electronics effects) in both `Track3D`s and `PEventTPC` branches will not be populated. Only `SimHits` deposits will be available (without diffusion & electronics effects).

**Example 3** - Get ionization losses from Geant4, truncate tracks due to fiducial volume and electronics, store `SimEvent`s, `Track3D`s as well as simulated raw data for `PEventTPC` in a single ROOT file:
```json
  "ModuleSequence": [
    "Generator",
    "GeantSim",
    "TriggerSimulator",
    "TrackTruncator",
    "TPCDigitizerSRC",
    "Track3DBuilder",
    "EventFileExporter"
  ]
```
For this full-chain configuration, provided that no branches are suppressed in `EventFileExporter` module, the typical performance of generating 2-prong (alpha+<sup>12</sup>C) event samples is:
* generation speed: 0.95 s / evt / CPU core
* disk storage: 213 kB / evt.

**Note**: In order to avoid creating a very large ROOT output file it is advised to **split** generation of Monte Carlo data samples into several chunks of no more than **10k events** each.


# Configuration of individual modules

## EventFileExporter

Configuration template:

```json
{
  "FileName": {},
  "EnabledBranches": [
    {},
    {}
  ],
  "DisabledBranches": [
    {},
    {}
  ]
}
```

where:

* `"FileName"` - `string`, name of the output file
* `"EnabledBranches"` - vector of `string` describing branches to be saved into file, available branches:
  * `"SimEvent"` - pure Monte Carlo data (`SimEvent`)
  * `"PEventTPC"` - *raw* data (`PEventTPC`), requires one of `TPCDigitizer[*]` modules. 
    **Note**: Saving digitized `PEventTPC` charge maps to the output ROOT file is disabled to optimize disk space.
    If needed, it can be re-enabled by editing `"EventFileExporter"` part of JSON file.
  * `"Track3D"` - *'reconstructed'* data (`Track3D`), requires `Track3DBuilder` module
* `"DisabledBranches"` - vector of `string` describing branches to be excluded from saving into file.
  Branches can belong to two ROOT `TTree`'s stored into the output file (`"TPCData"` and `"TPCRecoData"`).
  List of all possibilities can be found by running `TTree::Print()` on the given tree. Branches occupying most space:
  * `"TPCData.tracks.hits"` - `std::vector` with all energy deposits (`SimHits`) generated by Geant4/ToyMC
  * `"TPCData.myChargeMap"` - `std::map` with all digitized charges needed for creating `PEventTPC`
  * `"TPCData.myChargeArray[3][3][256][512]"` - C-style array for ML purposes that holds the *same* information as `std::map` from the previous point (`"TPCData.myChargeArray*"` also works).
  * `"TPCRecoData.mySegments.myRecHits"` - `std::vector` with digitized deposits (`RecHit2D`) associated with individual generator level tracks (`TrackSegment3D`)

## GeantSim

Configuration template:

```json
{
  "EnableAlphaStraggling": true,
  "Temperature": 293.15,
  "gas_mixture": {
    "co2": 0.25,
    "he": 0.0
  },
  "magnetic_field": {
    "magnetic_field_ON": false,
    "magnetic_field_map": "/scratch/MonteCarloSimulations/Geant4/PurgMag3D.TABLE",
    "magnetic_field_offset": 200
  },
  "GeometryConfig": {
    "UseMaterials": false,
    "ModelPath": "/scratch/MonteCarloSimulations/Geant4/GEANT_elitpc_model_20180302/STL/",
    "MaterialColors": {
      "aluminium": {
        "r": 132,
        "g": 135,
        "b": 137,
        "alpha": 1
      },
      "peek": {
        "r": 222,
        "g": 184,
        "b": 135,
        "alpha": 1
      },
      "kapton": {
        "r": 236,
        "g": 206,
        "b": 106,
        "alpha": 1
      },
      "copper": {
        "r": 184,
        "g": 115,
        "b": 51,
        "alpha": 1
      },
      "stainless": {
        "r": 132,
        "g": 135,
        "b": 137,
        "alpha": 0.2
      },
      "FR4": {
        "r": 4,
        "g": 179,
        "b": 109,
        "alpha": 1
      }
    },
    "Solids": {
      "kapton": [
        "*gem_kapton*",
        "*ISO_KF40_window_kapton*"
      ],
      "stainless": [
        "*drift_conn*",
        "*M2*",
        "*pcb_compression_plate*",
        "*vessel_collar*",
        "*vessel_barrel_wall*",
        "*ISO_KF40_weld_flange*",
        "*vessel_endcap1*",
        "*vessel_endcap2*",
        "*ISO_KF40_full_nipple_130mm*",
        "*ISO_KF40_window_flange_35mm*",
        "ISO_KF40_centering_ring_modified*",
        "*PFEIFFER_170SFK040-06"
      ],
      "copper": [
        "*gem_cu_layer1*",
        "*gem_cu_layer2*",
        "*pcb_gnd_top*",
        "*pcb_gnd_bottom*"
      ],
      "aluminium": [
        "*drift_strip1*",
        "*drift_strip2*",
        "*cathode_plate*",
        "*ISO_KF40_clamp*"
      ],
      "peek": [
        "*gem_frame*",
        "*drift_rod*",
        "*drift_screw*",
        "*drift_spacer*",
        "*drift_spacer2*",
        "*drift_frame1*",
        "*drift_frame2*"
      ],
      "FR4": [
        "*pcb_readout_core*"
      ]
    }
  }
}
```

where:

* `"EnableAlphaStraggling"` - `bool`, switch to enable multiple scattering for <sup>4</sup>He/<sup>3</sup>He particles
* optional EM physics switches (absent = previous behaviour / Geant4 defaults):
  * `"IonStoppingModel"` - `"default"` (G4ionIonisation default models) or `"ICRU73"` (ICRU73 stopping powers for ions heavier than He)
  * `"AlphaMscModel"` - angular scattering model for <sup>4</sup>He/<sup>3</sup>He (and GenericIon, see below):
    `"Urban"` (default, G4hMultipleScattering with G4UrbanMscModel), `"WentzelVI"` (WentzelVI msc + single Coulomb
    scattering above the msc angular limit) or `"SingleScattering"` (single Coulomb scattering only, at all angles unless
    `"MscThetaLimit"` is given)
  * `"EnableIonMsc"` - `bool` (default `false`), apply the `"AlphaMscModel"` scattering also to GenericIon (<sup>12</sup>C, <sup>16</sup>O, ...)
  * `"NuclearStopping"` - `bool` (default `false`), add G4NuclearStopping (below 1 MeV) for <sup>4</sup>He/<sup>3</sup>He and GenericIon;
    energy loss only, no angular deflection
  * `"MscMuHadLateralDisplacement"` - `bool` (Geant4 default `false`), lateral displacement within a msc step
  * `"MscMuHadStepLimitType"` - `"Minimal"` (Geant4 default), `"UseSafety"`, `"UseSafetyPlus"` or `"UseDistanceToBoundary"`
  * `"MscMuHadRangeFactor"` - `float` (Geant4 default 0.2), msc step limit as a fraction of the range
  * `"MscThetaLimit"` - `float`, rad, msc/single-scattering boundary angle (WentzelVI and Coulomb scattering only)
  * `"FactorForAngleLimit"` - `float` (Geant4 default 1), scales the WentzelVI angular limit

  The `MscMuHad*` parameters are global: they act on all particles other than e<sup>+</sup>/e<sup>-</sup> with msc
  (alpha, He3, protons, GenericIon).
* `"Temperature"` - `float`, gas temperature in K
* `"gas_mixture"` - describes partial pressures of mixture components:
  * `"p_co2"` - `float`, CO<sub>2</sub> pressure in bar
  * `"p_he"` - `float`, He pressure in bar
* `"magnetic_field"` - configuration of the magnetic field of the purging magnet (optional):
  * `"magnetic_field_ON"` - `bool`, magnetic field ON(`true`) or OFF(`false`)
  * `"magnetic_field_map"` - `"string"`, path to magnetic field table
  * `"magnetic_field_offset"` - `float`, offset along beam axis in mm
* `"GeometryConfig"` - configuration of the geometry:
  * `"UseMaterials"` - `bool`, flag to use STL files for geometry, if `false` then a simple cube of **1m x 1m x 1m** volume filled with the specified gas mixture is created. The initialization will be much shorter, and the code will run a little bit faster (about 10%), but the tracks originated outside of the active TPC volume will
not be obscured by the realistic drift cage and vacuum vessel geometry!
  * `"ModelPath"` - `string`, path to the directory with STL files
  * `"MaterialColors"` - definition of material colors, as in the config above
  * `"Solids"` - definition of different solids for each material, wildcards can be used.


The code will run a little bit faster (about 10%), but the tracks originated outside of the active TPC volume will
not be obscured by the realistic drift cage and vacuum vessel geometry!

## Generator

Configuration template:

```json
{
  "EventGenerator": {}
}
```

where:

* `"EventGenerator"` - `JSON`, configuration of `EventGenerator`, as described [here](../EventGenerator/README.md)

## ToyIonizationSimulator

Configuration template:

```json
{
  "Temperature": {},
  "Pressure": {},
  "PointsPerMm": {}
}
```

where:

* `"Temperature"` - `float`, gas temperature in K
* `"Pressure"` - `float`, gas pressure in bar
* `"PointsPerMm"` - `float`, number of `SimHit` energy deposits per milimeter to be simulated

## TPCDigitizerRandom

Configuration template:

```json
{
  "GeometryConfig": {},
  "sigmaXYmin": {},
  "sigmaXYmax": {},
  "sigmaZmin": {},
  "sigmaZmax": {},
  "NSamplesPerHit": {},
  "MeVToChargeScale": {},
  "driftDiffusionT": {},
  "driftDiffusionL": {},
  "driftGEMZ": {},
  "stripLookupCellMM": {}
}
```

where:

* `"GeometryConfig"` - `string`, path to `geometry_ELITPC.dat` configuration
* `"sigmaXYmin"`, `"sigmaXYmax"` - `float`, sigma in XY_DET plane perpendicular to drift direction in millimiters, drawn
  uniformly from [min, max] once per event (min = max for a fixed value)
* `"sigmaZmin"`, `"sigmaZmax"` - `float`, sigma along drift direction Z_DET in millimiters, drawn as above
* `"NSamplesPerHit"` - `int`, number of random samples around each `SimHit` location
* `"MeVToChargeScale"` - `float`, number of ADC counts per MeV
* `"driftDiffusionT"` - `float`, optional (default 0 = off), transverse diffusion coefficient in mm/sqrt(cm)
* `"driftDiffusionL"` - `float`, optional (default 0 = off), longitudinal diffusion coefficient in mm/sqrt(cm)
* `"driftGEMZ"` - `float`, optional, Z_DET of the GEM plane in millimiters before the `TriggerSimulator` shift (default: the
  lower drift cage acceptance limit of the geometry, `DRIFT CAGE ACCEPTANCE`)

With `driftDiffusionT`/`driftDiffusionL` > 0 the width grows with the physical drift distance
d = z_true - `driftGEMZ` [cm], where z_true is the hit position before the `TriggerSimulator` shift (recovered per event
from the true and the trigger-shifted vertex): sigma^2 = sigma0^2 + D^2 d, with sigma0 = `sigmaXY` / `sigmaZ` (the
non-diffusion part). Diffusion coefficients for the HIgS 2022 working points (pure CO2, Magboltz): 0.199 mm/sqrt(cm)
(190 mbar, 3332 V), 0.205 (250 mbar, 2744 V), 0.263 (130 mbar, 1764 V); D_L = D_T within 1 %.

* `"stripLookupCellMM"` - `float`, optional (default 0.05), cell size in millimiters of the strip lookup table; 0
  disables the table (exact `TH2Poly::FindBin` per sample, about 7 times slower)

Each sample is assigned to the strip of the pad containing it and to the nearest time cell (cell i covers
[i-0.5, i+0.5) in fractional cells, as in the reconstruction). No electronics time response is applied.
The strip is found in a lookup table made at initialisation: the UVW active area is divided into square cells of
`stripLookupCellMM` and every strip polygon is rasterized into it (cell centres). Strip boundaries are displaced by at
most half a cell; with 0.05 mm, 0.45 % of the charge goes to a neighbouring strip compared with the exact lookup
(190 mbar, sigmaXY = 0.5 mm). The table takes about 55 MB.

## TPCDigitizerSRC

Configuration template:

```json
{
  "GeometryConfig": {},
  "StripResponsePath": {},
  "sigmaXY": {},
  "sigmaZ": {},
  "MeVToChargeScale": {},
  "th2PolyPartitionX": {},
  "th2PolyPartitionY": {},
  "peakingTime": {},
  "nStrips": {},
  "nCells": {},
  "nPads": {},
  "driftDiffusionT": {},
  "driftDiffusionL": {},
  "driftGEMZ": {},
  "driftSubCharges": {},
  "haloFractionT": {},
  "haloSigmaT": {},
  "haloFractionL": {},
  "haloSigmaL": {},
  "timeTailFraction": {},
  "timeTailTau": {},
  "subtractResponseDelay": {},
  "gainMapFile": {},
  "adcPoissonSmear": {},
  "adcSmearScale": {},
  "eventGainSmear": {}
}
```

where:

* `"GeometryConfig"` - `string`, path to `geometry_ELITPC.dat` configuration
* `"StripResponsePath"` - `string`, path to directory where strip responses are stored
* `"sigmaXY"` - `float`, sigma for diffusion in XY_DET plane perpendicular to drift direction in millimiters
* `"sigmaZ"` - `float`, sigma for diffusion along drift direction Z_DET in millimiters
* `"MeVToChargeScale"` - `float`, number of ADC counts per MeV
* `"th2PolyPartitionX"` - `int`, repartition parameter for `TH2Poly` in `GeometryTPC`, X_DET direction
* `"th2PolyPartitionY"` - `int`, repartition parameter for `TH2Poly` in `GeometryTPC`, Y_DET direction
* `"peakingTime"` - `float`, peaking time of AGET electronics in nanoseconds (0 or e.g. 232 ns); selects the strip
  response file (`..._P<peakingTime>ns.root`), whose time part is the AGET shape (t/τ)³ exp(-3t/τ) sin(t/τ), t < πτ.
  Measured effective values of the HIgS 2022 data: 409 / 347 / 357 ns at 130 / 190 / 250 mbar ("timeResponse" block
  of the run JSON files, see below)
* `"nStrips"` - `int`, number of neighbouring strips considered during UVW projection
* `"nCells"` - `int`, number of neighbouring cells considered during UVW projection
* `"nPads"` - `int`, number of neighbouring pads considered during UVW projection
* `"driftDiffusionT"` - `float`, optional (default 0 = off), transverse diffusion coefficient in mm/sqrt(cm)
* `"driftDiffusionL"` - `float`, optional (default 0 = off), longitudinal diffusion coefficient in mm/sqrt(cm)
* `"driftGEMZ"` - `float`, optional, Z_DET of the GEM plane in millimiters before the `TriggerSimulator` shift (default: the
  lower drift cage acceptance limit of the geometry, `DRIFT CAGE ACCEPTANCE`)

With `driftDiffusionT`/`driftDiffusionL` > 0 the width grows with the physical drift distance
d = z_true - `driftGEMZ` [cm], where z_true is the hit position before the `TriggerSimulator` shift (recovered per event
from the true and the trigger-shifted vertex): sigma^2 = sigma0^2 + D^2 d, with sigma0 = `sigmaXY` / `sigmaZ` (the
non-diffusion part). Diffusion coefficients for the HIgS 2022 working points (pure CO2, Magboltz): 0.199 mm/sqrt(cm)
(190 mbar, 3332 V), 0.205 (250 mbar, 2744 V), 0.263 (130 mbar, 1764 V); D_L = D_T within 1 %.
* `"driftSubCharges"` - `int`, optional (default 10), number of sub-charges per hit for the drift diffusion
* `"haloFractionT"`, `"haloSigmaT"` - `float`, optional (default 0 = off), fraction of the sub-charges displaced in
  addition by a Gaussian of `haloSigmaT` millimiters in X_DET and Y_DET (transverse halo)
* `"haloFractionL"`, `"haloSigmaL"` - `float`, optional (default 0 = off), the same along Z_DET (longitudinal halo)

The halo describes the wide component of the measured charge profiles across the track, not explained by the
diffusion: about 7-8 % of the charge with a total width of about 2.2 mm (transverse) and 9 % with 2.3 mm
(longitudinal) at 190 and 250 mbar, independent of the drift distance (HIgS 2022 data, after subtracting the flat
noise). A halo sub-charge has the width sqrt(D^2 d + haloSigma^2) before the strip response. With the halo the hits
are split into `driftSubCharges` sub-charges also when the drift diffusion is off; without it no extra random numbers
are drawn (same events as before for a given seed).
* `"timeTailFraction"`, `"timeTailTau"` - `float`, optional (default 0 = off), slow tail of the strip time response:
  after all deposits of the event are added, every channel waveform q(t) becomes
  (1 - `timeTailFraction`) q(t) + `timeTailFraction` (q * e)(t), with e the causal exponential exp(-t/`timeTailTau`)
  (`timeTailTau` in ns) normalised to unit sum over the time cells. The charge is conserved except for the part of the
  tail beyond the last time cell. The fast part of the response (AGET shape, `peakingTime`) stays in the strip response
  file. Measured on the HIgS 2022 data (pulses of tracks nearly parallel to the readout plane, chip crosstalk
  subtracted; WarsawTPC_Claude/code/11_crosstalk.ipynb, 17 Dec 2026): 6.5 / 5.6 / 7.3 % of the charge with 4.2 / 3.2 /
  4.7 µs at 130 / 190 / 250 mbar. The values per working point are kept in the `"timeResponse"` block of the run JSON
  files (`Analysis/python/setTimeResponse.py`); `makeRunList.py --mc` copies them (with `peakingTime`) into the MC data
  sets of the same working point. Applied also to the per-track events of Track3DBuilder.
* `"subtractResponseDelay"` - `bool`, optional (default false): the mean delay of the time kernel of the strip response
  file (7.75 time cells for 232 ns, 11.6 / 13.7 cells for 347 / 409 ns at 25 MHz) is subtracted from Z_DET of every
  deposit where the charge is put (the drift distance for diffusion is unchanged). TriggerSimulator
  places the first energy deposit at `TriggerArrival` of the window, while the signal appears later by the response
  delay; in the data the trigger fires on the signal. With this option the first signal is at `TriggerArrival`, as in
  the data (HIgS 2022 nearly horizontal tracks: first-arrival Z_DET of the MC 1.4-3.4 mm late without it). The slow
  tail is not part of the delay. Set by `makeRunList.py --mc` together with the measured time response.
* `"gainMapFile"` - `string`, optional (default empty = uniform gain): relative gain map of the readout plane against
  X_DET, file format of `DataFormats/include/TPCReco/GainMap.h` (e.g. `gainMap_HIgS2022_xDET.dat`; resolved like other
  resource paths). The charge of every deposit is multiplied by g(X_DET) at the deposit position, i.e. the inverse of
  the correction of the data reconstruction (`input.gainMapFile`, which is ignored for MC input). The map is normalised
  to <g> = 1 weighted by the deposited energy, so `MeVToChargeScale` keeps its meaning. HIgS 2022 (map v2, 10 mm bins):
  g = 0.91-0.97 at |X_DET| >= 130 mm, 1.00-1.045 in the middle, 0.986 in the central bin [-5, 5] mm.
* `"adcPoissonSmear"` - `bool`, optional (default false): Poisson-like spread of the ADC values. After all charges of
  the event (and the slow tail) are added, every cell value v > 0 is replaced by a Gaussian of mean v and sigma
  sqrt(`adcSmearScale` * v) if v / `adcSmearScale` > 20, otherwise by `adcSmearScale` * Poisson(v / `adcSmearScale`).
  Applied before the noise (`TPCNoiseGenerator`), not to the per-track events of Track3DBuilder.
* `"adcSmearScale"` - `float`, optional (default 1): variance per ADC count of the spread above (1 = Poisson in ADC
  counts). With 1 the relative spread of the event charge is about 1/sqrt(Q[ADC]), e.g. 0.1 % for 10^6 ADC.
* `"eventGainSmear"` - `float`, optional (default 0 = off): relative sigma of an event-level gain fluctuation. One
  factor per event, Gaussian with mean 1 (redrawn if <= 0), multiplies the charge of all deposits of the event (also the
  per-track events of Track3DBuilder). HIgS 2022 (22 Dec 2026, data reconstructed as the MC): the charge ratio
  R = Q/(G E_dep(ranges)) of the data is matched with 0.042 at 190 mbar and 0.037 at 250 mbar (sigma_R 4.3 / 3.8 %
  against 1.8 / 2.4 % without); the spread is uncorrelated with the range energy, time, vertex position and
  orientation. No random number is drawn when off.

## TPCNoiseGenerator

Adds the electronic noise to the digitized event (`tpcPEvt`; the true hits per track, `trackPEvt`, stay
noise-free). For every channel of the geometry and every time cell in [`minSignalCell`, `maxSignalCell`]:

noise(cell) = offset + sum_{k=-K..K} noiseKernel[|k|] w(cell + k),

with w ~ N(0, 1) independent per channel and cell (white noise filtered by a symmetric FIR kernel of K + 1 taps)
and offset ~ N(0, `noiseOffsetSigma`) constant per channel and event. The total variance is
`noiseOffsetSigma`^2 + sum_k noiseKernel[|k|]^2.
```json
"TPCNoiseGenerator": {
  "noiseOffsetSigma": 2.95,
  "noiseKernel": [4.568, 2.427, 1.709, ...],
  "noiseScaleUVW": [1.06, 0.98, 0.99],
  "noiseCommonSigma": 0,
  "minSignalCell": 5,
  "maxSignalCell": 506
}
```
* `"noiseKernel"` - list of `float` [ADC], mandatory, kernel taps h[0], h[1], ..., h[K]
* `"noiseOffsetSigma"` - `float` [ADC], optional (default 0), per channel and event offset
* `"noiseScaleUVW"` - list of three `float`, optional (default 1, 1, 1), factors multiplying the noise of the U, V
  and W channels (all parts of the noise)
* `"noiseCommonSigma"` - `float` [ADC], optional (default 0), noise common to all channels of one direction and
  section (per cell, filtered with the same kernel)
* `"minSignalCell"`, `"maxSignalCell"` - `int`, optional (default 5, 506 as the pedestal settings of the GRAW
  source), time cells that get noise

HIgS 2022 data (4 Dec 2026), pedestal-subtracted cells far from any signal: Gaussian, sigma = 7.1 / 7.1 / 6.7 ADC
with offsets of 3.0 / 2.9 / 1.9 ADC at 130 / 190 / 250 mbar (run-dependent shaping: correlation 0.88 / 0.88 / 0.70
between neighbouring cells); the U channels are about 6 % noisier than V and W (noiseScaleUVW); the sections of a
strip number are independent (correlation < 0.01), so the merged projection sees sigma * sqrt(number of sections);
weak correlation between strips (about 0.05, not modelled). The kernel is the
frequency-domain square root of the measured autocovariance (without the offset). Each event gets noise in about
0.5 M cells: the output files of `EventFileExporter` grow to about 4.5 MB per event.

## Track3DBuilder

Configuration template:

```json
{
  "simRecoHitFilter": {
    "recoClusterType": "fraction",
    "recoClusterThreshold": 35.0,
    "recoClusterConstantFractionThreshold": 0.1,
    "recoClusterDeltaStrips": 2,
    "recoClusterDeltaTimeCells": 5
}
```

where:

* `"simRecoHitFilter"` - describes clustering method for creating true `RecHit2D` deposits per individual generator level `TrackSegment3D`:
  * `"recoClusterType"` - `string`, name of clustering method (`"none"`, `"threshold"`, `"fraction"`, `"island"`)
  * `"recoClusterThreshold"` - `float`, "seed" hit threshold in ADC units (same for all 2D projections)
  * `"recoClusterConstantFractionThreshold"` - `float`, "seed" hit fractional threshold [0..1] (wrt max. ADC value in each 2D projection)
  * `"recoClusterDeltaStrips"` - `int`, envelope size in strips around "seed" hit
  * `"recoClusterDeltaTimeCells"` - `int`, envelope size in time cells around "seed" hit

## TrackTruncator

Configuration template:

```json
{
  "IncludeElectronicsRange": true
}
```

where:

* `"IncludeElectronicsRange"` - `bool`, flag to select if electronics range should be used during track truncation

## TriggerSimulator

Configuration template:

```json
{
  "TriggerArrival": 0.1,
  "TriggerThreshold": {},
  "TriggerShapingRise": {},
  "TriggerShapingDecay": {},
  "TriggerJitter": {},
  "TriggerDebugThresholds": []
}
```

where:

* `"TriggerArrival"` - `double`, fraction of the electronics time range at which the self trigger arrives
* `"TriggerThreshold"` - `double`, optional (default 0 = off: the trigger time is the arrival of the first energy
  deposit in the active volume), threshold in MeV of a model of the data trigger (HIgS 2022: last-GEM signal,
  preamplifier, fast filter amplifier with 100 ns integration / 500 ns differentiation, discriminator; M. Fila, PhD
  thesis, sec. 2.5): the deposited energy, arriving at the readout plane at t = (z - z_first) / v_drift, is folded with
  the CR-RC shape exp(-t/`TriggerShapingDecay`) - exp(-t/`TriggerShapingRise`) normalised to a peak of 1 (a point deposit
  of E MeV gives a peak of E), and the trigger is its first crossing of the threshold. A track whose charge arrives over
  a long time (steep tracks) triggers later than one whose charge arrives at once (flat tracks), so it appears earlier in
  the time window, as in the data. Events that never cross the threshold are triggered at the maximum of the shaped
  signal and counted (printed at the end). Calibration on the HIgS 2022 data (steep minus flat first-arrival Z_DET,
  WarsawTPC_Claude/code/11_crosstalk.ipynb, 18 Dec 2026): 0.04 / 0.09 / 0.12 MeV at 130 / 190 / 250 mbar (compromise
  between up-going tracks, which need 0.06 / 0.13 / 0.14 MeV, and down-going ones, 0.02 / 0.06 / 0.10 MeV).
* `"TriggerShapingRise"`, `"TriggerShapingDecay"` - `double`, optional (100 and 500 ns), integration and differentiation
  time constants of the trigger shaping
* `"TriggerJitter"` - `double`, optional (default 0), Gaussian jitter of the trigger time in ns (only with the threshold)
* `"TriggerDebugThresholds"` - list of `double`, optional: for calibration, prints for every event the direction of the
  longest track and the crossing times of these thresholds (`TriggerSimulatorDebug` lines)


# Example configurations:

The module chain of a controller JSON file is run by any application with an MC event source, e.g. `makeMCTrackTree`
(see [Analysis/README.md](../../Analysis/README.md)): give an application config with `input.fromGenerator = true`, such
as [config_GUI_MC.json](../../GUI/config/config_GUI_MC.json), the controller file with `--input.controllerConfigPath`
and the number of events with `--input.readNEvents`. Besides its own output (the MC track tree), the chain writes the
ROOT file of [EventFileExporter](#eventfileexporter), when that module is in the `ModuleSequence`.

The generator alone (no simulation, digitization or reconstruction) can be checked with
[EventGenerator_example](../examples/EventGenerator_example.cpp): it uses the `ModuleConfiguration.Generator.EventGenerator`
block of a controller file and plots the generator-level kinematics to `plots.pdf`, e.g.
```Shell
cd resources
../bin/examples/EventGenerator_example --input.controllerConfigPath=../config/montecarlo_O16_E1E2.json --input.readNEvents=10000
```

## Single $\alpha$ 
[montecarlo_1prong_gun.json](../config/montecarlo_1prong_gun.json) - mono-energetic alpha-particles of 3 MeV are emitted along X_DET axis from a fixed point in the center of TPC's active volume and
stopped in CO<sub>2</sub> gas kept at 190 mbar pressure.
The ROOT output file can be analyzed with [DrawBragg_example](../examples/DrawBragg_example.cpp) program, which creates a PDF file (`"bragg.pdf"`)
with dE/dx plots per event (first 10 events in this case) as well as several summary plots from entire sample (10k events in this case):
```Shell
cd resources
../bin/makeMCTrackTree ../config/config_GUI_MC.json --input.controllerConfigPath=../config/montecarlo_1prong_gun.json --input.readNEvents=10000
../bin/examples/DrawBragg_example --input.dataFile=SimEvent_Track3D_SingleAlpha_MC.root --input.readNEvents=10
```

## $\alpha$+<sup>12</sup>C prong gun
[montecarlo_2prong_gun.json](../config/montecarlo_2prong_gun.json) - 
two prong events with alpha-particle and <sup>12</sup>C nucleus generated 
with:
* energy draw from Gaussian distribution with mean of 10 MeV and sigma of 3 MeV
* vertex position uniformly distributed along X_DET axis in the range [-100, 100] mm
* vertex position uniformly distributed in XY_DET plane with a flat radius of 5 mm with additional Gauss tail with sigma of 1 mm
* polar angle distribution of the <sup>12</sup>C nucleus following a mixed E1+E2 distribution
* direction isotropic in both angles


```Shell
cd resources
../bin/makeMCTrackTree ../config/config_GUI_MC.json --input.controllerConfigPath=../config/montecarlo_2prong_gun.json --input.readNEvents=1000
```
This configuration has no `EventFileExporter`: the events are used in memory, and only the MC track tree is written.

## <sup>16</sup>O photodisintegration reaction
[montecarlo_O16_E1E2.json](../config/montecarlo_O16_E1E2.json) - the photodisintegration reactions of <sup>16</sup>O are induced by mono-energetic gamma photons of 11 MeV in the LAB reference frame.
In the centre-of-mass reference frame the reaction products follow a mixed E1+E2 polar angle distribution and uniform azimuthal angle distribution.
The vertices are generated uniformly along X_DET coordinate in the range [-100, 100] mm along nominal beam axis.
The resulting pseudo-reconstructed `Track3D` collections can be visualized in 3D by [PlotEvents_example](../examples/PlotEvents_example.cpp) program,
which creates, both, a PDF file and a ROOT C-macro (`"Generated_wirePlotTrack3D.[*]"`).
The visualisation accounts for apparent track shift along Z_DET coordinate due to simulated self-triggering mode of the DAQ electronics.
```Shell
cd resources
../bin/makeMCTrackTree ../config/config_GUI_MC.json --input.readNEvents=1000
../bin/examples/PlotEvents_example \
       --input.geometryFile=geometry_ELITPC_190mbar_3332Vdrift_25MHz.dat \
       --input.dataFile=SimEvent_Track3D_TwoProngE1E2_MC.root
root -l -x Generated_wirePlotTrack3D.C
```

## <sup>16</sup>O photodisintegration reaction (transient mode)
[config_GUI_MC.json](../../GUI/config/config_GUI_MC.json) - example [ConfigManager](../../Utilities/README.md)
JSON file for `tpcGUI`/`tpcReco` raw data processors that internally refers to [montecarlo_O16_E1E2.json](../config/montecarlo_O16_E1E2.json)
from the previous example and allows one to generate random events on-the-fly
in memory without the need of creating a large ROOT file with `PEventTPC` digitized raw data beforehand.
```Shell
cd resources
../bin/tpcGUI ../config/config_GUI_MC.json
```

