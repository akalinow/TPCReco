#include <algorithm>
#include <cstdlib>
#include <set>
#include <vector>

#include "TPCReco/PedestalCalculatorCommonMode.h"

namespace {

// median of v (reordered)
double median(std::vector<double> &v){
  const size_t n = v.size(), h = n / 2;
  std::nth_element(v.begin(), v.begin() + h, v.end());
  if(n % 2) return v[h];
  const double upper = v[h];
  return 0.5 * (upper + *std::max_element(v.begin(), v.begin() + h));
}

}
///////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////
int PedestalCalculatorCommonMode::CorrectEvent(PEventTPC &aEvent, const fpnFunction &fpn){

  methods.clear();
  if(!myGeometryPtr) return 0;

  const int nDirs = PEventTPC::max_strip_dirs, nStrips = PEventTPC::max_strip_numbers + 1;
  const int nCells = PEventTPC::max_strip_time_cells;
  const auto &chargeMap = aEvent.GetChargeMap();
  typedef std::tuple<int, int, int> channelKey; // (direction, section, strip)

  // channel waveforms (value with the FPN average added back), their chips and cells with data
  struct Channel {
    std::shared_ptr<StripTPC> strip;
    chipKey chip;
    std::vector<double> value;
    double maxValue{-1e30};
    bool signal{false};
    int distance{1 << 20};
  };
  std::map<channelKey, Channel> channels;
  std::vector<char> hasCell(nCells, 0);
  for(const auto &item : chargeMap) {
    int dir, section, strip, cell;
    std::tie(dir, section, strip, cell) = item.first;
    if(dir < 0 || dir >= nDirs || strip < 0 || strip >= nStrips || cell < 0 || cell >= nCells) continue;
    channelKey key(dir, section, strip);
    auto it = channels.find(key);
    if(it == channels.end()) {
      auto aStrip = myGeometryPtr->GetStripByDir(dir, section, strip);
      if(!aStrip) continue;
      Channel ch;
      ch.strip = aStrip;
      ch.chip = chipKey(aStrip->CoboId(), aStrip->AsadId(), aStrip->AgetId());
      ch.value.assign(nCells, 0.0);
      it = channels.emplace(key, std::move(ch)).first;
    }
    it->second.value[cell] = item.second;
    it->second.maxValue = std::max(it->second.maxValue, item.second);
    hasCell[cell] = 1;
  }
  if(channels.empty()) return 0;
  std::vector<int> cells;
  for(int c = 0; c < nCells; c++) if(hasCell[c]) cells.push_back(c);

  // FPN average of each chip in each cell
  std::map<chipKey, std::vector<double>> fpnValues;
  for(const auto &item : channels) {
    auto &f = fpnValues[item.second.chip];
    if(!f.empty()) continue;
    f.assign(nCells, 0.0);
    if(!fpn) continue;
    int cobo, asad, aget;
    std::tie(cobo, asad, aget) = item.second.chip;
    for(int c : cells) f[c] = fpn(cobo, asad, aget, c);
  }

  // signal channels and the strip distance to the nearest one of the same direction (all sections)
  std::vector<std::set<int>> signalStrips(nDirs);
  for(auto &item : channels) {
    item.second.signal = item.second.maxValue > threshold;
    if(item.second.signal) signalStrips[std::get<0>(item.first)].insert(std::get<2>(item.first));
  }
  for(auto &item : channels) {
    const auto &s = signalStrips[std::get<0>(item.first)];
    if(s.empty()) continue;
    const int strip = std::get<2>(item.first);
    auto it = s.lower_bound(strip);
    if(it != s.end()) item.second.distance = std::min(item.second.distance, *it - strip);
    if(it != s.begin()) item.second.distance = std::min(item.second.distance, strip - *std::prev(it));
  }

  // per chip: quiet strips and summed signal
  std::map<chipKey, std::vector<const Channel *>> quiet;
  std::map<chipKey, std::vector<double>> chipSignal;
  for(const auto &item : channels) {
    const Channel &ch = item.second;
    quiet[ch.chip];
    auto &s = chipSignal[ch.chip];
    if(s.empty()) s.assign(nCells, 0.0);
    if(ch.signal) {
      for(int c : cells) s[c] += ch.value[c];
    }
    else if(ch.distance > minDistance) quiet[ch.chip].push_back(&ch);
  }

  // step 1: common mode of the quiet strips (raw minus constant: value + FPN average)
  std::map<chipKey, std::vector<double>> commonMode;
  std::vector<double> buffer;
  for(const auto &item : quiet) {
    methods[item.first] = Method::fpn;
    if(static_cast<int>(item.second.size()) < minStrips) continue;
    const auto &f = fpnValues[item.first];
    auto &cm = commonMode[item.first];
    cm.assign(nCells, 0.0);
    for(int c : cells) {
      buffer.clear();
      for(const Channel *ch : item.second) buffer.push_back(ch->value[c] + f[c]);
      cm[c] = median(buffer);
    }
    methods[item.first] = Method::commonMode;
  }

  // step 2: chips without enough quiet strips: board common mode + kappa x chip signal
  std::map<chipKey, std::vector<double>> correction = commonMode;
  for(const auto &item : quiet) {
    const chipKey &g = item.first;
    if(methods[g] == Method::commonMode) continue;
    int cobo, asad, aget;
    std::tie(cobo, asad, aget) = g;
    std::vector<const std::vector<double> *> board;
    for(int a : {asad, asad ^ 1}) {
      for(const auto &cm : commonMode) {
        if(std::get<0>(cm.first) == cobo && std::get<1>(cm.first) == a && cm.first != g) board.push_back(&cm.second);
      }
      if(!board.empty()) break;
    }
    if(board.empty()) continue;
    auto &corr = correction[g];
    corr.assign(nCells, 0.0);
    const auto &s = chipSignal[g];
    for(int c : cells) {
      buffer.clear();
      for(const auto *cm : board) buffer.push_back((*cm)[c]);
      corr[c] = median(buffer) + kappa * s[c];
    }
    methods[g] = Method::board;
  }

  // every channel of a corrected chip: value + FPN average - common mode
  // (collected first: AddValByStrip modifies the charge map)
  std::vector<std::tuple<std::shared_ptr<StripTPC>, int, double>> updates;
  for(const auto &item : chargeMap) {
    int dir, section, strip, cell;
    std::tie(dir, section, strip, cell) = item.first;
    auto ch = channels.find(channelKey(dir, section, strip));
    if(ch == channels.end()) continue;
    auto corr = correction.find(ch->second.chip);
    if(corr == correction.end()) continue;
    updates.emplace_back(ch->second.strip, cell, fpnValues[ch->second.chip][cell] - corr->second[cell]);
  }
  for(const auto &u : updates) aEvent.AddValByStrip(std::get<0>(u), std::get<1>(u), std::get<2>(u));

  return correction.size();
}
///////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////
