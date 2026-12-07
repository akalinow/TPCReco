// tpcNoiseEstimator: electronic noise of a run, measured in the pedestal-subtracted GRAW data away from the tracks.
//
// Input: a run data-set JSON (Analysis/python/HIgS_<year>_runs/<run>.json, written by makeRunList.py) given with
// --noiseEstimator.noiseRunFile, or input.dataFile and input.geometryFile (chunk 0 of the run).
// Events: noiseEvents entries drawn at random (noiseSeed) from all entries of the run; the following chunks are found
// next to the input files (noiseAllChunks). Data paths of the run JSON can be remapped with noisePathMap.
// Per event, a strip number (direction and
// number, all sections) is "hot" if one of its cells is above noiseThreshold; the channels of the strip numbers
// within +-noiseMaskStrips of a hot one are excluded, the others ("quiet" channels, whole signal window) are used:
//  - amplitude distribution, sigma (all, per direction U/V/W, per channel), mean, skewness, excess kurtosis,
//  - mean of the signal window per channel and event (per-channel offset),
//  - pedestal per channel: the baseline subtracted by the reconstruction, measured in the pedestal cells ("pedestal",
//    all events), and the full-frame raw baseline = mean of the raw ADC over the signal window ("pedestalFrame",
//    events in which the channel is quiet),
//  - time autocovariance up to noiseMaxLag cells,
//  - correlation between strips (same direction and section, same cell) and between the sections of one strip
//    number; sigma of the section sum (as seen by the merged 2D projections),
//  - sigma per event (stability).
// Noise model for the MC module TPCNoiseGenerator (MonteCarlo/Modules/README.md):
//  - noiseOffsetSigma^2 = mean autocovariance at lags [noiseOffsetLagMin, noiseOffsetLagMax] (event-constant part),
//  - short part s(L) = acov(L) - offset^2 for L <= noiseShortLags (cosine taper over the last 10 lags), kernel h =
//    symmetric square root of s in the frequency domain (noiseKernelTaps + 1 taps),
//  - noiseScaleUVW = sigma per direction / sigma of all quiet channels.
// Output (in noiseOutputDir): Noise_<run>.json (all distributions), NoiseReport_<run>.ipynb (report notebook, executed
// with jupyter nbconvert if noiseExecuteReport), and, if noiseUpdateRunFile, the "noise" block of the run JSON
// (summary and the TPCNoiseGenerator configuration; other keys unchanged).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <numeric>
#include <set>
#include <random>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/property_tree/ptree.hpp>
#include <nlohmann/json.hpp>

#include "TPCReco/ConfigManager.h"
#include "TPCReco/EventSourceFactory.h"
#include "TPCReco/EventSourceGRAW.h"
#include "TPCReco/GrawChunkPath.h"
#include "TPCReco/GeometryTPC.h"
#include "TPCReco/PEventTPC.h"
#include "TPCReco/ResourcePath.h"
#include "TPCReco/colorText.h"

namespace fs = boost::filesystem;
using json = nlohmann::ordered_json;

namespace {

struct Channel { int dir, section, strip; };

double round_to(double x, int digits) {
  const double f = std::pow(10.0, digits);
  return std::round(x * f) / f;
}

std::vector<double> rounded(const std::vector<double> &v, int digits) {
  std::vector<double> out;
  for(double x : v) out.push_back(round_to(x, digits));
  return out;
}

std::string nowString() {
  const std::time_t t = std::time(nullptr);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", std::localtime(&t));
  return buf;
}

std::vector<std::string> splitList(const std::string &s) {
  std::vector<std::string> out;
  std::stringstream ss(s);
  std::string item;
  while(std::getline(ss, item, ',')) if(!item.empty()) out.push_back(item);
  return out;
}

// report notebook: reads Noise_<run>.json, plots the distributions
json makeNotebook(const std::string &detailsFile, const std::string &title) {
  auto lines = [](const std::string &text) {
    json src = json::array();
    std::stringstream ss(text);
    std::string line;
    std::vector<std::string> all;
    while(std::getline(ss, line)) all.push_back(line);
    for(size_t i = 0; i < all.size(); i++) src.push_back(all[i] + (i + 1 < all.size() ? "\n" : ""));
    return src;
  };
  auto md = [&](const std::string &text) {
    return json{{"cell_type", "markdown"}, {"metadata", json::object()}, {"source", lines(text)}};
  };
  auto code = [&](const std::string &text) {
    return json{{"cell_type", "code"}, {"execution_count", nullptr}, {"metadata", json::object()},
                {"outputs", json::array()}, {"source", lines(text)}};
  };
  json cells = json::array();
  cells.push_back(md("# Noise report: " + title + "\n\n"
    "Written by `tpcNoiseEstimator` (TPCReco). Pedestal-subtracted cells of the signal window of the channels with no\n"
    "signal nearby: per event, a strip number is hot if one of its cells (any section) is above the threshold; the\n"
    "channels of the strip numbers within ±`maskStrips` of a hot one are not used. The noise model is the configuration\n"
    "of the MC module `TPCNoiseGenerator` (an offset per channel and event plus white Gaussian noise filtered with a\n"
    "symmetric FIR kernel, scaled per direction)."));
  cells.push_back(code(
    "import json, numpy as np, matplotlib.pyplot as plt\n"
    "%matplotlib inline\n"
    "plt.rcParams['figure.dpi'] = 100\n"
    "D = json.load(open(" + json(detailsFile).dump() + "))\n"
    "S = D['summary']; M = S['TPCNoiseGenerator']\n"
    "DIRS = ['U', 'V', 'W']; COL = dict(U='tab:blue', V='tab:orange', W='tab:green')"));
  cells.push_back(md("## Summary"));
  cells.push_back(code(
    "rows = [('run', S.get('runId', '')), ('data file', S['dataFile']), ('events used', S['nEvents']),\n"
    "        ('chunks, entries in the run', f\"{S.get('nChunks', 1)}, {S.get('nEntriesRun', '-')}\"), ('selection', S.get('selection', 'first events')),\n"
    "        ('quiet channels per event', S['quietChannelsPerEvent']), ('threshold [ADC], mask [strips]', f\"{S['threshold']}, ±{S['maskStrips']}\"),\n"
    "        ('σ [ADC]', S['sigma']), ('σ U / V / W [ADC]', ' / '.join(f'{x:.2f}' for x in S['sigmaUVW'])),\n"
    "        ('mean [ADC]', S['mean']), ('skewness, excess kurtosis', f\"{S['skewness']:.3f}, {S['excessKurtosis']:.3f}\"),\n"
    "        ('offset σ: plateau of the autocovariance / window mean [ADC]', f\"{M['noiseOffsetSigma']:.2f} / {S['windowMeanSigma']:.2f}\"),\n"
    "        ('autocorrelation at 1 / 2 / 3 / 5 / 10 cells', ' / '.join(f'{S[\"acf\"][i]:.3f}' for i in (1, 2, 3, 5, 10))),\n"
    "        ('strip correlation at 1 / 2 / 5 strips', ' / '.join(f\"{S['stripCorrelation'][k]:.3f}\" for k in ('1', '2', '5'))),\n"
    "        ('max. |correlation| between sections', S['sectionCorrelationMax']),\n"
    "        ('noiseScaleUVW', M['noiseScaleUVW'])]\n"
    "w = max(len(r[0]) for r in rows)\n"
    "for k, v in rows: print(f'{k:<{w}}  {v}')"));
  cells.push_back(md("## Amplitude\n\nCharge per cell of the quiet channels (the threshold cuts the positive side by construction).\n"
                     "Dotted: Gaussian with the measured mean and σ."));
  cells.push_back(code(
    "A = D['amplitude']; e = np.array(A['edges']); c = 0.5 * (e[1:] + e[:-1])\n"
    "fig, ax = plt.subplots(1, 2, figsize=(14, 4.5))\n"
    "for a, log in zip(ax, (False, True)):\n"
    "    for d in DIRS:\n"
    "        h = np.array(A[d]); h = h / h.sum()\n"
    "        a.step(c, h, where='mid', color=COL[d], label=f\"{d}: σ = {S['sigmaUVW'][DIRS.index(d)]:.2f} ADC\")\n"
    "        s = S['sigmaUVW'][DIRS.index(d)]\n"
    "        a.plot(c, np.exp(-0.5 * ((c - S['mean']) / s) ** 2) / (s * np.sqrt(2 * np.pi)), ':', color=COL[d], lw=1)\n"
    "    a.set_xlabel('charge per cell [ADC]'); a.legend(fontsize=8)\n"
    "    if log: a.set_yscale('log'); a.set_ylim(1e-8, 0.1)\n"
    "    else: a.set_xlim(-40, 40)\n"
    "plt.show()"));
  cells.push_back(md("## Time correlation\n\nAutocorrelation of the quiet channels (points) and of the `TPCNoiseGenerator` model\n"
                     "(line). The plateau at large lags is the per-channel offset of the event."));
  cells.push_back(code(
    "acf = np.array(D['acf']); mod = np.array(D['acfModel']); L = np.arange(len(acf))\n"
    "fig, ax = plt.subplots(1, 2, figsize=(14, 4.5))\n"
    "ax[0].plot(L[:61], acf[:61], 'ko', ms=3, label='data'); ax[0].plot(L[:len(mod)][:61], mod[:61], 'r-', label='model')\n"
    "ax[0].axhline(0, color='gray', lw=0.5); ax[0].set_xlabel('lag [cells]'); ax[0].set_ylabel('autocorrelation'); ax[0].legend()\n"
    "ax[1].plot(L[1:], acf[1:], 'k-', label='data'); ax[1].plot(L[1:len(mod)], mod[1:], 'r--', label='model')\n"
    "ax[1].set_xscale('log'); ax[1].axhline(0, color='gray', lw=0.5); ax[1].set_xlabel('lag [cells]'); ax[1].legend()\n"
    "plt.show()\n"
    "k = np.array(M['noiseKernel'])\n"
    "plt.figure(figsize=(7, 3)); plt.plot(np.arange(-len(k) + 1, len(k)), np.concatenate([k[::-1], k[1:]]), 'o-', ms=3)\n"
    "plt.xlabel('tap [cells]'); plt.ylabel('kernel [ADC]'); plt.title('TPCNoiseGenerator kernel'); plt.axhline(0, color='gray', lw=0.5); plt.show()"));
  cells.push_back(md("## Channels\n\nσ per channel against the strip number, per direction and section, and its distribution."));
  cells.push_back(code(
    "C = D['channels']\n"
    "fig, ax = plt.subplots(1, 4, figsize=(17, 4))\n"
    "for i, d in enumerate(DIRS):\n"
    "    for sec in sorted(set(x['section'] for x in C if x['dir'] == i)):\n"
    "        xs = [x for x in C if x['dir'] == i and x['section'] == sec and x['n'] > 0]\n"
    "        ax[i].plot([x['strip'] for x in xs], [x['sigma'] for x in xs], '.', ms=3, label=f'section {sec}')\n"
    "    ax[i].set_title(d); ax[i].set_xlabel('strip'); ax[i].set_ylabel('σ [ADC]'); ax[i].legend(fontsize=7)\n"
    "sig = np.array([x['sigma'] for x in C if x['n'] > 0])\n"
    "ax[3].hist(sig, bins=60, histtype='step', color='k'); ax[3].set_xlabel('σ per channel [ADC]')\n"
    "ax[3].set_title(f'median {np.median(sig):.2f}, 5–95 %: {np.percentile(sig, 5):.2f}–{np.percentile(sig, 95):.2f}')\n"
    "plt.tight_layout(); plt.show()"));
  cells.push_back(md("## Per-channel offset\n\nMean of the signal window per channel and event."));
  cells.push_back(code(
    "O = D['offset']; e = np.array(O['edges']); h = np.array(O['counts'])\n"
    "plt.figure(figsize=(7, 4)); plt.step(0.5 * (e[1:] + e[:-1]), h / h.sum(), where='mid', color='k')\n"
    "plt.yscale('log'); plt.xlabel('window mean [ADC]')\n"
    "plt.title(f\"σ = {S['windowMeanSigma']:.2f} ADC (model offset {M['noiseOffsetSigma']:.2f})\"); plt.show()"));
  cells.push_back(md("## Correlation between channels\n\nBetween strips of the same direction and section (same cell), and\n"
                     "between the sections of one strip number; σ of the section sum (merged 2D projections) compared with\n"
                     "independent sections."));
  cells.push_back(code(
    "sc = S['stripCorrelation']\n"
    "plt.figure(figsize=(6, 3.5)); plt.plot([int(k) for k in sc], list(sc.values()), 'ko-'); plt.xscale('log')\n"
    "plt.axhline(0, color='gray', lw=0.5); plt.xlabel('strip distance'); plt.ylabel('correlation'); plt.show()\n"
    "for x in D['sections']['pairs']:\n"
    "    print(f\"{DIRS[x['dir']]} sections {x['sections'][0]}-{x['sections'][1]}: correlation {x['correlation']:+.4f}\")\n"
    "for x in D['sections']['sums']:\n"
    "    print(f\"{DIRS[x['dir']]}, {x['nSections']} section(s): σ of the sum {x['sigma']:.2f} ADC, independent {x['sigmaIndependent']:.2f}\")"));
  cells.push_back(md("## Stability\n\nσ of the quiet channels per event, against the entry in the run (chunks in sequence)."));
  cells.push_back(code(
    "E = np.array(D['eventSigma']); X = np.array(D.get('eventEntry', np.arange(len(E))))\n"
    "plt.figure(figsize=(10, 3.5)); plt.plot(X, E, 'k.', ms=3); plt.xlabel('entry in the run'); plt.ylabel('σ [ADC]')\n"
    "plt.title(f'mean {E.mean():.3f}, RMS {E.std():.3f} ADC'); plt.show()"));
  cells.push_back(md("## TPCNoiseGenerator configuration\n\nAlso stored in the `noise` block of the run JSON."));
  cells.push_back(code("print(json.dumps({'TPCNoiseGenerator': M}, indent=1))"));
  json nb;
  nb["cells"] = cells;
  nb["metadata"] = {{"kernelspec", {{"display_name", "Python 3"}, {"language", "python"}, {"name", "python3"}}},
                    {"language_info", {{"name", "python"}}}};
  nb["nbformat"] = 4;
  nb["nbformat_minor"] = 5;
  return nb;
}

} // namespace

int main(int argc, char **argv) {
  ConfigManager cm;
  boost::property_tree::ptree config = cm.getConfig(argc, argv);

  const std::string runFile = config.get<std::string>("noiseEstimator.noiseRunFile", "");
  const int nEventsMax = config.get<int>("noiseEstimator.noiseEvents");
  const double threshold = config.get<double>("noiseEstimator.noiseThreshold");
  const int maskStrips = config.get<int>("noiseEstimator.noiseMaskStrips");
  const int maxLag = config.get<int>("noiseEstimator.noiseMaxLag");
  const int shortLags = config.get<int>("noiseEstimator.noiseShortLags");
  const int offsetLagMin = config.get<int>("noiseEstimator.noiseOffsetLagMin");
  const int offsetLagMax = config.get<int>("noiseEstimator.noiseOffsetLagMax");
  const int kernelTaps = config.get<int>("noiseEstimator.noiseKernelTaps");
  const std::string outputDir = config.get<std::string>("noiseEstimator.noiseOutputDir");
  const bool updateRunFile = config.get<bool>("noiseEstimator.noiseUpdateRunFile");
  const bool executeReport = config.get<bool>("noiseEstimator.noiseExecuteReport");
  const bool allChunks = config.get<bool>("noiseEstimator.noiseAllChunks");
  const unsigned int seed = config.get<unsigned int>("noiseEstimator.noiseSeed");
  // prefix replacements for the data files of the run JSON ("old=new,old2=new2"), e.g. on another host
  std::vector<std::pair<std::string, std::string>> pathMap;
  for(const auto &m : splitList(config.get<std::string>("noiseEstimator.noisePathMap", ""))) {
    const auto eq = m.find('=');
    if(eq == std::string::npos || eq == 0) { std::cerr << KRED << "tpcNoiseEstimator: " << RST << "bad noisePathMap entry " << m << std::endl; return 1; }
    pathMap.emplace_back(m.substr(0, eq), m.substr(eq + 1));
  }
  auto mapPath = [&pathMap](std::string p) {
    for(const auto &m : pathMap)
      if(p.compare(0, m.first.size(), m.first) == 0) return m.second + p.substr(m.first.size());
    return p;
  };
  if(offsetLagMax > maxLag || offsetLagMin > offsetLagMax || shortLags < 11 || shortLags > maxLag || kernelTaps < 1) {
    std::cerr << KRED << "tpcNoiseEstimator: " << RST << "invalid lag settings (need 11 <= noiseShortLags <= noiseMaxLag, "
              << "noiseOffsetLagMin <= noiseOffsetLagMax <= noiseMaxLag)" << std::endl;
    return 1;
  }

  // run data set: input files, geometry (a resources file or a path relative to the data set), run id
  json runJson;
  std::string runId;
  if(!runFile.empty()) {
    std::ifstream in(runFile);
    if(!in) { std::cerr << KRED << "tpcNoiseEstimator: cannot read " << RST << runFile << std::endl; return 1; }
    runJson = json::parse(in);
    const fs::path baseDir = fs::absolute(runFile).parent_path();
    auto relativeTo = [&baseDir](const std::string &p) {
      return p.empty() || fs::path(p).is_absolute() ? p : (baseDir / p).string();
    };
    std::string files;
    for(const auto &f : splitList(runJson["input"].value("dataFile", ""))) files += (files.empty() ? "" : ",") + mapPath(relativeTo(f));
    std::string geometry = runJson["input"].value("geometryFile", "");
    if(geometry.empty()) {
      std::cerr << KRED << "tpcNoiseEstimator: " << RST << "no geometry file in " << runFile
                << " (no geometry for this working point)" << std::endl;
      return 1;
    }
    std::string resolved = ResourcePath::resolve(geometry);
    if(!fs::exists(resolved)) resolved = relativeTo(geometry);
    config.put("input.dataFile", files);
    config.put("input.geometryFile", resolved);
    if(runJson.contains("run")) runId = runJson["run"].value("run_id", "");
  }
  if(runId.empty()) runId = fs::path(runFile.empty() ? splitList(config.get<std::string>("input.dataFile", "x")).front() : runFile).stem().string();
  std::string runTag = runId;
  std::replace(runTag.begin(), runTag.end(), ':', '-');
  const auto dataFiles = splitList(config.get<std::string>("input.dataFile", ""));
  if(dataFiles.empty()) { std::cerr << KRED << "tpcNoiseEstimator: no input files" << RST << std::endl; return 1; }
  config.put("input.singleAsadGrawFile", dataFiles.size() > 1);
  config.put("input.readNEvents", -1);
  config.put("input.fromGenerator", false);

  auto source = EventSourceFactory::makeEventSourceObject(config);
  auto geometry = source->getGeometry();
  const int minCell = std::max(2, config.get<int>("pedestal.minSignalCell"));
  const int maxCell = std::min(std::min(509, geometry->GetAgetNtimecells() - 1), config.get<int>("pedestal.maxSignalCell"));
  const int nCells = maxCell - minCell + 1;
  if(nCells <= maxLag) { std::cerr << KRED << "tpcNoiseEstimator: signal window shorter than noiseMaxLag" << RST << std::endl; return 1; }

  // channels of the geometry
  std::vector<Channel> channels;
  std::map<std::tuple<int, int, int>, int> channelIndex;
  int maxStrip = 0;
  for(int dir = 0; dir < 3; dir++)
    for(int section : geometry->GetDirSectionIndexList(dir))
      for(int num = geometry->GetDirMinStrip(dir, section); num <= geometry->GetDirMaxStrip(dir, section); num++) {
        if(!geometry->GetStripByDir(dir, section, num)) continue;
        channelIndex[{dir, section, num}] = channels.size();
        channels.push_back({dir, section, num});
        maxStrip = std::max(maxStrip, num);
      }
  const int nCh = channels.size();

  // pedestal per channel and event (EventSourceGRAW: mean of the pedestal cells, FPN subtracted) + mean FPN level
  // of the AGET in the same cells = the absolute baseline that the reconstruction subtracts
  auto grawSource = std::dynamic_pointer_cast<EventSourceGRAW>(source);
  const int minPedCell = config.get<int>("pedestal.minPedestalCell"), maxPedCell = config.get<int>("pedestal.maxPedestalCell");
  struct ElecChannel { int cobo, asad, aget, chan, bin, index; };
  std::vector<ElecChannel> elecChannels;
  for(int cobo = 0; cobo < geometry->GetCoboNboards(); cobo++)
    for(int asad = 0; asad < geometry->GetAsadNboards(cobo); asad++)
      for(int aget = 0; aget < geometry->GetAgetNchips(); aget++)
        for(int chan = 0; chan < geometry->GetAgetNchannels(); chan++) {
          auto strip = geometry->GetStripByAget(cobo, asad, aget, chan);
          if(!strip) continue;
          auto it = channelIndex.find({strip->Dir(), strip->Section(), strip->Num()});
          if(it != channelIndex.end()) elecChannels.push_back({cobo, asad, aget, chan, geometry->Asad_normal2normal(aget, chan) + 1, it->second});
        }
  std::vector<double> pedS1(nCh, 0), pedS2(nCh, 0), pedN(nCh, 0);
  std::vector<double> frameS1(nCh, 0), frameS2(nCh, 0), frameN(nCh, 0), winMean(nCh, 0);   // full-frame raw baseline (quiet channels)
  // channels of each strip number (sections), per direction
  std::vector<std::vector<std::vector<int>>> stripChannels(3, std::vector<std::vector<int>>(maxStrip + 1));
  for(int i = 0; i < nCh; i++) stripChannels[channels[i].dir][channels[i].strip].push_back(i);

  // accumulators
  const double ampLo = -150.5, ampHi = 150.5; const int ampN = 301;
  const double offLo = -20, offHi = 20; const int offN = 160;
  std::vector<std::vector<double>> ampHist(3, std::vector<double>(ampN, 0));
  std::vector<double> offHist(offN, 0);
  std::vector<double> acov(maxLag + 1, 0), acovN(maxLag + 1, 0);
  double s1 = 0, s2 = 0, s3 = 0, s4 = 0, nAll = 0;
  std::vector<double> dirS2(3, 0), dirN(3, 0);
  std::vector<double> chS2(nCh, 0), chN(nCh, 0);
  double winMeanS2 = 0, winMeanN = 0;
  const std::vector<int> stripLags{1, 2, 3, 5, 10, 20, 40};
  std::vector<double> scXY(stripLags.size(), 0), scXX(stripLags.size(), 0), scYY(stripLags.size(), 0);
  std::map<std::tuple<int, int, int>, std::vector<double>> secPair;   // (dir, sec a, sec b) -> xy, xx, yy, n
  std::map<std::pair<int, int>, std::vector<double>> secSum;          // (dir, multiplicity) -> sum v^2, n
  std::vector<double> eventSigma;
  double quietChannels = 0;

  std::vector<double> q(static_cast<size_t>(nCh) * nCells);
  std::vector<char> present(nCh), quiet(nCh);
  // event selection: the chunks of the run (chunk 0 = the files of the run JSON, the following chunks found next to
  // them, all streams complete), the file entries of each chunk, and noiseEvents entries drawn at random (fixed seed)
  // from all entries of the run, processed chunk by chunk in entry order
  std::vector<std::string> chunkFiles{config.get<std::string>("input.dataFile")};
  for(int k = 1; allChunks; k++) {
    std::string files;
    for(const auto &f : dataFiles) {
      const std::string next = findGrawChunkPath(f, k);
      if(next.empty()) { files.clear(); break; }
      files += (files.empty() ? "" : ",") + next;
    }
    if(files.empty()) break;
    chunkFiles.push_back(files);
  }
  std::vector<long> chunkEntries;
  for(size_t c = 0; c < chunkFiles.size(); c++) {
    if(c > 0) source->loadDataFile(chunkFiles[c]);
    chunkEntries.push_back(source->numberOfEvents());
  }
  const long nAvailable = std::accumulate(chunkEntries.begin(), chunkEntries.end(), 0L);
  std::vector<long> selected(nAvailable);
  std::iota(selected.begin(), selected.end(), 0L);
  if(nEventsMax > 0 && nEventsMax < nAvailable) {
    std::mt19937_64 rng(seed);
    std::shuffle(selected.begin(), selected.end(), rng);
    selected.resize(nEventsMax);
    std::sort(selected.begin(), selected.end());
  }
  const long nEvents = selected.size();
  std::cout << KBLU << "tpcNoiseEstimator: " << RST << "run " << runId << ", " << nEvents << " of " << nAvailable
            << " entries in " << chunkFiles.size() << " chunk(s), " << nCh << " channels, cells " << minCell << "-" << maxCell << std::endl;
  const auto t0 = std::chrono::steady_clock::now();
  long nUsed = 0;
  int loadedChunk = static_cast<int>(chunkFiles.size()) - 1;
  std::vector<int> eventChunk; std::vector<long> eventEntry, eventId;
  std::set<std::pair<int, long>> seenEvents;
  for(long iSel = 0; iSel < nEvents; iSel++) {
    long entry = selected[iSel]; int chunk = 0;
    while(entry >= chunkEntries[chunk]) entry -= chunkEntries[chunk++];
    if(chunk != loadedChunk) { source->loadDataFile(chunkFiles[chunk]); loadedChunk = chunk; }
    source->loadFileEntry(entry);
    auto pEvent = source->getCurrentPEvent();
    if(!pEvent) continue;
    const long evId = pEvent->GetEventInfo().GetEventId();
    if(!seenEvents.insert({chunk, evId}).second) continue;   // the same event from a neighbouring entry
    std::fill(q.begin(), q.end(), 0.0);
    std::fill(present.begin(), present.end(), 0);
    std::vector<std::vector<char>> hot(3, std::vector<char>(maxStrip + 1, 0));
    for(const auto &item : pEvent->GetChargeMap()) {
      int dir, section, strip, cell;
      std::tie(dir, section, strip, cell) = item.first;
      if(cell < minCell || cell > maxCell) continue;
      auto it = channelIndex.find({dir, section, strip});
      if(it == channelIndex.end()) continue;
      q[static_cast<size_t>(it->second) * nCells + cell - minCell] = item.second;
      present[it->second] = 1;
      if(item.second > threshold) hot[dir][strip] = 1;
    }
    for(int i = 0; i < nCh; i++) {
      const auto &c = channels[i];
      bool isQuiet = present[i];
      for(int s = std::max(0, c.strip - maskStrips); isQuiet && s <= std::min(maxStrip, c.strip + maskStrips); s++)
        if(hot[c.dir][s]) isQuiet = false;
      quiet[i] = isQuiet;
    }
    double evS2 = 0, evN = 0;
    for(int i = 0; i < nCh; i++) {
      if(!quiet[i]) continue;
      quietChannels++;
      const double *x = &q[static_cast<size_t>(i) * nCells];
      double sum = 0, sum2 = 0;
      for(int k = 0; k < nCells; k++) {
        const double v = x[k], v2 = v * v;
        sum += v; sum2 += v2; s3 += v2 * v; s4 += v2 * v2;
        const int b = static_cast<int>(std::floor(v - ampLo));
        if(b >= 0 && b < ampN) ampHist[channels[i].dir][b]++;
      }
      s1 += sum; s2 += sum2; nAll += nCells;
      dirS2[channels[i].dir] += sum2; dirN[channels[i].dir] += nCells;
      chS2[i] += sum2; chN[i] += nCells;
      evS2 += sum2; evN += nCells;
      const double m = sum / nCells;
      winMean[i] = m;
      winMeanS2 += m * m; winMeanN++;
      const int ob = static_cast<int>(std::floor((m - offLo) / (offHi - offLo) * offN));
      if(ob >= 0 && ob < offN) offHist[ob]++;
      for(int L = 0; L <= maxLag; L++) {
        double a = 0;
        for(int k = 0; k + L < nCells; k++) a += x[k] * x[k + L];
        acov[L] += a; acovN[L] += nCells - L;
      }
      // strips of the same direction and section
      for(size_t j = 0; j < stripLags.size(); j++) {
        auto it = channelIndex.find({channels[i].dir, channels[i].section, channels[i].strip + stripLags[j]});
        if(it == channelIndex.end() || !quiet[it->second]) continue;
        const double *y = &q[static_cast<size_t>(it->second) * nCells];
        for(int k = 0; k < nCells; k++) { scXY[j] += x[k] * y[k]; scXX[j] += x[k] * x[k]; scYY[j] += y[k] * y[k]; }
      }
    }
    // sections of one strip number (hot is per strip number: all its channels are quiet or none)
    for(int dir = 0; dir < 3; dir++)
      for(int strip = 0; strip <= maxStrip; strip++) {
        const auto &chs = stripChannels[dir][strip];
        if(chs.empty()) continue;
        bool ok = true;
        for(int i : chs) ok = ok && quiet[i];
        if(!ok) continue;
        for(size_t a = 0; a < chs.size(); a++)
          for(size_t b = a + 1; b < chs.size(); b++) {
            auto &acc = secPair[{dir, channels[chs[a]].section, channels[chs[b]].section}];
            acc.resize(4, 0.0);
            const double *x = &q[static_cast<size_t>(chs[a]) * nCells], *y = &q[static_cast<size_t>(chs[b]) * nCells];
            for(int k = 0; k < nCells; k++) { acc[0] += x[k] * y[k]; acc[1] += x[k] * x[k]; acc[2] += y[k] * y[k]; }
            acc[3] += nCells;
          }
        auto &acc = secSum[{dir, static_cast<int>(chs.size())}];
        acc.resize(2, 0.0);
        for(int k = 0; k < nCells; k++) {
          double v = 0;
          for(int i : chs) v += q[static_cast<size_t>(i) * nCells + k];
          acc[0] += v * v;
        }
        acc[1] += nCells;
      }
    if(evN > 0) {
      eventSigma.push_back(std::sqrt(evS2 / evN));
      eventChunk.push_back(chunk); eventEntry.push_back(selected[iSel]); eventId.push_back(evId);
    }
    nUsed++;
    if(grawSource) {
      std::map<std::pair<int, int>, std::shared_ptr<TProfile>> profiles;
      std::map<std::tuple<int, int, int>, double> fpn;
      for(const auto &e : elecChannels) {
        auto &prof = profiles[{e.cobo, e.asad}];
        if(!prof) prof = grawSource->getPedestalProfilePerAsad(e.cobo, e.asad);
        if(!prof || prof->GetBinEntries(e.bin) <= 0) continue;
        auto f = fpn.find({e.cobo, e.asad, e.aget});
        if(f == fpn.end()) {
          double level = 0;
          if(auto h = grawSource->getFpnProfilePerAget(e.cobo, e.asad, e.aget))
            level = h->Integral() / std::max(1, maxPedCell - minPedCell + 1);
          f = fpn.emplace(std::make_tuple(e.cobo, e.asad, e.aget), level).first;
        }
        const double ped = prof->GetBinContent(e.bin) + f->second;
        pedS1[e.index] += ped; pedS2[e.index] += ped * ped; pedN[e.index] += 1;
        if(quiet[e.index]) {   // raw = pedestal-subtracted value + correction of the cell, averaged over the signal window
          double corr = 0;
          for(int cell = minCell; cell <= maxCell; cell++) corr += grawSource->getPedestalCorrection(e.cobo, e.asad, e.aget, e.chan, cell);
          const double frame = winMean[e.index] + corr / nCells;
          frameS1[e.index] += frame; frameS2[e.index] += frame * frame; frameN[e.index] += 1;
        }
      }
    }
    if(nUsed % 200 == 0) std::cout << KBLU << "tpcNoiseEstimator: " << RST << nUsed << " events" << std::endl;
  }
  if(nAll <= 0) { std::cerr << KRED << "tpcNoiseEstimator: no quiet channels found" << RST << std::endl; return 1; }
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

  // moments and correlations
  const double mean = s1 / nAll, var = s2 / nAll - mean * mean, sigma = std::sqrt(var);
  const double m3 = s3 / nAll - 3 * mean * s2 / nAll + 2 * mean * mean * mean;
  const double m4 = s4 / nAll - 4 * mean * s3 / nAll + 6 * mean * mean * s2 / nAll - 3 * std::pow(mean, 4);
  std::vector<double> sigmaUVW(3), scaleUVW(3);
  for(int d = 0; d < 3; d++) {
    sigmaUVW[d] = dirN[d] > 0 ? std::sqrt(dirS2[d] / dirN[d]) : 0;
    scaleUVW[d] = sigmaUVW[d] / std::sqrt(s2 / nAll);
  }
  std::vector<double> ac(maxLag + 1), acf(maxLag + 1);
  for(int L = 0; L <= maxLag; L++) ac[L] = acov[L] / acovN[L];
  for(int L = 0; L <= maxLag; L++) acf[L] = ac[L] / ac[0];

  // noise model: offset (plateau) + kernel (square root of the short part of the autocovariance)
  double plateau = 0;
  for(int L = offsetLagMin; L <= offsetLagMax; L++) plateau += ac[L];
  plateau /= (offsetLagMax - offsetLagMin + 1);
  const double offsetSigma = std::sqrt(std::max(plateau, 0.0));
  std::vector<double> s(shortLags + 1);
  for(int L = 0; L <= shortLags; L++) {
    const double taper = L > shortLags - 10 ? 0.5 * (1 + std::cos(M_PI * (L - (shortLags - 10)) / 10.0)) : 1.0;
    s[L] = (ac[L] - plateau) * taper;
  }
  const int NF = 4096;
  std::vector<double> amp(NF / 2 + 1);
  for(int f = 0; f <= NF / 2; f++) {
    double p = s[0];
    for(int L = 1; L <= shortLags; L++) p += 2 * s[L] * std::cos(2 * M_PI * f * L / NF);
    amp[f] = std::sqrt(std::max(p, 0.0));
  }
  std::vector<double> kernel(kernelTaps + 1);
  for(int k = 0; k <= kernelTaps; k++) {
    double h = amp[0] + (k % 2 ? -amp[NF / 2] : amp[NF / 2]);
    for(int f = 1; f < NF / 2; f++) h += 2 * amp[f] * std::cos(2 * M_PI * f * k / NF);
    kernel[k] = h / NF;
  }
  std::vector<double> full(2 * kernelTaps + 1);
  for(int k = -kernelTaps; k <= kernelTaps; k++) full[k + kernelTaps] = kernel[std::abs(k)];
  std::vector<double> acfModel(maxLag + 1);
  double model0 = 0;
  for(int L = 0; L <= maxLag; L++) {
    double a = plateau;
    for(int k = 0; k + L < static_cast<int>(full.size()); k++) a += full[k] * full[k + L];
    if(L == 0) model0 = a;
    acfModel[L] = a;
  }
  for(auto &a : acfModel) a /= model0;

  json stripCorr = json::object();
  for(size_t j = 0; j < stripLags.size(); j++)
    stripCorr[std::to_string(stripLags[j])] = round_to(scXX[j] > 0 ? scXY[j] / std::sqrt(scXX[j] * scYY[j]) : 0, 4);
  json pairs = json::array(), sums = json::array();
  double secCorrMax = 0;
  for(const auto &p : secPair) {
    const double r = p.second[0] / std::sqrt(p.second[1] * p.second[2]);
    secCorrMax = std::max(secCorrMax, std::abs(r));
    pairs.push_back({{"dir", std::get<0>(p.first)}, {"sections", {std::get<1>(p.first), std::get<2>(p.first)}},
                     {"correlation", round_to(r, 4)}, {"cells", p.second[3]}});
  }
  for(const auto &p : secSum)
    sums.push_back({{"dir", p.first.first}, {"nSections", p.first.second},
                    {"sigma", round_to(std::sqrt(p.second[0] / p.second[1]), 3)},
                    {"sigmaIndependent", round_to(sigmaUVW[p.first.first] * std::sqrt(p.first.second), 3)}});

  // outputs
  fs::create_directories(outputDir);
  const std::string detailsFile = (fs::absolute(outputDir) / ("Noise_" + runTag + ".json")).string();
  const std::string reportFile = (fs::absolute(outputDir) / ("NoiseReport_" + runTag + ".ipynb")).string();
  json generator;
  generator["noiseOffsetSigma"] = round_to(offsetSigma, 4);
  generator["noiseScaleUVW"] = rounded(scaleUVW, 4);
  generator["noiseKernel"] = rounded(kernel, 5);
  generator["minSignalCell"] = minCell;
  generator["maxSignalCell"] = maxCell;
  json summary;
  summary["estimator"] = "tpcNoiseEstimator";
  summary["date"] = nowString();
  summary["runId"] = runId;
  summary["dataFile"] = fs::path(dataFiles.front()).filename().string() + (dataFiles.size() > 1 ? " (+" + std::to_string(dataFiles.size() - 1) + ")" : "");
  summary["nEvents"] = nUsed;
  summary["nChunks"] = chunkFiles.size();
  summary["nEntriesRun"] = nAvailable;
  summary["selection"] = nEventsMax > 0 && nEventsMax < nAvailable
      ? "random over the run, seed " + std::to_string(seed) : std::string("all entries");
  summary["threshold"] = threshold;
  summary["maskStrips"] = maskStrips;
  summary["quietChannelsPerEvent"] = round_to(quietChannels / std::max<long>(nUsed, 1), 1);
  summary["sigma"] = round_to(sigma, 3);
  summary["sigmaUVW"] = rounded(sigmaUVW, 3);
  summary["mean"] = round_to(mean, 3);
  summary["skewness"] = round_to(m3 / std::pow(var, 1.5), 4);
  summary["excessKurtosis"] = round_to(m4 / (var * var) - 3, 4);
  summary["windowMeanSigma"] = round_to(std::sqrt(winMeanS2 / std::max(winMeanN, 1.0)), 3);
  {  // full-frame raw baseline minus the pedestal-cell baseline, over the channels
    double d1 = 0, d2 = 0, dn = 0;
    for(int i = 0; i < nCh; i++)
      if(frameN[i] > 0 && pedN[i] > 0) { const double d = frameS1[i] / frameN[i] - pedS1[i] / pedN[i]; d1 += d; d2 += d * d; dn++; }
    const double dm = dn > 0 ? d1 / dn : 0;
    summary["pedestalFrameMinusPedestal"] = {{"mean", round_to(dm, 3)}, {"rms", round_to(dn > 1 ? std::sqrt(std::max(0.0, d2 / dn - dm * dm)) : 0, 3)}};
  }
  summary["acf"] = rounded(std::vector<double>(acf.begin(), acf.begin() + std::min(maxLag, 30) + 1), 4);
  summary["stripCorrelation"] = stripCorr;
  summary["sectionCorrelationMax"] = round_to(secCorrMax, 4);
  summary["TPCNoiseGenerator"] = generator;
  summary["details"] = detailsFile;
  summary["report"] = reportFile;

  json details;
  details["summary"] = summary;
  details["amplitude"] = {{"edges", json::array()}, {"U", ampHist[0]}, {"V", ampHist[1]}, {"W", ampHist[2]}};
  for(int b = 0; b <= ampN; b++) details["amplitude"]["edges"].push_back(ampLo + b);
  details["offset"] = {{"edges", json::array()}, {"counts", offHist}};
  for(int b = 0; b <= offN; b++) details["offset"]["edges"].push_back(offLo + b * (offHi - offLo) / offN);
  details["acf"] = rounded(acf, 5);
  details["acfModel"] = rounded(acfModel, 5);
  details["acovADC2"] = rounded(ac, 4);
  json chs = json::array();
  for(int i = 0; i < nCh; i++)
    chs.push_back({{"dir", channels[i].dir}, {"section", channels[i].section}, {"strip", channels[i].strip},
                   {"sigma", round_to(chN[i] > 0 ? std::sqrt(chS2[i] / chN[i]) : 0, 3)}, {"n", chN[i]},
                   {"pedestal", round_to(pedN[i] > 0 ? pedS1[i] / pedN[i] : 0, 2)},
                   {"pedestalRMS", round_to(pedN[i] > 1 ? std::sqrt(std::max(0.0, pedS2[i] / pedN[i] - std::pow(pedS1[i] / pedN[i], 2))) : 0, 3)},
                   {"pedestalFrame", round_to(frameN[i] > 0 ? frameS1[i] / frameN[i] : 0, 2)},
                   {"pedestalFrameRMS", round_to(frameN[i] > 1 ? std::sqrt(std::max(0.0, frameS2[i] / frameN[i] - std::pow(frameS1[i] / frameN[i], 2))) : 0, 3)},
                   {"pedestalFrameN", frameN[i]}});
  details["channels"] = chs;
  details["sections"] = {{"pairs", pairs}, {"sums", sums}};
  details["eventSigma"] = rounded(eventSigma, 4);
  details["eventChunk"] = eventChunk;
  details["eventEntry"] = eventEntry;   // entry in the whole run (chunks in sequence)
  details["eventId"] = eventId;
  std::ofstream(detailsFile) << details.dump(1) << "\n";
  std::ofstream(reportFile) << makeNotebook(detailsFile, runId).dump(1) << "\n";

  std::cout << KBLU << "tpcNoiseEstimator: " << RST << nUsed << " events in " << std::fixed << std::setprecision(1)
            << seconds << " s; sigma " << std::setprecision(3) << sigma << " ADC (U/V/W " << sigmaUVW[0] << "/"
            << sigmaUVW[1] << "/" << sigmaUVW[2] << "), offset " << offsetSigma << ", ACF(1) " << acf[1] << std::endl;
  std::cout << KBLU << "tpcNoiseEstimator: " << RST << "wrote " << detailsFile << ", " << reportFile << std::endl;

  if(updateRunFile && !runFile.empty()) {
    json noise = summary;
    noise.erase("runId");
    runJson["noise"] = noise;
    const std::string tmp = runFile + ".tmp";
    std::ofstream(tmp) << runJson.dump(2) << "\n";
    fs::rename(tmp, runFile);
    std::cout << KBLU << "tpcNoiseEstimator: " << RST << "updated the noise block of " << runFile << std::endl;
  }
  if(executeReport) {
    const std::string cmd = "jupyter nbconvert --to notebook --execute --inplace --ExecutePreprocessor.timeout=600 '" +
                            reportFile + "' > /dev/null 2>&1";
    if(std::system(cmd.c_str()) != 0)
      std::cerr << KRED << "tpcNoiseEstimator: " << RST << "could not execute the report (jupyter nbconvert): " << reportFile << std::endl;
    else std::cout << KBLU << "tpcNoiseEstimator: " << RST << "report executed: " << reportFile << std::endl;
  }
  return 0;
}
